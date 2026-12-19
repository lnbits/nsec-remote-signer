#include "signer_protocol.h"
#include <mbedtls/platform_util.h>
#include "bounded_json.h"
#include "ui_updates.h"
#include "remote_signer.h"
#include "relay_state.h"
#include "signer_relays.h"
#include "relay_worker.h"
#include "crypto_worker.h"
#include <memory>
#include <algorithm>
#include <deque>
#include "client_policy.h"
#include "client_policy_json.h"
#include "client_metadata.h"
#include "settings.h"
#include "ui.h"
#include "app.h"
#include "display.h"
#include "wifi_manager.h"
#include <Preferences.h>
#include <time.h>
#include <esp_sntp.h>
#include "lvgl.h"

namespace RemoteSigner
{
    // NIP-46 Method constants
    namespace Methods
    {
        const char *CONNECT = "connect";
        const char *SIGN_EVENT = "sign_event";
        const char *PING = "ping";
        const char *GET_PUBLIC_KEY = "get_public_key";
        const char *NIP04_ENCRYPT = "nip04_encrypt";
        const char *NIP04_DECRYPT = "nip04_decrypt";
        const char *NIP44_ENCRYPT = "nip44_encrypt";
        const char *NIP44_DECRYPT = "nip44_decrypt";
    }


#ifdef SIGNER_HARDWARE_TEST
    static const char* signerNamespace="signer-test";
    static uint32_t forcedOutageUntil=0;
#else
    static const char* signerNamespace="signer";
#endif
    // Configuration
    static Nostr::RelayPool relays;

    // User's keypair (for signing actual events)
    static String userPrivateKeyHex = "";
    static String userPublicKeyHex = "";

    // Device/Signer keypair (for NIP-46 communication, generated once and immutable)
    static String devicePrivateKeyHex = "";
    static String devicePublicKeyHex = "";

    static String secretKey = "";
    static ClientPolicies clients;
    static std::deque<std::unique_ptr<RelayWorker::Event>> waiting;
    static size_t waitingBytes=0;
    static bool cryptoOutstanding=false;
    static std::unique_ptr<CryptoWorker::Job> approval;
    static uint32_t approvalToken=0, approvalStarted=0;
    static uint32_t permissionRevision=0;
    static void submitReply(const String&, const String&, const String&, Relay::Completion = Relay::Completion::Response);
    static void submitError(const String&, const String&, const String&);
    static void invalidatePermissions() {
        ++permissionRevision; ++approvalToken;
        if(approval)UI::dismissConfirmationDialog();approval.reset();
        RelayWorker::invalidate(); CryptoWorker::invalidate();
    }


    // Connection state
    static bool signer_initialized = false;
    static uint32_t identityGeneration = 0;
    static uint32_t requestGeneration = 0; // Main-task request context, carried through async stages.

    static bool requestLegacy = false; // One request is active until its approval and reply finish.

    // SNTP runs in the network stack, never waiting for a reply on the UI task.
    static bool timeSyncStarted = false;

    // Status callback
    static signer_status_callback_t status_callback = nullptr;
    static signing_confirmation_callback_t signing_callback = nullptr;
    static lv_obj_t *status_label = nullptr;

    // Memory allocation for JSON documents
    static DynamicJsonDocument eventDoc(0);

    void init()
    {
        Serial.println("RemoteSigner::init() - Initializing Remote Signer module");

        // JSON documents allocate on demand and retain bounded capacity for reuse.

        // Load configuration
        loadConfigFromPreferences();

        // Generate initial secret key
        refreshSecretKey();

        signer_initialized = CryptoWorker::init() && RelayWorker::init();
        if (!signer_initialized) UI::showErrorToast("Unable to start signer workers");
        Serial.println("RemoteSigner::init() - Remote Signer module initialized");
    }

    void cleanup()
    {
        Serial.println("RemoteSigner::cleanup() - Cleaning up Remote Signer module");

        disconnect();
        if (timeSyncStarted) {
            sntp_stop();
            timeSyncStarted = false;
        }
        signer_initialized = false;

        Serial.println("RemoteSigner::cleanup() - Remote Signer module cleaned up");
    }

    static String randomHex() {
        // Persistable secrets need the original bytes. Key::generate() creates
        // a non-exportable identity, so import the same random hex we store.
        uint8_t bytes[32];
        char hex[65];
        constexpr char digits[] = "0123456789abcdef";
        esp_fill_random(bytes, sizeof bytes);
        for (size_t i = 0; i < sizeof bytes; ++i) {
            hex[2*i] = digits[bytes[i] >> 4];
            hex[2*i+1] = digits[bytes[i] & 15];
        }
        hex[64] = 0;
        String result(hex);
        mbedtls_platform_zeroize(bytes, sizeof bytes);
        mbedtls_platform_zeroize(hex, sizeof hex);
        return result;
    }

#ifdef SIGNER_HARDWARE_TEST
    static String testSecret(char digit) {
        return String("000000000000000000000000000000000000000000000000000000000000000") + digit;
    }
    static String testClient() {
        Nostr::Key key;
        return key.load(testSecret('3').c_str()) ? key.publicKey() : "";
    }
#endif

    static void activateKeys(std::unique_ptr<CryptoWorker::Keys> keys, String user, String device) {
        RelayWorker::invalidate();
        keys->identity = ++identityGeneration;
        devicePrivateKeyHex = std::move(device);
        userPrivateKeyHex = std::move(user);
        devicePublicKeyHex = keys->device.publicKey();
        userPublicKeyHex = keys->user.publicKey();
        CryptoWorker::setKeys(std::move(keys));
    }

    static bool installKeys(String user, String device) {
        std::unique_ptr<CryptoWorker::Keys> keys(new (std::nothrow) CryptoWorker::Keys);
        user.toLowerCase();
        device.toLowerCase();
        if (!keys || device.length() != 64 || !keys->device.load(device.c_str()) ||
            (!user.isEmpty() && (user.length() != 64 || !keys->user.load(user.c_str())))) return false;
        activateKeys(std::move(keys), std::move(user), std::move(device));
        return true;
    }

    void loadConfigFromPreferences()
    {
        const bool resume = RelayWorker::wanted();
        if (resume) disconnect();
        Preferences prefs;
        if (!prefs.begin(signerNamespace, false)) {
            disconnect();
            devicePublicKeyHex = "";
            Serial.println("RemoteSigner: Cannot load signer settings");
            return;
        }
        const bool savedList = prefs.isKey("relay_urls");
        const String saved = prefs.getString(savedList ? "relay_urls" : "relay_url", "");
        if (!Relay::load(relays, savedList ? saved.c_str() : nullptr, saved.c_str())) {
            relays = Nostr::RelayPool{};
            Serial.println("Invalid saved relay list. Update Key and Relay Settings.");
        }

#ifdef SIGNER_HARDWARE_TEST
        String user = testSecret('1'), device = testSecret('2');
#else
        String user = prefs.getString("usr_priv_key", "");
        if (user.isEmpty()) user = prefs.getString("private_key", "");
        String device = prefs.getString("dev_priv_key", "");
        const bool generate = !prefs.isKey("dev_priv_key");
        if (generate) device = randomHex();
#endif

        clients = ClientPolicies{};
        if (prefs.isKey("client_policy")) {
            DynamicJsonDocument policies(24576);
            if(deserializeJson(policies,prefs.getString("client_policy","")) || !ClientPolicyStorage::read(policies,clients))
                Serial.println("RemoteSigner: Invalid saved client policy; authorization disabled");
        } else {
            // One-time migration retains automatic signing for exact legacy entries.
            clients.migrateLegacy(prefs.getString("auth_clients","").c_str());
        }

#ifdef SIGNER_HARDWARE_TEST
        if (!prefs.isKey("client_policy")) {
            clients = ClientPolicies{};
            clients.add(testClient().c_str(), true);
        }
        Serial.println("TEST,synthetic-identities-only");
#endif
        if (!installKeys(user, device)) {
            // A malformed saved user key must never leave the previous user active.
            Serial.println("RemoteSigner: Invalid stored key");
            if (!installKeys("", device)) {
                prefs.end();
                disconnect();
                devicePublicKeyHex = "";
                return;
            }
        }
#ifndef SIGNER_HARDWARE_TEST
        if (generate && (!prefs.putString("dev_priv_key", devicePrivateKeyHex) ||
                         !prefs.putString("dev_pub_key", devicePublicKeyHex))) {
            Serial.println("RemoteSigner: Failed to save device identity");
            devicePublicKeyHex = "";
        }
#endif
        prefs.end();
        if (resume) connectToRelay();
    }

    void refreshSecretKey()
    {
        secretKey = randomHex();
    }

    String getBunkerUrl()
    {
        return Relay::bunker(relays, devicePublicKeyHex.c_str(), secretKey.c_str()).c_str();
    }

    void connectToRelay() {
        if (signer_initialized && relays.count()) RelayWorker::connect(relays, devicePublicKeyHex);
    }
    void pauseForNetworkLoss() {
        RelayWorker::setAvailable(false);
        CryptoWorker::invalidate();
        displayConnectionStatus(false);
        if (status_callback) status_callback(false, "Waiting for WiFi");
    }
    void disconnect() {
        RelayWorker::stop();
        CryptoWorker::invalidate();
        displayConnectionStatus(false);
        if (status_callback) status_callback(false, "Disconnected");
    }
    static bool persistClientPolicies();
    static bool rememberKindApproval(CryptoWorker::Job* job);
    static bool authorizeClient(const String& peer,bool automatic,const String& name = "");
    static CryptoWorker::Job* newJob(CryptoWorker::Operation operation, const String& peer) {
        auto* job = new (std::nothrow) CryptoWorker::Job;
        if (!job) return nullptr;
        job->operation = operation; job->peer = peer;
        job->generation = requestGeneration ? requestGeneration : RelayWorker::generation(); job->identity = identityGeneration;
        job->permission = permissionRevision;
        job->legacy = requestLegacy;
        return job;
    }
    static void submitJob(CryptoWorker::Job* job) {
        if (!job || job->generation != RelayWorker::generation() || !isConnected() || !CryptoWorker::submit(job)) {
            delete job;
            UI::showErrorToast("Request could not be queued; reconnect and retry");
            RelayWorker::setAvailable(false);
        } else cryptoOutstanding=true;
    }
    static void handleDecryptedRequest(const String& requestingPubKey, const Nostr::Text& decryptedMessage);

    static void handleSigningRequestEvent(const String& requestingPubKey, String& ciphertext)
    {
        // Do not emit relay events dated at the Unix epoch before initial sync.
        // The caller can retry once the asynchronous clock has synchronized.
        if (getUnixTimestamp() == 0) {
            UI::showErrorToast("Waiting for time sync; retry request");
            return;
        }
        auto* job = newJob(CryptoWorker::Operation::DecryptRequest, requestingPubKey);
        if (job) job->data = std::move(ciphertext);
        submitJob(job);
    }

    static void handleDecryptedRequest(const String& requestingPubKey, const Nostr::Text& decryptedMessage) {
        // Parse the decrypted JSON
        DeserializationError error = SignerProtocol::parse(eventDoc, decryptedMessage.c_str(), decryptedMessage.size(),
            SignerProtocol::MAX_REQUEST_BYTES, SignerProtocol::MAX_REQUEST_CAPACITY);
        if (error)
        {
            Serial.println("RemoteSigner::handleSigningRequestEvent() - JSON parsing failed: " + String(error.c_str()));
            UI::showErrorToast("Invalid request format");
            return;
        }

        if (!SignerProtocol::text(eventDoc["method"]) || eventDoc["method"].as<JsonString>().size() > 32) {
            UI::showErrorToast("Invalid request method");
            return;
        }
        if (!SignerProtocol::text(eventDoc["id"]) || eventDoc["id"].as<JsonString>().size() > 128 ||
            !eventDoc["params"].is<JsonArray>()) {
            UI::showErrorToast("Invalid request fields");
            return;
        }
        String method = eventDoc["method"];

        if (method == Methods::CONNECT)
        {
            Display::turnOnBacklightForSigning();
            handleConnect(eventDoc, requestingPubKey);
        }
        else if (method == Methods::SIGN_EVENT)
        {
            Display::turnOnBacklightForSigning();
            handleSignEvent(eventDoc, requestingPubKey.c_str());
        }
        else if (method == Methods::PING)
        {
            handlePing(eventDoc, requestingPubKey.c_str());
        }
        else if (method == Methods::GET_PUBLIC_KEY)
        {
            handleGetPublicKey(eventDoc, requestingPubKey.c_str());
        }
        else if (method == "switch_relays")
        {
            const String id = eventDoc["id"].as<String>();
            if (isClientAuthorized(requestingPubKey.c_str()))
                submitReply(id, Relay::json(relays).c_str(), requestingPubKey);
            else submitError(id, "Unauthorized client", requestingPubKey);
        }
        else if (method == Methods::NIP04_ENCRYPT)
        {
            Display::turnOnBacklightForSigning();
            handleNip04Encrypt(eventDoc, requestingPubKey.c_str());
        }
        else if (method == Methods::NIP04_DECRYPT)
        {
            Display::turnOnBacklightForSigning();
            handleNip04Decrypt(eventDoc, requestingPubKey.c_str());
        }
        else if (method == Methods::NIP44_ENCRYPT)
        {
            Display::turnOnBacklightForSigning();
            handleNip44Encrypt(eventDoc, requestingPubKey.c_str());
        }
        else if (method == Methods::NIP44_DECRYPT)
        {
            Display::turnOnBacklightForSigning();
            handleNip44Decrypt(eventDoc, requestingPubKey.c_str());
        }
        else submitError(eventDoc["id"].as<String>(),"Unsupported method",requestingPubKey);
    }

    void handleConnect(DynamicJsonDocument &doc, const String &requestingPubKey)
    {
        String requestId = doc["id"];
        String secret = doc["params"][1];

        String name = ClientMetadata::name(doc["params"][3]).c_str();
        if (isClientAuthorized(requestingPubKey.c_str()))
        {
            int index = clients.find(requestingPubKey.c_str());
            auto previous = clients.entries[index];
            if (clients.connected(requestingPubKey.c_str(), name.c_str(), getUnixTimestamp()) && !persistClientPolicies()) {
                clients.entries[index] = previous;
                UI::showErrorToast("Could not save client details");
            }
            sendConnectResponse(requestId, secret, requestingPubKey);
            return;
        }

        // New clients always choose their signing policy on the device, even
        // when the transport pairing secret is valid. Existing clients keep access.
        promptUserForAuthorization(requestingPubKey, requestId, secret, name);
    }

    void handleSignEvent(DynamicJsonDocument &doc, const char *requestingPubKey)
    {
        String requestId = doc["id"];

        if (!isClientAuthorized(requestingPubKey))
        {
            Serial.println("RemoteSigner::handleSignEvent() - Client not authorized");
            submitError(requestId,"Unauthorized client",requestingPubKey);
            return;
        }

        JsonVariantConst value = doc["params"][0];
        if (!SignerProtocol::text(value)) {
            submitError(requestId, "Invalid event format", requestingPubKey);
            return;
        }
        JsonString params = value.as<JsonString>();
        DynamicJsonDocument eventParamsDoc(0);
        DeserializationError parseError = SignerProtocol::parse(eventParamsDoc, params.c_str(), params.size(),
            SignerProtocol::MAX_REQUEST_BYTES, SignerProtocol::MAX_REQUEST_CAPACITY);
        if (parseError)
        {
            Serial.println("RemoteSigner::handleSignEvent() - Failed to parse event params: " + String(parseError.c_str()));
            submitError(requestId,"Invalid event format",requestingPubKey);
            return;
        }

        SignerProtocol::EventFields fields;
        if (!fields.read(eventParamsDoc.as<JsonObjectConst>())) {
            submitError(requestId, "Invalid event fields or tags", requestingPubKey);
            return;
        }
        uint16_t kind=eventParamsDoc["kind"];
        if(!clients.allows(requestingPubKey,kind)) {
            submitError(requestId,"Event kind not permitted",requestingPubKey);return;
        }
        auto* job=newJob(CryptoWorker::Operation::Sign,requestingPubKey);
        if(!job) { UI::showErrorToast("Insufficient memory"); return; }
        // Move the exact document shown for approval to the signing task.
        job->requestId = requestId;
        job->event = std::move(eventParamsDoc);
        job->kind = kind;
        job->completion = Relay::Completion::SignedEvent;
        if(clients.automaticFor(requestingPubKey,kind)) { submitJob(job);return; }
        approval.reset(job);approvalStarted=millis();const uint32_t token=++approvalToken;
        auto finish=[token](int choice) {
            if(token!=approvalToken || !approval)return;
            auto* job=approval.release();
            if(job->generation!=RelayWorker::generation() || job->identity!=identityGeneration ||
               job->permission!=permissionRevision || !isConnected() || !clients.allows(job->peer.c_str(),job->kind)) {delete job;return;}
            if(choice==2 && !rememberKindApproval(job)) {delete job;return;}
            if(choice)submitJob(job);
            else {submitError(job->requestId,"User denied signing",job->peer);delete job;}
        };
        String clientName = getClientName(requestingPubKey);
        String clientIdentity = clientName.isEmpty() ? String() : "Client name: " + clientName + "\n";
        clientIdentity += "Client key: " + String(requestingPubKey).substring(0,12);
        // Manual signing approvals must be visible regardless of the automatic-wake preference.
        Display::turnOnBacklight();
        Display::resetBacklightTimeout();
        JsonString content = job->event["content"].as<JsonString>();
        String preview(content.c_str(), std::min<size_t>(100, content.size()));
        UI::showConfirmationDialog("Sign event?", clientIdentity+
            "...\nKind: "+String(kind)+"\nAlways: this client + kind\nContent preview:\n"+preview+
            (content.size()>100?"\n[Truncated]":""),[finish](bool approved){finish(approved?1:0);},
            "Always approve",[finish](){finish(2);});
    }

    static void submitReply(const String& id, const String& result, const String& peer,
                            Relay::Completion completion) {
        auto* job = newJob(CryptoWorker::Operation::Reply, peer);
        if (job) { job->requestId = id; job->data = result; job->completion = completion; }
        submitJob(job);
    }
    void handlePing(DynamicJsonDocument& doc, const char* peer) {
        if (isClientAuthorized(peer)) submitReply(doc["id"].as<String>(), "pong", peer);
        else submitError(doc["id"].as<String>(),"Unauthorized client",peer);
    }
    void handleGetPublicKey(DynamicJsonDocument& doc, const char* peer) {
        if (isClientAuthorized(peer)) submitReply(doc["id"].as<String>(), userPublicKeyHex, peer);
        else submitError(doc["id"].as<String>(),"Unauthorized client",peer);
    }
    static void submitExchange(DynamicJsonDocument& doc, const char* peer, CryptoWorker::Operation op) {
        if (!isClientAuthorized(peer)) {submitError(doc["id"].as<String>(),"Unauthorized client",peer);return;}
        if (!SignerProtocol::text(doc["params"][0]) || doc["params"][0].as<JsonString>().size() != 64 ||
            !SignerProtocol::text(doc["params"][1])) {
            submitError(doc["id"].as<String>(), "Invalid encryption parameters", peer);
            return;
        }
        auto* job = newJob(op, peer);
        if (job) {
            job->requestId = doc["id"].as<String>(); job->target = doc["params"][0].as<String>();
            job->target.toLowerCase();
            job->data = doc["params"][1].as<String>();
            if (job->data.length() != doc["params"][1].as<JsonString>().size()) {
                delete job;
                submitError(doc["id"].as<String>(), "Insufficient memory", peer);
                return;
            }
        }
        submitJob(job);
    }
    void handleNip04Encrypt(DynamicJsonDocument& doc, const char* peer) { submitExchange(doc, peer, CryptoWorker::Operation::Nip04Encrypt); }
    void handleNip04Decrypt(DynamicJsonDocument& doc, const char* peer) { submitExchange(doc, peer, CryptoWorker::Operation::Nip04Decrypt); }
    void handleNip44Encrypt(DynamicJsonDocument& doc, const char* peer) { submitExchange(doc, peer, CryptoWorker::Operation::Nip44Encrypt); }
    void handleNip44Decrypt(DynamicJsonDocument& doc, const char* peer) { submitExchange(doc, peer, CryptoWorker::Operation::Nip44Decrypt); }

    bool isClientAuthorized(const char* key) { return key && clients.find(key)>=0; }
    bool checkClientIsAuthorized(const char* key,const char*) {
        // Secrets alone do not choose persistent signing trust.
        return isClientAuthorized(key);
    }
    static void submitError(const String& id,const String& error,const String& peer) {
        auto* job=newJob(CryptoWorker::Operation::ErrorReply,peer);
        if(job) {job->requestId=id;job->data=error;}
        submitJob(job);
    }
    void sendConnectResponse(const String& id,const String&,const String& peer) {
        submitReply(id,"ack",peer,Relay::Completion::Connect);
    }
    bool promptUserForAuthorization(const String& peer,const String& id,const String&,const String& name) {
        auto* job=newJob(CryptoWorker::Operation::Reply,peer);
        if(!job)return false;
        job->requestId=id;job->data="ack";job->completion=Relay::Completion::Connect;
        approval.reset(job);approvalStarted=millis();const uint32_t token=++approvalToken;
        auto finish=[token,name](int choice) {
            if(token!=approvalToken || !approval)return;
            auto* job=approval.release();
            if(job->generation!=RelayWorker::generation() || job->identity!=identityGeneration || job->permission!=permissionRevision || !isConnected()) {delete job;return;}
            if(choice && authorizeClient(job->peer,choice==2,name))submitJob(job);
            else {submitError(job->requestId,choice?"Client policy could not be saved":"Connection denied",job->peer);delete job;}
        };
        UI::showConfirmationDialog("Connect client?",(name.isEmpty() ? String() : "Client name: "+name+"\n")+"Client key: "+peer.substring(0,16)+
            "...\n\nChoose how events are approved.",[finish](bool approved){finish(approved?1:0);},
            "Approve all events",[finish](){finish(2);},"Pair (ask each time)");return false;
    }
    static bool authorizeClient(const String& peer,bool automatic,const String& name) {
        if(clients.find(peer.c_str())>=0)return true;
        if(!clients.add(peer.c_str(),automatic)) {UI::showErrorToast("Client limit reached");return false;}
        clients.connected(peer.c_str(), name.c_str(), getUnixTimestamp());
        if(persistClientPolicies())return true;
        clients.remove(peer.c_str());UI::showErrorToast("Client policy save failed; pairing denied");return false;
    }
    void addAuthorizedClient(const char* key) {authorizeClient(key,false);}
    static bool rememberKindApproval(CryptoWorker::Job* job) {
        int index=clients.find(job->peer.c_str());if(index<0)return false;
        auto previous=clients.entries[index];
        if(!clients.approveKind(job->peer.c_str(),job->kind) || !persistClientPolicies()) {
            clients.entries[index]=previous;UI::showErrorToast("Auto-approval save failed; event not signed");
            submitError(job->requestId,"Auto-approval could not be saved",job->peer);return false;
        }
        // The click was checked against its original session before saving. Do
        // not carry the event across a disconnect occurring during the NVS write.
        uint32_t original=job->generation;
        if(original!=RelayWorker::generation() || !isConnected())return false;
        invalidatePermissions();
        // Only this explicit approval continues across our own policy revision.
        if(RelayWorker::generation()!=original+1 || !isConnected())return false;
        job->generation=original+1;job->permission=permissionRevision;
        return true;
    }
    int getAuthorizedClientCount() { return clients.count; }
    String getClientKey(int index) {return index>=0 && index<int(clients.count)?clients.entries[index].key.c_str():"";}
    bool getClientAutomatic(const String& key) {int i=clients.find(key.c_str());return i>=0 && clients.entries[i].automatic;}
    String getClientKinds(const String& key) {int i=clients.find(key.c_str());return i>=0?clients.entries[i].kinds.c_str():"";}
    String getClientAutomaticKinds(const String& key) {int i=clients.find(key.c_str());return i>=0?clients.entries[i].automaticKinds.c_str():"";}
    String getClientName(const String& key) {int i=clients.find(key.c_str());return i>=0?clients.entries[i].name.c_str():"";}
    uint32_t getClientConnectedAt(const String& key) {int i=clients.find(key.c_str());return i>=0?clients.entries[i].connectedAt:0;}
    bool setClientPolicy(const String& key,bool automatic,const String& kinds,const String& automaticKinds,const String* name) {
        int i=clients.find(key.c_str());if(i<0 || !ClientPolicies::parseKinds(kinds.c_str(),0) || !ClientPolicies::parseKinds(automaticKinds.c_str(),0))return false;
        auto previous=clients.entries[i];
        if (name && !clients.rename(key.c_str(), name->c_str())) return false;
        clients.entries[i].automatic=automatic;clients.entries[i].kinds=kinds.c_str();
        clients.entries[i].automaticKinds=automaticKinds.c_str();
        if(persistClientPolicies()) {invalidatePermissions();return true;}
        clients.entries[i]=previous;return false;
    }
    bool revokeClient(const String& key) {
        if(!clients.remove(key.c_str()))return false;
        invalidatePermissions();
        if(persistClientPolicies())return true;
        UI::showErrorToast("Revoked for this session; settings save failed");return false;
    }
    void removeOldestClient() {if(clients.count)revokeClient(clients.entries[0].key.c_str());}

#ifdef SIGNER_HARDWARE_TEST
    static bool failNextPolicySave=false;
#endif
    static bool writeClientPolicies(Preferences& prefs) {
#ifdef SIGNER_HARDWARE_TEST
        if(failNextPolicySave){failNextPolicySave=false;return false;}
#endif
        DynamicJsonDocument doc(24576);ClientPolicyStorage::write(doc,clients);
        String encoded;serializeJson(doc,encoded);
        return !doc.overflowed() && prefs.putString("client_policy",encoded)!=0;
    }
    static bool persistClientPolicies() {
        Preferences prefs;if(!prefs.begin(signerNamespace,false))return false;
        bool saved=writeClientPolicies(prefs);
        if (saved && prefs.isKey("auth_clients")) prefs.remove("auth_clients");
        prefs.end();return saved;
    }

    SaveResult saveConfiguration(const Nostr::RelayPool& next, const String& privateKey) {
        if (!next.count() || devicePublicKeyHex.length() != 64) return SaveResult::StorageError;
        const bool replace = !privateKey.isEmpty();
        std::unique_ptr<CryptoWorker::Keys> keys;
        if (replace) {
            keys.reset(new (std::nothrow) CryptoWorker::Keys);
            if (!keys || !keys->device.load(devicePrivateKeyHex.c_str())) return SaveResult::StorageError;
            if (privateKey.length() != 64 || !keys->user.load(privateKey.c_str())) return SaveResult::InvalidKey;
        } else if (userPublicKeyHex.isEmpty()) return SaveResult::InvalidKey;

        // Save the ordered list in one NVS value. Relay-only edits leave the
        // user key and client permissions untouched.
        Preferences prefs;
        if (!prefs.begin(signerNamespace, false)) return SaveResult::StorageError;
        const auto encoded = Relay::json(next);
        bool saved = !encoded.empty() && prefs.putString("relay_urls", encoded.c_str()) == encoded.size();
        if (saved && replace && prefs.putString("usr_priv_key", privateKey) != privateKey.length()) {
            prefs.putString("relay_urls", Relay::json(relays).c_str());
            saved = false;
        }
        prefs.end();
        if (!saved) return SaveResult::StorageError;
        const bool resume = RelayWorker::wanted();
        if (resume) disconnect();
        if (replace) activateKeys(std::move(keys), privateKey, devicePrivateKeyHex);
        relays = next;
        if (resume) connectToRelay();
        return SaveResult::Saved;
    }

    void clearAllAuthorizedClients()
    {
        clients = ClientPolicies{};
        invalidatePermissions();
        if (!persistClientPolicies()) UI::showErrorToast("Could not save client settings");
        Serial.println("RemoteSigner::clearAllAuthorizedClients() - All authorized clients cleared");
    }

    void processLoop() {
        if (!signer_initialized) return;
        bool online = WiFiManager::isConnected();
        bool available = online && !WiFiManager::isBackgroundOperationsPaused();
#ifdef SIGNER_HARDWARE_TEST
        if(forcedOutageUntil && int32_t(forcedOutageUntil-millis())>0)available=false;
#endif
        RelayWorker::setAvailable(available && getUnixTimestamp() != 0);
        if (online && !timeSyncStarted) {
            configTime(0, 0, "pool.ntp.org"); sntp_set_sync_interval(60000); timeSyncStarted = true;
        }
        static uint32_t lastGeneration = 0;
        uint32_t generation = RelayWorker::generation();
        if (generation != lastGeneration) {
            CryptoWorker::invalidate();lastGeneration=generation;
            requestLegacy = false;
            waiting.clear();waitingBytes=0;++approvalToken;
            if(approval)UI::dismissConfirmationDialog();approval.reset();
        }
        if(approval)Display::resetBacklightTimeout();
        if(approval && uint32_t(millis()-approvalStarted)>60000) {
            auto* expired=approval.release();++approvalToken;UI::dismissConfirmationDialog();
            submitError(expired->requestId,"Approval timed out",expired->peer);delete expired;
            UI::showErrorToast("Approval expired");
        }
        // Process at most one incoming frame and one crypto completion per UI tick.
        std::unique_ptr<CryptoWorker::Job> job(CryptoWorker::take());
        if(job)cryptoOutstanding=false;
        if (job && job->generation == RelayWorker::generation() && job->identity == identityGeneration && job->permission==permissionRevision && isConnected()) {
            if(job->rejected)UI::showErrorToast("Crypto operation failed; error sent to client");
            if (!job->success) UI::showErrorToast("Crypto operation failed; retry request");
            else if (job->operation == CryptoWorker::Operation::DecryptRequest) {
                requestGeneration = job->generation;
                requestLegacy = job->legacy;
                handleDecryptedRequest(job->peer, job->output);
                requestGeneration = 0;
            }
            else if (job->operation!=CryptoWorker::Operation::ErrorReply && !isClientAuthorized(job->peer.c_str()))
                UI::showErrorToast("Client authorization changed; response cancelled");
            else if (!RelayWorker::send(job->output, job->completion, job->generation))
                UI::showErrorToast("Response not queued; retry request");
            else if (job->completion == Relay::Completion::SignedEvent)
                UI::showEventSignedNotification(String(job->kind), "");
        }
        std::unique_ptr<RelayWorker::Event> event(RelayWorker::take());
        if (event) {
            if (event->type == RelayWorker::Event::Error) {
                UI::showErrorToast(event->data);
                if (event->completion == Relay::Completion::SignedEvent && signing_callback) signing_callback(false);
            }
            else if (event->generation == RelayWorker::generation() && isConnected()) {
                if (event->type == RelayWorker::Event::Request) {
                    if(waiting.size()>=4 || waitingBytes+event->data.length()>192*1024) {
                        UI::showErrorToast("Request queue full; reconnect and retry");
                        RelayWorker::setAvailable(false);
                    } else {waitingBytes+=event->data.length();waiting.push_back(std::move(event));}
                } else {
                    if (!event->accepted) UI::showErrorToast("Relay rejected response; retry request");
                    else if (event->completion == Relay::Completion::Connect) {
                        UI::loadScreen(UI::SCREEN_SIGNER_STATUS);
                        UI::showSuccessToast("Client response accepted by relay");
                    }
                    if (event->completion == Relay::Completion::SignedEvent && signing_callback) signing_callback(event->accepted);
                }
            }
        }
        if(!cryptoOutstanding && !approval && !waiting.empty() && RelayWorker::ready()) {
            auto request=std::move(waiting.front());waiting.pop_front();waitingBytes-=request->data.length();
            if(request->generation==RelayWorker::generation() && uint32_t(millis()-request->received)<120000 &&
               Relay::fresh(request->createdAt, getUnixTimestamp())) {
                requestGeneration=request->generation;
                handleSigningRequestEvent(request->peer,request->data);requestGeneration=0;
            } else {
                UI::showErrorToast("Queued request expired; reconnect and retry");
                RelayWorker::setAvailable(false);
            }
        }
        if (RelayWorker::droppedEvents()) UI::showErrorToast("Relay queue full; retry request");
        static bool lastConnected = false, lastWanted = false;
        static unsigned lastCount = 0;
        const unsigned count = RelayWorker::connectedCount();
        bool connected = isConnected();
        bool wanted = RelayWorker::wanted();
        if (connected != lastConnected || wanted != lastWanted || count != lastCount)
            displayConnectionStatus(connected);
        lastCount = count;
        lastWanted = wanted;
        if (connected != lastConnected) {
            lastConnected = connected;
            if (status_callback) status_callback(connected, connected ? "Connected" : "Disconnected");
        }
    }

#ifdef SIGNER_HARDWARE_TEST
    void hardwareTestCommand(char c) {
        Display::resetBacklightTimeout();Display::turnOnBacklight();
        String peer;
        if(c=='p'||c=='m'||c=='r'||c=='n'||c=='Q'||c=='b'||c=='G') peer = testClient();
        if(c=='w') {
            char ssid[33]={},password[65]={};Serial.setTimeout(1000);
            size_t names=Serial.readBytesUntil('\n',ssid,32);
            size_t chars=Serial.readBytesUntil('\n',password,64);
            if(names && chars) {
                Preferences wifi;wifi.begin("wifi-creds",false);
                wifi.putString("ssid",ssid);wifi.putString("password",password);wifi.end();
                WiFiManager::startConnection(ssid,password);
            }
            mbedtls_platform_zeroize(password,sizeof(password));
            Serial.println("TEST,wifi-provision-requested");
        }
        if(c=='R')ESP.restart();
        if(c=='C')clearAllAuthorizedClients();
        if(c=='L')loadConfigFromPreferences();
        if(c=='F')failNextPolicySave=true;
        if(c=='Q') {
            StaticJsonDocument<512> report;report["authorized"]=isClientAuthorized(peer.c_str());
            report["all"]=getClientAutomatic(peer);report["allowed"]=getClientKinds(peer);
            report["kinds"]=getClientAutomaticKinds(peer);Serial.print("TEST,policy,");serializeJson(report,Serial);Serial.println();
        }
        if(c=='b') {
            DynamicJsonDocument request(512);request["id"]="valid-secret-pairing";request["method"]="connect";
            auto params=request.createNestedArray("params");params.add(devicePublicKeyHex);params.add(secretKey);
            handleConnect(request,peer);
        }
        if(c=='x')UI::respondExtraForTest();
        if(c=='P')UI::keypadScreenForTest();
        if(c=='a')UI::respondConfirmationForTest(true);
        if(c=='d')UI::respondConfirmationForTest(false);
        if(c=='k'||c=='j') setUserPrivateKey(testSecret(c=='k'?'4':'1'));
        if(c=='p')setClientPolicy(peer,true,"1");
        if(c=='m')setClientPolicy(peer,false,"");
        if(c=='r')revokeClient(peer);
        if(c=='n')addAuthorizedClient(peer.c_str());
        if(c=='o'){forcedOutageUntil=millis()+5000;WiFiManager::testBriefOutage();}
        if(c=='c') {Display::turnOnBacklight();UI::loadScreen(UI::SCREEN_CLIENTS);}
        if(c=='e')UI::editClientForTest();
        if(c=='v')UI::showConfirmationDialog("Sign event?","Synthetic UI check\nKind: 1\n\nTest event content",[](bool approved){Serial.printf("TEST,dialog,%d\n",approved);});
        if(c=='s') {Display::turnOnBacklight();UI::loadScreen(UI::SCREEN_SIGNER_STATUS);}
        if(c=='G')setClientPolicy(peer,false,"2",getClientAutomaticKinds(peer));
        if(c=='t')Serial.printf("TEST,status,%d,%d,%d,%u,%u,%u\n",isConnected(),cryptoOutstanding,bool(approval),unsigned(waiting.size()),ESP.getFreeHeap(),getUnixTimestamp());
    }
#endif

    bool isInitialized()
    {
        return signer_initialized;
    }

    bool isConnected()
    {
        return RelayWorker::connected();
    }

    unsigned long getUnixTimestamp()
    {
        // Read the running system clock instead of a snapshot up to 30s old.
        const time_t now = time(nullptr);
        // 2020-01-01 distinguishes a usable clock from boot-time epoch zero.
        return now >= 1577836800 ? static_cast<unsigned long>(now) : 0;
    }

    void setStatusCallback(signer_status_callback_t callback)
    {
        status_callback = callback;
    }

    void displaySigningRequest(const String &eventKind, const String &content)
    {
        Serial.println("RemoteSigner::displaySigningRequest() - " + eventKind);
    }

    void displayConnectionStatus(bool connected)
    {
        if (status_label && lv_obj_is_valid(status_label))
        {
            const char* statusText;
            char counts[24];
            uint32_t statusColor;

            if (connected)
            {
                snprintf(counts, sizeof(counts), "Relays: %u/%u", RelayWorker::connectedCount(), relays.count());
                statusText = counts;
                statusColor = 0x00FF00; // Green
            }
            else if (RelayWorker::wanted())
            {
                statusText = WiFiManager::isConnected() ? "Relay: Connecting..." : "Relay: Waiting for WiFi";
                statusColor = 0xFFA500; // Orange
            }
            else
            {
                statusText = "Relay: Disconnected";
                statusColor = 0x9E9E9E; // Grey
            }

            UIUpdates::statusLabel(status_label, statusText, statusColor);
        }
    }

    // Getters
    const Nostr::RelayPool& getRelays() { return relays; }
    String relayDisplayText() {
        String text;
        for (unsigned i = 0; i < relays.count(); ++i) {
            if (i) text += '\n';
            text += relays.url(i);
        }
        return text;
    }
    // Legacy compatibility functions (map to user keypair)
    String getPrivateKey() { return userPrivateKeyHex; }
    bool setPrivateKey(const String &privKeyHex) { return setUserPrivateKey(privKeyHex); }
    String getPublicKey() { return userPublicKeyHex; }
    void setStatusLabel(lv_obj_t *label)
    {
        status_label = label;
        // Update status immediately after setting the label
        displayConnectionStatus(isConnected());
    }

    String getUserPrivateKey() { return userPrivateKeyHex; }
    bool setUserPrivateKey(const String &privKeyHex) {
        return privKeyHex.length() == 64 && devicePublicKeyHex.length() == 64 &&
               installKeys(privKeyHex, devicePrivateKeyHex);
    }
    String getUserPublicKey() { return userPublicKeyHex; }
    String getDevicePublicKey() { return devicePublicKeyHex; }
}
