#include "crypto_cache.h"
#include "bounded_json.h"
#include "ui_updates.h"
#include "remote_signer.h"
#include "relay_state.h"
#include "relay_protocol.h"
#include "relay_socket.h"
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

    // WebSocket client
    static RelaySocket webSocket;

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
    static Relay::Connection connection;
    static Relay::Deliveries deliveries;
    static Relay::Fragments fragments;
    static const char* reconnectReason = nullptr;
    static bool closingTransport = false;
    static uint32_t sessionGeneration = 0;

    // SNTP runs in the network stack, never waiting for a reply on the UI task.
    static bool timeSyncStarted = false;

    // Status callback
    static signer_status_callback_t status_callback = nullptr;
    static signing_confirmation_callback_t signing_callback = nullptr;
    static lv_obj_t *status_label = nullptr;

    // Memory allocation for JSON documents
    static DynamicJsonDocument relayDoc(0);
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

        signer_initialized = true;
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
        nostr::crypto::clearCaches();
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
        Serial.println("RemoteSigner: Loaded devicePrivateKeyHex: " + devicePrivateKeyHex);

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
                Serial.println("devicePrivateKeyHex loaded from prefs: " + devicePrivateKeyHex);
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

    static void requestReconnect(const char* reason) {
        if (connection.phase != Relay::Connection::Stopped && !closingTransport)
            reconnectReason = reason;
    }

    static void closeSession() {
        // Never called inside a WebSocket callback (its receive frame is live).
        closingTransport = true;
        webSocket.closeTransport();
        closingTransport = false;
        reconnectReason = nullptr;
        ++sessionGeneration;
        fragments.reset();
        nostr::crypto::clearCaches();
        bool signedResponsePending = false;
        for (const auto& pending : deliveries.entries)
            signedResponsePending |= pending.id[0] && pending.completion == Relay::Completion::SignedEvent;
        if (deliveries.clear()) UI::showErrorToast("Response delivery unknown; connection lost");
        if (signedResponsePending && signing_callback) signing_callback(false);
    }

    void connectToRelay() {
        if (!signer_initialized || relayUrl.isEmpty()) return;
        connection.request(millis()); // Repeated notifications do not reset backoff.
        displayConnectionStatus(isConnected());
    }

    void disconnect() {
        connection.stop(); // Explicit disconnect disables all future attempts.
        closeSession();
        displayConnectionStatus(false);
        if (status_callback) status_callback(false, "Disconnected");
    }

    static bool sendResponse(String& wire, Relay::Completion completion = Relay::Completion::Response) {
        // Extract just the event ID without allocating a second ciphertext copy.
        char id[65];
        int slot = Relay::outgoingId(wire.c_str(), wire.length(), id) && isConnected()
            ? deliveries.add(id, millis(), completion) : -1;
        if (slot < 0) {
            UI::showErrorToast("Response not sent; retry request");
            return false;
        }
        if (!webSocket.sendTXT(wire)) {
            deliveries.remove(slot);
            UI::showErrorToast("Response delivery unknown; send failed");
            requestReconnect("Response send failed");
            return false;
        }
        Serial.println("Response sent; awaiting relay acknowledgement");
        return true;
    }

    void resetWebsocketFragmentState() { fragments.reset(); }
    bool isFragmentInProgress() { return fragments.active; }
    void handleFragment(uint8_t* payload, size_t length, bool isBinary, bool isLast) {
        if (isBinary || !fragments.append(payload, length, millis())) {
            fragments.reset();
            requestReconnect("Invalid or oversized fragmented message");
            return;
        }
        if (isLast) {
            handleWebsocketMessage(nullptr, const_cast<uint8_t*>(fragments.data()), fragments.size);
            fragments.reset();
        }
    }

    void websocketEvent(WStype_t type, uint8_t *payload, size_t length) {
        if (closingTransport || connection.phase == Relay::Connection::Stopped) return;
        switch (type) {
        case WStype_DISCONNECTED:
            requestReconnect("Connection lost");
            break;
        case WStype_CONNECTED: {
            connection.connected(millis());
            String subscription = "[\"REQ\",\"signer\",{\"kinds\":[24133],\"#p\":[\"" + devicePublicKeyHex + "\"],\"limit\":0}]";
            if (devicePublicKeyHex.isEmpty() || !webSocket.sendTXT(subscription)) {
                requestReconnect("Subscription send failed");
                break;
            }
            displayConnectionStatus(true);
            if (status_callback) status_callback(true, "Connected");
            break;
        }
        case WStype_TEXT:
            if (fragments.active) requestReconnect("Overlapping fragmented messages");
            else handleWebsocketMessage(nullptr, payload, length);
            break;
        case WStype_FRAGMENT_TEXT_START:
            if (!fragments.start(millis())) requestReconnect("Overlapping fragmented messages");
            else handleFragment(payload, length, false, false);
            break;
        case WStype_FRAGMENT:
        case WStype_FRAGMENT_FIN:
            handleFragment(payload, length, false, type == WStype_FRAGMENT_FIN);
            break;
        case WStype_BIN:
        case WStype_FRAGMENT_BIN_START:
            requestReconnect("Unsupported binary relay message");
            break;
        case WStype_PONG:
            if (length == sizeof(uint32_t)) {
                uint32_t token;
                memcpy(&token, payload, sizeof(token));
                connection.pong(token);
            }
            break;
        case WStype_PING:
            // The library replies automatically. A server ping is not our pong.
            break;
        case WStype_ERROR:
            requestReconnect("WebSocket error");
            break;
        default: break;
        }
    }

    void handleWebsocketMessage(void *arg, uint8_t *data, size_t len) {
        if (reconnectReason) return;
        if (nostr::json::parse(relayDoc, reinterpret_cast<const char*>(data), len,
                nostr::json::MAX_ENVELOPE_BYTES, nostr::json::MAX_ENVELOPE_CAPACITY)) return;
        if (!relayDoc.is<JsonArray>() || !relayDoc[0].is<const char*>()) return;
        JsonString type = relayDoc[0].as<JsonString>();
        if (type.size() != strlen(type.c_str())) return;
        if (strcmp(type.c_str(), "OK") == 0) {
            if (!Relay::acknowledgement(relayDoc)) return;
            const char* id = relayDoc[1];
            int slot = deliveries.find(id);
            if (slot < 0) return; // Unsolicited, duplicate or late acknowledgement.
            auto completion = deliveries.entries[slot].completion;
            bool accepted = relayDoc[2];
            deliveries.remove(slot);
            if (!accepted) UI::showErrorToast("Relay rejected response; retry request");
            else if (completion == Relay::Completion::Connect) {
                UI::loadScreen(UI::SCREEN_SIGNER_STATUS);
                UI::showSuccessToast("Client response accepted by relay");
            }
            if (completion == Relay::Completion::SignedEvent && signing_callback)
                signing_callback(accepted);
            Serial.println(accepted ? "Relay accepted response" : "Relay rejected response");
            return;
        }
        if (strcmp(type.c_str(), "CLOSED") == 0) {
            if (relayDoc.size() == 3 && relayDoc[1].is<const char*>() &&
                relayDoc[1].as<JsonString>().size() == 6 &&
                strcmp(relayDoc[1], "signer") == 0 && relayDoc[2].is<const char*>())
                requestReconnect("Relay closed signer subscription");
            return;
        }
        if (strcmp(type.c_str(), "NOTICE") == 0) {
            Serial.println("Relay sent a notice"); // Do not print arbitrary relay payloads.
            return;
        }
        if (!nostr::json::isSigningEnvelope(relayDoc)) return;
        if (relayDoc[1].as<JsonString>().size() != 6 || strcmp(relayDoc[1], "signer") != 0) return;
        if (deliveries.full()) {
            UI::showErrorToast("Waiting for relay acknowledgements; retry request");
            return;
        }
        String sender = relayDoc[2]["pubkey"].as<String>();
        String ciphertext = relayDoc[2]["content"].as<String>();
        handleSigningRequestEvent(sender, ciphertext);
    }

    void handleSigningRequestEvent(const String& requestingPubKey, String& ciphertext)
    {
        // Do not emit relay events dated at the Unix epoch before initial sync.
        // The caller can retry once the asynchronous clock has synchronized.
        if (getUnixTimestamp() == 0) {
            UI::showErrorToast("Waiting for time sync; retry request");
            return;
        }
        String decryptedMessage = ciphertext.indexOf("?iv=") >= 0
            ? nostr::decryptNip04Ciphertext(ciphertext, devicePrivateKeyHex, requestingPubKey)
            : executeDecryptMessageNip44(ciphertext, devicePrivateKeyHex, requestingPubKey);

        if (decryptedMessage.length() == 0)
        {
            Serial.println("RemoteSigner::handleSigningRequestEvent() - Failed to decrypt message");
            UI::showErrorToast("Message decryption failed");
            return;
        }

        // Parse the decrypted JSON
        DeserializationError error = nostr::json::parse(eventDoc, decryptedMessage.c_str(), decryptedMessage.length(),
            nostr::json::MAX_REQUEST_BYTES, nostr::json::MAX_REQUEST_CAPACITY);
        if (error)
        {
            Serial.println("RemoteSigner::handleSigningRequestEvent() - JSON parsing failed: " + String(error.c_str()));
            UI::showErrorToast("Invalid request format");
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

        // Sign the event using user's keypair (not device keypair)
        String signedEvent = nostr::getNote(
            userPrivateKeyHex.c_str(),
            userPublicKeyHex.c_str(),
            timestamp,
            content,
            kind,
            tags);

        // Escape quotes in the signed event for JSON response
        signedEvent.replace("\\", "\\\\");
        signedEvent.replace("\"", "\\\"");

        // Create response
        String responseMsg = "{\"id\":\"" + requestId + "\",\"result\":\"" + signedEvent + "\"}";

        // Update modal to show broadcasting status
        // UI::updateSigningModalText("Broadcasting");

        // Encrypt and send response using device keypair for NIP-46 communication
        String encryptedResponse = nostr::getEncryptedDm(
            devicePrivateKeyHex.c_str(),
            devicePublicKeyHex.c_str(),
            requestingPubKey,
            24133,
            getUnixTimestamp(),
            responseMsg,
            "nip44");

        if (!sendResponse(encryptedResponse, Relay::Completion::SignedEvent)) return;
        Serial.println("RemoteSigner::handleSignEvent() - Event signed and response sent");

        // Hide signing modal after 250ms delay as requested
        // UI::hideSigningModalDelayed(250);

        // Show notification on device screen
        UI::showEventSignedNotification(String(kind), content);

        // Signing is local; response acceptance is reported by the relay OK handler.
    }

    void handlePing(DynamicJsonDocument &doc, const char *requestingPubKey)
    {
        String requestId = doc["id"];

        if (!isClientAuthorized(requestingPubKey))
        {
            return;
        }

        String responseMsg = "{\"id\":\"" + requestId + "\",\"result\":\"pong\"}";

        String encryptedResponse = nostr::getEncryptedDm(
            devicePrivateKeyHex.c_str(),
            devicePublicKeyHex.c_str(),
            requestingPubKey,
            24133,
            getUnixTimestamp(),
            responseMsg,
            "nip44");

        if (!sendResponse(encryptedResponse)) return;
        Serial.println("RemoteSigner::handlePing() - Pong sent to: " + String(requestingPubKey));
    }

    void handleGetPublicKey(DynamicJsonDocument &doc, const char *requestingPubKey)
    {
        String requestId = doc["id"];

        if (!isClientAuthorized(requestingPubKey))
        {
            return;
        }

        String responseMsg = "{\"id\":\"" + requestId + "\",\"result\":\"" + userPublicKeyHex + "\"}";

        String encryptedResponse = nostr::getEncryptedDm(
            devicePrivateKeyHex.c_str(),
            devicePublicKeyHex.c_str(),
            requestingPubKey,
            24133,
            getUnixTimestamp(),
            responseMsg,
            "nip44");

        if (!sendResponse(encryptedResponse)) return;
        Serial.println("RemoteSigner::handleGetPublicKey() - Public key sent to: " + String(requestingPubKey));
    }

    void handleNip04Encrypt(DynamicJsonDocument &doc, const char *requestingPubKey)
    {
        if (!isClientAuthorized(requestingPubKey))
        {
            return;
        }

        String requestId = doc["id"];
        String thirdPartyPubKey = doc["params"][0];
        String plaintext = doc["params"][1];

        String encryptedMessage = nostr::getCipherText(userPrivateKeyHex.c_str(), thirdPartyPubKey.c_str(), plaintext);
        String responseMsg = "{\"id\":\"" + requestId + "\",\"result\":\"" + encryptedMessage + "\"}";

        String encryptedResponse = nostr::getEncryptedDm(
            devicePrivateKeyHex.c_str(),
            devicePublicKeyHex.c_str(),
            requestingPubKey,
            24133,
            getUnixTimestamp(),
            responseMsg,
            "nip04");

        if (!sendResponse(encryptedResponse)) return;
        Serial.println("RemoteSigner::handleNip04Encrypt() - NIP-04 encryption completed");
    }

    void handleNip04Decrypt(DynamicJsonDocument &doc, const char *requestingPubKey)
    {
        if (!isClientAuthorized(requestingPubKey))
        {
            return;
        }

        String requestId = doc["id"];
        String thirdPartyPubKey = doc["params"][0];
        String cipherText = doc["params"][1];

        String decryptedMessage = nostr::decryptNip04Ciphertext(cipherText, userPrivateKeyHex, thirdPartyPubKey);
        String responseMsg = "{\"id\":\"" + requestId + "\",\"result\":\"" + decryptedMessage + "\"}";

        String encryptedResponse = nostr::getEncryptedDm(
            devicePrivateKeyHex.c_str(),
            devicePublicKeyHex.c_str(),
            requestingPubKey,
            24133,
            getUnixTimestamp(),
            responseMsg,
            "nip04");

        if (!sendResponse(encryptedResponse)) return;
        Serial.println("RemoteSigner::handleNip04Decrypt() - NIP-04 decryption completed");
    }

    void handleNip44Encrypt(DynamicJsonDocument &doc, const char *requestingPubKey)
    {
        if (!isClientAuthorized(requestingPubKey))
        {
            return;
        }

        String requestId = doc["id"];
        String thirdPartyPubKey = doc["params"][0];
        String plaintext = doc["params"][1];

        // Use NIP-44 encryption functions
        String encryptedMessage = executeEncryptMessageNip44(plaintext, userPrivateKeyHex, thirdPartyPubKey);
        String responseMsg = "{\"id\":\"" + requestId + "\",\"result\":\"" + encryptedMessage + "\"}";

        String encryptedResponse = nostr::getEncryptedDm(
            devicePrivateKeyHex.c_str(),
            devicePublicKeyHex.c_str(),
            requestingPubKey,
            24133,
            getUnixTimestamp(),
            responseMsg,
            "nip44");

        if (!sendResponse(encryptedResponse)) return;
        Serial.println("RemoteSigner::handleNip44Encrypt() - NIP-44 encryption completed");
    }

    void handleNip44Decrypt(DynamicJsonDocument &doc, const char *requestingPubKey)
    {
        if (!isClientAuthorized(requestingPubKey))
        {
            return;
        }

        String requestId = doc["id"];
        String thirdPartyPubKey = doc["params"][0];
        String cipherText = doc["params"][1];

        // Use NIP-44 decryption functions
        String decryptedMessage = executeDecryptMessageNip44(cipherText, userPrivateKeyHex, thirdPartyPubKey);
        String responseMsg = "{\"id\":\"" + requestId + "\",\"result\":\"" + decryptedMessage + "\"}";

        String encryptedResponse = nostr::getEncryptedDm(
            devicePrivateKeyHex.c_str(),
            devicePublicKeyHex.c_str(),
            requestingPubKey,
            24133,
            getUnixTimestamp(),
            responseMsg,
            "nip44");

        if (!sendResponse(encryptedResponse)) return;
        Serial.println("RemoteSigner::handleNip44Decrypt() - NIP-44 decryption completed");
    }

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
        // TODO: NDK doesnt support NIP46 responses with result containing the secret.
        // So until NDK fixes this, respond with ack only.
        // String responseMsg = secret.length() > 0 ? "{\"id\":\"" + requestId + "\",\"result\":\"" + secret + "\"}" : "{\"id\":\"" + requestId + "\",\"result\":\"ack\"}";
        String responseMsg = "{\"id\":\"" + requestId + "\",\"result\":\"ack\"}";

        Serial.println("RemoteSigner::sendConnectResponse() - Sending connect response");

        String encryptedResponse = nostr::getEncryptedDm(
            devicePrivateKeyHex.c_str(),
            devicePublicKeyHex.c_str(),
            clientPubKey.c_str(),
            24133,
            getUnixTimestamp(),
            responseMsg,
            "nip44");

        if (!sendResponse(encryptedResponse, Relay::Completion::Connect)) return;
        Serial.println("RemoteSigner::sendConnectResponse() - Response sent");
        // Connection success is shown only after a positive relay acknowledgement.
    }

    bool promptUserForAuthorization(const String &requestingNpub, const String &requestId, const String &secret)
    {
        Serial.println("RemoteSigner::promptUserForAuthorization() - Prompting user for: " + requestingNpub);

        // Store pending request
        pendingAuth.clientPubKey = requestingNpub;
        pendingAuth.requestId = requestId;
        pendingAuth.secret = secret;
        pendingAuth.isActive = true;
        pendingAuth.generation = sessionGeneration;

        // Show user confirmation dialog
        String truncatedPubkey = requestingNpub.substring(0, 16) + "...";
        String message = "Allow client to connect?\n\nClient: " + truncatedPubkey;
        
        UI::showConfirmationDialog("Client Authorization", message, [](bool approved) {
            if (!pendingAuth.isActive) return;
            if (pendingAuth.generation != sessionGeneration || !isConnected()) {
                pendingAuth.isActive = false;
                UI::showErrorToast("Connection changed; retry authorization");
                return;
            }
            
            if (approved) {
                addAuthorizedClient(pendingAuth.clientPubKey.c_str());
                sendConnectResponse(pendingAuth.requestId, pendingAuth.secret, pendingAuth.clientPubKey);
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
        nostr::crypto::clearCaches();
        authorizedClients = "";
        saveConfigToPreferences();
        Serial.println("RemoteSigner::clearAllAuthorizedClients() - All authorized clients cleared");
    }

    void processLoop() {
        nostr::crypto::expireCaches();
        if (!signer_initialized) return;
        uint32_t now = millis();
        bool paused = WiFiManager::isBackgroundOperationsPaused();
        bool online = WiFiManager::isConnected();
        if (!online || paused) {
            if (connection.phase == Relay::Connection::Connecting ||
                connection.phase == Relay::Connection::Connected) {
                closeSession();
                connection.failed(now);
                displayConnectionStatus(false);
                if (status_callback) status_callback(false, paused ? "Relay paused" : "WiFi disconnected");
            }
            return;
        }
        if (!timeSyncStarted) {
            configTime(0, 0, "pool.ntp.org");
            sntp_set_sync_interval(60000);
            timeSyncStarted = true;
        }
        if (connection.due(now)) {
            closeSession();
            // Existing relay URL semantics retained: secure host on port 443.
            String hostname = relayUrl;
            hostname.replace("wss://", "");
            hostname.replace("ws://", "");
            webSocket.beginSSL(hostname.c_str(), 443, "/");
            webSocket.onEvent(websocketEvent);
            connection.begin(now);
            displayConnectionStatus(false);
            if (status_callback) status_callback(false, "Connecting to relay...");
            webSocket.attempt();
        } else if (connection.phase == Relay::Connection::Connecting ||
                   connection.phase == Relay::Connection::Connected) {
            webSocket.poll(); // Never initiates a TCP connection.
        }
        now = millis(); // Socket and signing callbacks can take significant time.
        if (connection.connectExpired(now)) requestReconnect("Connection deadline exceeded");
        if (connection.pongExpired(now)) requestReconnect("Pong deadline exceeded");
        if (fragments.expired(now)) requestReconnect("Fragment deadline exceeded");
        if (!reconnectReason && connection.pingDue(now)) sendPing();
        bool expired = false;
        for (size_t i = 0; i < Relay::Deliveries::CAPACITY; ++i) {
            if (deliveries.expired(i, now)) {
                if (deliveries.entries[i].completion == Relay::Completion::SignedEvent && signing_callback)
                    signing_callback(false);
                deliveries.remove(i);
                expired = true;
            }
        }
        if (expired) UI::showErrorToast("Response delivery unknown; no relay acknowledgement");
        if (reconnectReason) {
            Serial.println(String("Relay recovery: ") + reconnectReason);
            closeSession();
            connection.failed(millis());
            displayConnectionStatus(false);
            if (status_callback) status_callback(false, "Waiting to reconnect");
        }
    }

    void sendPing() {
        if (!isConnected() || connection.awaitingPong) return;
        uint32_t token = esp_random();
        connection.pingSent(millis(), token);
        if (!webSocket.sendPing(reinterpret_cast<uint8_t*>(&token), sizeof(token)))
            requestReconnect("Ping send failed");
    }

    bool isInitialized()
    {
        return signer_initialized;
    }

    bool isConnected()
    {
        return connection.phase == Relay::Connection::Connected && !reconnectReason && webSocket.isConnected();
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
            String statusText;
            uint32_t statusColor;

            if (connected)
            {
                statusText = "Relay: Connected";
                statusColor = 0x00FF00; // Green
            }
            else if (connection.phase == Relay::Connection::Connecting)
            {
                statusText = "Relay: Connecting...";
                statusColor = 0xFFA500; // Orange
            }
            else if (connection.phase == Relay::Connection::Waiting)
            {
                statusText = "Relay: Waiting to reconnect";
                statusColor = 0xFFA500;
            }
            else
            {
                statusText = "Relay: Disconnected";
                statusColor = 0x9E9E9E; // Grey
            }

            UIUpdates::statusLabel(status_label, statusText.c_str(), statusColor);
        }
    }

    // Getters
    String getRelayUrl() { return relayUrl; }
    void setRelayUrl(const String &url) {
        if (relayUrl == url) return;
        bool resume = connection.phase != Relay::Connection::Stopped;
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
        nostr::crypto::clearCaches();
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
        nostr::crypto::clearCaches();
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
