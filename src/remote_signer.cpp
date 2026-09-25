#include "crypto_cache.h"
#include "bounded_json.h"
#include "ui_updates.h"
#include "remote_signer.h"
#include "relay_state.h"
#include "relay_protocol.h"
#include "relay_worker.h"
#include "crypto_worker.h"
#include <memory>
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


    // Configuration
    static String relayUrl = "";

    // User's keypair (for signing actual events)
    static String userPrivateKeyHex = "";
    static String userPublicKeyHex = "";

    // Device/Signer keypair (for NIP-46 communication, generated once and immutable)
    static String devicePrivateKeyHex = "";
    static String devicePublicKeyHex = "";

    static String secretKey = "";
    static String authorizedClients = "";

    // Client management constants
    static const int MAX_AUTHORIZED_CLIENTS = 30; // Limit to prevent NVS overflow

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
        prefs.begin("signer", true); // Read-only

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
            if (writePrefs.begin("signer", false))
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

            prefs.begin("signer", true);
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

        authorizedClients = prefs.getString("auth_clients", "");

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
    static CryptoWorker::Job* newJob(CryptoWorker::Operation operation, const String& peer) {
        auto* job = new (std::nothrow) CryptoWorker::Job;
        if (!job) return nullptr;
        job->operation = operation; job->peer = peer;
        job->generation = requestGeneration ? requestGeneration : RelayWorker::generation(); job->identity = identityGeneration;
        job->devicePrivate = devicePrivateKeyHex; job->devicePublic = devicePublicKeyHex;
        job->userPrivate = userPrivateKeyHex; job->userPublic = userPublicKeyHex;
        return job;
    }
    static void submitJob(CryptoWorker::Job* job) {
        if (!job || job->generation != RelayWorker::generation() || !isConnected() || !CryptoWorker::submit(job)) {
            delete job;
            UI::showErrorToast("Signer busy; retry request");
        }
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
        else
        {
            Serial.println("RemoteSigner::handleSigningRequestEvent() - Unknown method: " + method);
        }
    }

    void handleConnect(DynamicJsonDocument &doc, const String &requestingPubKey)
    {
        String requestId = doc["id"];
        String secret = doc["params"][1];

        Serial.println("RemoteSigner::handleConnect() - Connect request from: " + requestingPubKey);

        if (isClientAuthorized(requestingPubKey.c_str()))
        {
            sendConnectResponse(requestId, secret, requestingPubKey);
            return;
        }

        String secretTrimmed = String(secret);
        secretTrimmed.trim();

        if (secretTrimmed == secretKey)
        {
            Serial.println("RemoteSigner::handleConnect() - Secret key matches, authorizing client");
            addAuthorizedClient(requestingPubKey.c_str());
            sendConnectResponse(requestId, secret, requestingPubKey);
            return;
        }

        promptUserForAuthorization(requestingPubKey, requestId, secret);
    }

    void handleSignEvent(DynamicJsonDocument &doc, const char *requestingPubKey)
    {
        String requestId = doc["id"];

        Serial.println("RemoteSigner::handleSignEvent() - Sign event request from: " + String(requestingPubKey));

        if (!isClientAuthorized(requestingPubKey))
        {
            Serial.println("RemoteSigner::handleSignEvent() - Client not authorized");
            UI::showErrorToast("Unauthorized signing request");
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
            UI::showErrorToast("Invalid event format");
            return;
        }

        // Extract event details
        uint16_t kind = eventParamsDoc["kind"];
        String content = eventParamsDoc["content"].as<String>();
        String tags = eventParamsDoc["tags"].as<String>();
        unsigned long timestamp = eventParamsDoc["created_at"];

        Serial.println("RemoteSigner::handleSignEvent() - Event kind: " + String(kind));

        // Show signing confirmation on display
        displaySigningRequest("Kind " + String(kind), content.substring(0, 30) + "...");

        // Show signing modal
        // UI::showSigningModal();

        auto* job = newJob(CryptoWorker::Operation::Sign, requestingPubKey);
        if (job) {
            job->requestId = requestId; job->data = std::move(content); job->tags = std::move(tags);
            job->timestamp = timestamp; job->kind = kind; job->completion = Relay::Completion::SignedEvent;
        }
        submitJob(job);
    }

    static void submitReply(const String& id, const String& result, const String& peer,
                            Relay::Completion completion = Relay::Completion::Response) {
        auto* job = newJob(CryptoWorker::Operation::Reply, peer);
        if (job) { job->requestId = id; job->data = result; job->completion = completion; }
        submitJob(job);
    }
    void handlePing(DynamicJsonDocument& doc, const char* peer) {
        if (isClientAuthorized(peer)) submitReply(doc["id"].as<String>(), "pong", peer);
    }
    void handleGetPublicKey(DynamicJsonDocument& doc, const char* peer) {
        if (isClientAuthorized(peer)) submitReply(doc["id"].as<String>(), userPublicKeyHex, peer);
    }
    static void submitExchange(DynamicJsonDocument& doc, const char* peer, CryptoWorker::Operation op) {
        if (!isClientAuthorized(peer)) return;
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

    bool isClientAuthorized(const char *clientPubKey)
    {
        bool isAuthorised = authorizedClients.indexOf(clientPubKey) != -1;
        if (!isAuthorised)
        {
            Serial.println("RemoteSigner::isClientAuthorized() - Client not found in authorized list: " + String(clientPubKey));
            UI::showErrorToast("Client not authorised");
        }
        return isAuthorised;
    }

    bool checkClientIsAuthorized(const char *clientPubKey, const char *secret)
    {
        // Check if client is already authorized
        if (isClientAuthorized(clientPubKey))
        {
            return true;
        }

        // Check if secret matches current secret key
        String secretTrimmed = String(secret);
        secretTrimmed.trim();

        if (secretTrimmed == secretKey)
        {
            Serial.println("RemoteSigner::checkClientIsAuthorized() - Secret key matches, authorizing client");
            addAuthorizedClient(clientPubKey);
            UI::showSuccessToast("Client authorised");
            return true;
        }

        // For now, reject clients that don't have the secret
        // User authorization dialog is now handled in handleConnect
        return false;
    }

    // Structure to store pending authorization request
    struct PendingAuthRequest {
        String clientPubKey;
        String requestId;
        String secret;
        bool isActive = false;
        uint32_t generation = 0;
    };
    static PendingAuthRequest pendingAuth;

    void sendConnectResponse(const String &requestId, const String &secret, const String &clientPubKey) {
        submitReply(requestId, "ack", clientPubKey, Relay::Completion::Connect);
    }

    bool promptUserForAuthorization(const String &requestingNpub, const String &requestId, const String &secret)
    {
        Serial.println("RemoteSigner::promptUserForAuthorization() - Prompting user for: " + requestingNpub);

        // Store pending request
        pendingAuth.clientPubKey = requestingNpub;
        pendingAuth.requestId = requestId;
        pendingAuth.secret = secret;
        pendingAuth.isActive = true;
        pendingAuth.generation = requestGeneration ? requestGeneration : RelayWorker::generation();

        // Show user confirmation dialog
        String truncatedPubkey = requestingNpub.substring(0, 16) + "...";
        String message = "Allow client to connect?\n\nClient: " + truncatedPubkey;
        
        UI::showConfirmationDialog("Client Authorization", message, [](bool approved) {
            if (!pendingAuth.isActive) return;
            if (pendingAuth.generation != RelayWorker::generation() || !isConnected()) {
                pendingAuth.isActive = false;
                UI::showErrorToast("Connection changed; retry authorization");
                return;
            }
            
            if (approved) {
                requestGeneration = pendingAuth.generation;
                addAuthorizedClient(pendingAuth.clientPubKey.c_str());
                sendConnectResponse(pendingAuth.requestId, pendingAuth.secret, pendingAuth.clientPubKey);
                requestGeneration = 0;
                Serial.println("RemoteSigner::promptUserForAuthorization() - User approved client: " + pendingAuth.clientPubKey);
            } else {
                UI::showErrorToast("Client authorization denied");
                Serial.println("RemoteSigner::promptUserForAuthorization() - User denied client: " + pendingAuth.clientPubKey);
            }
            
            pendingAuth.isActive = false;
        });
        
        // Return false since we're handling this asynchronously
        return false;
    }

    void addAuthorizedClient(const char *clientPubKey)
    {
        if (authorizedClients.indexOf(clientPubKey) == -1)
        {
            // Check if we need to make space
            int currentCount = getAuthorizedClientCount();

            if (currentCount >= MAX_AUTHORIZED_CLIENTS)
            {
                // Remove oldest client (LRU - first one in the list)
                removeOldestClient();
                Serial.println("RemoteSigner::addAuthorizedClient() - Removed oldest client to make space");
            }

            if (authorizedClients.length() > 0)
            {
                authorizedClients += "|";
            }
            authorizedClients += clientPubKey;
            saveConfigToPreferences();
            Serial.println("RemoteSigner::addAuthorizedClient() - Client authorized: " + String(clientPubKey));
            Serial.println("Total authorized clients: " + String(getAuthorizedClientCount()));
        }
    }

    int getAuthorizedClientCount()
    {
        if (authorizedClients.length() == 0)
            return 0;

        int count = 1;
        for (int i = 0; i < authorizedClients.length(); i++)
        {
            if (authorizedClients.charAt(i) == '|')
            {
                count++;
            }
        }
        return count;
    }

    void removeOldestClient()
    {
        if (authorizedClients.length() == 0)
            return;

        int firstSeparator = authorizedClients.indexOf('|');
        if (firstSeparator == -1)
        {
            // Only one client, remove it entirely
            authorizedClients = "";
        }
        else
        {
            // Remove first client and its separator
            authorizedClients = authorizedClients.substring(firstSeparator + 1);
        }

        ++identityGeneration;
        RelayWorker::invalidate();
        CryptoWorker::invalidate();
        Serial.println("RemoteSigner::removeOldestClient() - Removed oldest client");
    }

    bool trySaveConfigToPreferences()
    {
        Preferences prefs;
        if (!prefs.begin("signer", false))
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

        if (prefs.putString("auth_clients", authorizedClients) == 0)
        {
            Serial.println("RemoteSigner::trySaveConfigToPreferences() - Failed to save auth_clients (size: " + String(authorizedClients.length()) + " chars)");
            success = false;
        }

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
        authorizedClients = "";
        saveConfigToPreferences();
        Serial.println("RemoteSigner::clearAllAuthorizedClients() - All authorized clients cleared");
    }

    void processLoop() {
        if (!signer_initialized) return;
        bool online = WiFiManager::isConnected();
        bool available = online && !WiFiManager::isBackgroundOperationsPaused();
        RelayWorker::setAvailable(available);
        if (online && !timeSyncStarted) {
            configTime(0, 0, "pool.ntp.org"); sntp_set_sync_interval(60000); timeSyncStarted = true;
        }
        static uint32_t lastGeneration = 0;
        uint32_t generation = RelayWorker::generation();
        if (generation != lastGeneration) { CryptoWorker::invalidate(); lastGeneration = generation; }
        // Process at most one incoming frame and one crypto completion per UI tick.
        std::unique_ptr<CryptoWorker::Job> job(CryptoWorker::take());
        if (job && job->generation == RelayWorker::generation() && job->identity == identityGeneration && isConnected()) {
            if (!job->success) UI::showErrorToast("Crypto operation failed; retry request");
            else if (job->operation == CryptoWorker::Operation::DecryptRequest) {
                requestGeneration = job->generation;
                handleDecryptedRequest(job->peer, job->output);
                requestGeneration = 0;
            }
            else if (!isClientAuthorized(job->peer.c_str()))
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
                    if (RelayWorker::ready()) {
                        requestGeneration = event->generation;
                        handleSigningRequestEvent(event->peer, event->data);
                        requestGeneration = 0;
                    }
                    else UI::showErrorToast("Waiting for relay; retry request");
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
