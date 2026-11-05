#pragma once

#include <Arduino.h>
#include <WebSocketsClient.h>
#include <ArduinoJson.h>
#include <lvgl.h>

namespace RemoteSigner {
#ifdef SIGNER_HARDWARE_TEST
    void hardwareTestCommand(char c);
#endif
    // Initialization and cleanup
    void init();
    void cleanup();
    
    // Connection management
    void connectToRelay();
    void disconnect();
    void pauseForNetworkLoss();
    bool isInitialized();
    bool isConnected();
    
    // Configuration management
    void loadConfigFromPreferences();
    void saveConfigToPreferences();
    String getRelayUrl();
    void setRelayUrl(const String& url);
    
    // User keypair management (for signing events)
    String getUserPrivateKey();
    void setUserPrivateKey(const String& privKeyHex);
    String getUserPublicKey();
    
    // Device keypair management (for NIP-46 communication, read-only)
    String getDevicePublicKey();
    
    // Legacy compatibility (maps to user keypair)
    String getPrivateKey();
    void setPrivateKey(const String& privKeyHex);
    String getPublicKey();
    
    String getBunkerUrl();

    bool trySaveConfigToPreferences();
    int getAuthorizedClientCount();
    void removeOldestClient();
    void removeHalfClients();
    
    // NIP-46 protocol handlers
    void handleSigningRequestEvent(const String& requestingPubKey, String& ciphertext);
    void handleConnect(DynamicJsonDocument& doc, const String& requestingPubKey);
    void handleSignEvent(DynamicJsonDocument& doc, const char* requestingPubKey);
    void handlePing(DynamicJsonDocument& doc, const char* requestingPubKey);
    void handleGetPublicKey(DynamicJsonDocument& doc, const char* requestingPubKey);
    void handleNip04Encrypt(DynamicJsonDocument& doc, const char* requestingPubKey);
    void handleNip04Decrypt(DynamicJsonDocument& doc, const char* requestingPubKey);
    void handleNip44Encrypt(DynamicJsonDocument& doc, const char* requestingPubKey);
    void handleNip44Decrypt(DynamicJsonDocument& doc, const char* requestingPubKey);

    void sendConnectResponse(const String& requestId, const String& secret, const String& requestingPubKey);
    
    // Client authorization management
    bool isClientAuthorized(const char* clientPubKey);
    bool promptUserForAuthorization(const String& requestingNpub, const String& requestId, const String& secret, const String& name = "");
    void addAuthorizedClient(const char* clientPubKey);
    bool checkClientIsAuthorized(const char* clientPubKey, const char* secret);
    void clearAllAuthorizedClients();
    int getAuthorizedClientCount();
    
    String getClientKey(int index);
    bool getClientAutomatic(const String& key);
    String getClientKinds(const String& key);
    String getClientAutomaticKinds(const String& key);
    String getClientName(const String& key);
    uint32_t getClientConnectedAt(const String& key);
    bool setClientPolicy(const String& key,bool automatic,const String& kinds,const String& automaticKinds = "",const String* name = nullptr);
    bool revokeClient(const String& key);

    // Device keypair generation (internal use)
    void generateDeviceKeypair();
    void saveDeviceKeypairToPreferences();
    
    // Secret key management
    void refreshSecretKey();
    
    // Connection monitoring
    void processLoop();
    void updateConnectionStatus();
    
    // Time synchronization
    unsigned long getUnixTimestamp();
    
    // Status callbacks
    typedef void (*signer_status_callback_t)(bool connected, const String& status);
    void setStatusCallback(signer_status_callback_t callback);
    
    // UI integration
    void setStatusLabel(lv_obj_t* label);
    void displaySigningRequest(const String& eventKind, const String& content);
    void displayConnectionStatus(bool connected);
    
    // Event signing UI callbacks
    typedef void (*signing_confirmation_callback_t)(bool approved);
    
    // NIP-46 Methods
    namespace Methods {
        extern const char* CONNECT;
        extern const char* SIGN_EVENT;
        extern const char* PING;
        extern const char* GET_PUBLIC_KEY;
        extern const char* NIP04_ENCRYPT;
        extern const char* NIP04_DECRYPT;
        extern const char* NIP44_ENCRYPT;
        extern const char* NIP44_DECRYPT;
    }
}