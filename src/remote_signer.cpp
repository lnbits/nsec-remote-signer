#include "crypto_cache.h"
#include "bounded_json.h"
#include "ui_updates.h"
#include "remote_signer.h"
#include "relay_state.h"
#include "relay_protocol.h"
#include "relay_worker.h"
#include "crypto_worker.h"
#include <memory>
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

// Import Nostr library components from lib/ folder
#include "../lib/nostr/nostr.h"
#include "../lib/nostr/nip44/nip44.h"
#include "../lib/nostr/nip19.h"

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
    static String relayUrl = "";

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


    // Client management constants

    // Forward declarations for helper functions
    void generateDeviceKeypair();

    // Connection state
    static bool signer_initialized = false;
    static uint32_t identityGeneration = 0;
    static uint32_t requestGeneration = 0; // Main-task request context, carried through async stages.

    // SNTP runs in the network stack, never waiting for a reply on the UI task.
    static bool timeSyncStarted = false;

    // Status callback
    static signer_status_callback_t status_callback = nullptr;
    static signing_confirmation_callback_t signing_callback = nullptr;
    static lv_obj_t *status_label = nullptr;

    // Memory allocation for JSON documents
    static DynamicJsonDocument eventDoc(0);
    static DynamicJsonDocument eventParamsDoc(0);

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

    void loadConfigFromPreferences()
    {
        CryptoWorker::invalidate();
        ++identityGeneration;
        RelayWorker::invalidate();
        Preferences prefs;
        prefs.begin(signerNamespace, true); // Read-only

        relayUrl = prefs.getString("relay_url", "wss://relay.nostrconnect.com");

        userPrivateKeyHex = prefs.getString("usr_priv_key", "");
        if (userPrivateKeyHex.length() == 0)
        {
            // Migration: check for old "private_key" preference
            userPrivateKeyHex = prefs.getString("private_key", "");
        }

        if (userPrivateKeyHex.length() == 64)
        {
            try
            {
                int byteSize = 32;
                byte privateKeyBytes[byteSize];
                fromHex(userPrivateKeyHex, privateKeyBytes, byteSize);
                PrivateKey privKey(privateKeyBytes);
                PublicKey pub = privKey.publicKey();
                userPublicKeyHex = pub.toString();
                // remove leading 2 bytes from public key
                userPublicKeyHex = userPublicKeyHex.substring(2);
            }
            catch (...)
            {
                Serial.println("RemoteSigner: ERROR - Failed to derive user public key");
            }
        }

        devicePrivateKeyHex = prefs.getString("dev_priv_key", "");

        if (devicePrivateKeyHex.length() != 64)
        {
            Serial.println("RemoteSigner: No valid device keypair found, generating new one");
            prefs.end();

            generateDeviceKeypair();

            Preferences writePrefs;
            if (writePrefs.begin(signerNamespace, false))
            {
                Serial.println("RemoteSigner: Saving device_private_key length: " + String(devicePrivateKeyHex.length()));
                writePrefs.putString("dev_priv_key", devicePrivateKeyHex);
                writePrefs.putString("dev_pub_key", devicePublicKeyHex);
                writePrefs.end();
                Serial.println("RemoteSigner: Device keypair saved (immutable)");
            }
            else
            {
                Serial.println("RemoteSigner: ERROR - Failed to save device keypair");
            }

            prefs.begin(signerNamespace, true);
        }
        else
        {
            try
            {
                int byteSize = 32;
                byte privateKeyBytes[byteSize];
                fromHex(devicePrivateKeyHex, privateKeyBytes, byteSize);
                PrivateKey privKey(privateKeyBytes);
                PublicKey pub = privKey.publicKey();
                devicePublicKeyHex = pub.toString();
                devicePublicKeyHex = devicePublicKeyHex.substring(2);
            }
            catch (...)
            {
                Serial.println("RemoteSigner: ERROR - Failed to derive device public key");
            }
        }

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
        uint8_t user[32]={},device[32]={},client[32]={};user[31]=1;device[31]=2;client[31]=3;
        userPrivateKeyHex=toHex(user,32);devicePrivateKeyHex=toHex(device,32);
        userPublicKeyHex=PrivateKey(user).publicKey().x();devicePublicKeyHex=PrivateKey(device).publicKey().x();
        relayUrl="wss://relay.nostrconnect.com";
        if(!prefs.isKey("client_policy")) {clients=ClientPolicies{};clients.add(PrivateKey(client).publicKey().x().c_str(),true);}
        Serial.println("TEST,synthetic-identities-only");
#endif
        prefs.end();
    }

    void saveConfigToPreferences()
    {
        if (!trySaveConfigToPreferences())
        {
            Serial.println("RemoteSigner::saveConfigToPreferences() - Save failed!");
        }
    }

    void refreshSecretKey()
    {
        // Generate a random 64 character hex string
        secretKey = "";
        for (int i = 0; i < 64; i++)
        {
            secretKey += "0123456789abcdef"[esp_random() % 16];
        }
        Serial.println("RemoteSigner::refreshSecretKey() - New secret key generated");
    }

    String getBunkerUrl()
    {
        if (devicePublicKeyHex.length() == 0 || relayUrl.length() == 0)
        {
            return "";
        }

        return "bunker://" + devicePublicKeyHex + "?relay=" + relayUrl + "&secret=" + secretKey;
    }

    void connectToRelay() {
        if (signer_initialized && !relayUrl.isEmpty()) RelayWorker::connect(relayUrl, devicePublicKeyHex);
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
        job->devicePrivate = devicePrivateKeyHex; job->devicePublic = devicePublicKeyHex;
        job->userPrivate = userPrivateKeyHex; job->userPublic = userPublicKeyHex;
        return job;
    }
    static void submitJob(CryptoWorker::Job* job) {
        if (!job || job->generation != RelayWorker::generation() || !isConnected() || !CryptoWorker::submit(job)) {
            delete job;
            UI::showErrorToast("Request could not be queued; reconnect and retry");
            RelayWorker::setAvailable(false);
        } else cryptoOutstanding=true;
    }
    static void handleDecryptedRequest(const String& requestingPubKey, const String& decryptedMessage);

    void handleSigningRequestEvent(const String& requestingPubKey, String& ciphertext)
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

    static void handleDecryptedRequest(const String& requestingPubKey, const String& decryptedMessage) {
        // Parse the decrypted JSON
        DeserializationError error = nostr::json::parse(eventDoc, decryptedMessage.c_str(), decryptedMessage.length(),
            nostr::json::MAX_REQUEST_BYTES, nostr::json::MAX_REQUEST_CAPACITY);
        if (error)
        {
            Serial.println("RemoteSigner::handleSigningRequestEvent() - JSON parsing failed: " + String(error.c_str()));
            UI::showErrorToast("Invalid request format");
            return;
        }

        if (!eventDoc["method"].is<const char*>() || eventDoc["method"].as<JsonString>().size() > 32) {
            UI::showErrorToast("Invalid request method");
            return;
        }
        if (!eventDoc["id"].is<const char*>() || eventDoc["id"].as<JsonString>().size()>128 ||
            !eventDoc["params"].is<JsonArray>() || eventDoc["id"].as<JsonString>().size()!=strlen(eventDoc["id"])) { UI::showErrorToast("Invalid request fields"); return; }
        String method = eventDoc["method"];
        Serial.println("RemoteSigner::handleSigningRequestEvent() - Method: " + method);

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

        Serial.println("RemoteSigner::handleConnect() - Connect request from: " + requestingPubKey);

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

        Serial.println("RemoteSigner::handleSignEvent() - Sign event request from: " + String(requestingPubKey));

        if (!isClientAuthorized(requestingPubKey))
        {
            Serial.println("RemoteSigner::handleSignEvent() - Client not authorized");
            submitError(requestId,"Unauthorized client",requestingPubKey);
            return;
        }

        // Parse event parameters - first parameter contains the event to sign
        String eventParams = doc["params"][0].as<String>();

        // Parse the event data from the first parameter
        DeserializationError parseError = nostr::json::parse(eventParamsDoc, eventParams.c_str(), eventParams.length(),
            nostr::json::MAX_REQUEST_BYTES, nostr::json::MAX_REQUEST_CAPACITY);
        if (parseError)
        {
            Serial.println("RemoteSigner::handleSignEvent() - Failed to parse event params: " + String(parseError.c_str()));
            submitError(requestId,"Invalid event format",requestingPubKey);
            return;
        }

        if(!eventParamsDoc["kind"].is<uint16_t>() || !eventParamsDoc["created_at"].is<uint32_t>() ||
           !eventParamsDoc["content"].is<const char*>() || !eventParamsDoc["tags"].is<JsonArray>()) {
            submitError(requestId,"Invalid event fields",requestingPubKey);return;
        }
        for(JsonVariant tag:eventParamsDoc["tags"].as<JsonArray>()) {
            if(!tag.is<JsonArray>()) { submitError(requestId,"Invalid tags",requestingPubKey);return; }
            for(JsonVariant value:tag.as<JsonArray>()) if(!value.is<const char*>()) {
                submitError(requestId,"Invalid tag value",requestingPubKey);return;
            }
        }
        uint16_t kind=eventParamsDoc["kind"];
        if(!clients.allows(requestingPubKey,kind)) {
            submitError(requestId,"Event kind not permitted",requestingPubKey);return;
        }
        auto* job=newJob(CryptoWorker::Operation::Sign,requestingPubKey);
        if(!job) { UI::showErrorToast("Insufficient memory"); return; }
        job->requestId=requestId;job->data=eventParamsDoc["content"].as<String>();
        serializeJson(eventParamsDoc["tags"],job->tags);
        job->timestamp=eventParamsDoc["created_at"];job->kind=kind;job->completion=Relay::Completion::SignedEvent;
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
        UI::showConfirmationDialog("Sign event?", clientIdentity+
            "...\nKind: "+String(kind)+"\nAlways: this client + kind\nContent preview:\n"+job->data.substring(0,100)+
            (job->data.length()>100?"\n[Truncated]":""),[finish](bool approved){finish(approved?1:0);},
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
        auto* job = newJob(op, peer);
        if (job) {
            job->requestId = doc["id"].as<String>(); job->target = doc["params"][0].as<String>();
            job->data = doc["params"][1].as<String>();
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
        if(trySaveConfigToPreferences())return true;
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
        bool saved=writeClientPolicies(prefs);prefs.end();return saved;
    }

    bool trySaveConfigToPreferences()
    {
        Preferences prefs;
        if (!prefs.begin(signerNamespace, false))
        { // Read-write
            Serial.println("RemoteSigner::trySaveConfigToPreferences() - Failed to open preferences");
            return false;
        }

        bool success = true;

        // Try to save each setting
        if (prefs.putString("relay_url", relayUrl) == 0)
        {
            Serial.println("RemoteSigner::trySaveConfigToPreferences() - Failed to save relay_url");
            success = false;
        }

        if (prefs.putString("usr_priv_key", userPrivateKeyHex) == 0)
        {
            Serial.println("RemoteSigner::trySaveConfigToPreferences() - Failed to save usr_priv_key");
            success = false;
        }

        if (prefs.putString("user_public_key", userPublicKeyHex) == 0)
        {
            Serial.println("RemoteSigner::trySaveConfigToPreferences() - Failed to save user_public_key");
            success = false;
        }

        if(!writeClientPolicies(prefs))success=false;
        if(success)prefs.remove("auth_clients");

        prefs.end();

        if (success)
        {
            Serial.println("RemoteSigner::trySaveConfigToPreferences() - Configuration saved successfully");
        }

        return success;
    }

    void clearAllAuthorizedClients()
    {
        CryptoWorker::invalidate();
        ++identityGeneration;
        RelayWorker::invalidate();
        clients = ClientPolicies{};
        invalidatePermissions();
        saveConfigToPreferences();
        Serial.println("RemoteSigner::clearAllAuthorizedClients() - All authorized clients cleared");
    }

    void processLoop() {
        if (!signer_initialized) return;
        bool online = WiFiManager::isConnected();
        bool available = online && !WiFiManager::isBackgroundOperationsPaused();
#ifdef SIGNER_HARDWARE_TEST
        if(forcedOutageUntil && int32_t(forcedOutageUntil-millis())>0)available=false;
#endif
        RelayWorker::setAvailable(available);
        if (online && !timeSyncStarted) {
            configTime(0, 0, "pool.ntp.org"); sntp_set_sync_interval(60000); timeSyncStarted = true;
        }
        static uint32_t lastGeneration = 0;
        uint32_t generation = RelayWorker::generation();
        if (generation != lastGeneration) {
            CryptoWorker::invalidate();lastGeneration=generation;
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
            if(request->generation==RelayWorker::generation() && uint32_t(millis()-request->received)<120000) {
                requestGeneration=request->generation;
                handleSigningRequestEvent(request->peer,request->data);requestGeneration=0;
            } else {
                UI::showErrorToast("Queued request expired; reconnect and retry");
                RelayWorker::setAvailable(false);
            }
        }
        if (RelayWorker::droppedEvents()) UI::showErrorToast("Relay queue full; retry request");
        static bool lastConnected = false, lastWanted = false;
        bool connected = isConnected();
        bool wanted = RelayWorker::wanted();
        if (connected != lastConnected || wanted != lastWanted) displayConnectionStatus(connected);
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
        if(c=='p'||c=='m'||c=='r'||c=='n'||c=='Q'||c=='b'||c=='G') {uint8_t raw[32]={};raw[31]=3;peer=PrivateKey(raw).publicKey().x();}
        if(c=='w') {
            char ssid[33]={},password[65]={};Serial.setTimeout(1000);
            size_t names=Serial.readBytesUntil('\n',ssid,32);
            size_t chars=Serial.readBytesUntil('\n',password,64);
            if(names && chars) {
                Preferences wifi;wifi.begin("wifi-creds",false);
                wifi.putString("ssid",ssid);wifi.putString("password",password);wifi.end();
                WiFiManager::startConnection(ssid,password);
            }
            nostr::crypto::wipe(password,sizeof(password));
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
        if(c=='k'||c=='j') {uint8_t key[32]={};key[31]=c=='k'?4:1;setUserPrivateKey(toHex(key,32));}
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
            uint32_t statusColor;

            if (connected)
            {
                statusText = "Relay: Connected";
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
    String getRelayUrl() { return relayUrl; }
    void setRelayUrl(const String &url) {
        if (relayUrl == url) return;
        bool resume = RelayWorker::wanted();
        disconnect();
        relayUrl = url;
        if (resume) connectToRelay();
    }
    // Legacy compatibility functions (map to user keypair)
    String getPrivateKey() { return userPrivateKeyHex; }
    void setPrivateKey(const String &privKeyHex) { setUserPrivateKey(privKeyHex); }
    String getPublicKey() { return userPublicKeyHex; }
    void setStatusLabel(lv_obj_t *label)
    {
        status_label = label;
        // Update status immediately after setting the label
        displayConnectionStatus(isConnected());
    }

    // New keypair management functions
    void generateDeviceKeypair()
    {
        CryptoWorker::invalidate();
        ++identityGeneration;
        RelayWorker::invalidate();
        // Generate random 32-byte private key
        devicePrivateKeyHex = "";
        for (int i = 0; i < 64; i++)
        {
            devicePrivateKeyHex += "0123456789abcdef"[esp_random() % 16];
        }

        // Derive public key from private key
        try
        {
            int byteSize = 32;
            byte privateKeyBytes[byteSize];
            fromHex(devicePrivateKeyHex, privateKeyBytes, byteSize);
            PrivateKey privKey(privateKeyBytes);
            PublicKey pub = privKey.publicKey();
            devicePublicKeyHex = pub.toString();
            // remove leading 2 bytes from public key
            devicePublicKeyHex = devicePublicKeyHex.substring(2);
            Serial.println("RemoteSigner::generateDeviceKeypair() - Generated device keypair");
            Serial.println("Device public key: " + devicePublicKeyHex);
        }
        catch (...)
        {
            Serial.println("RemoteSigner: ERROR - Failed to generate device keypair");
        }
    }

    // Updated getter/setter functions
    String getUserPrivateKey() { return userPrivateKeyHex; }
    void setUserPrivateKey(const String &privKeyHex)
    {
        CryptoWorker::invalidate();
        ++identityGeneration;
        RelayWorker::invalidate();
        userPrivateKeyHex = privKeyHex;
        // Derive public key automatically
        if (privKeyHex.length() == 64)
        {
            try
            {
                int byteSize = 32;
                byte privateKeyBytes[byteSize];
                fromHex(privKeyHex, privateKeyBytes, byteSize);
                PrivateKey privKey(privateKeyBytes);
                PublicKey pub = privKey.publicKey();
                userPublicKeyHex = pub.toString();
                // remove leading 2 bytes from public key
                userPublicKeyHex = userPublicKeyHex.substring(2);
                Serial.println("RemoteSigner: Derived user public key: " + userPublicKeyHex);
            }
            catch (...)
            {
                Serial.println("RemoteSigner: ERROR - Failed to derive user public key");
            }
        }
    }
    String getUserPublicKey() { return userPublicKeyHex; }
    String getDevicePublicKey() { return devicePublicKeyHex; }
}
