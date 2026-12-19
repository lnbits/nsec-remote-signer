#pragma once
#include "signer_relays.h"

namespace ConfigPortal {
enum class Page { Edit, Defaults, Saved };
constexpr char HTML_TYPE[] = "text/html; charset=utf-8";
constexpr const char* FIELDS[] = {"relay_url", "relay_url_2", "relay_url_3"};
static_assert(sizeof(FIELDS) / sizeof(*FIELDS) == Relay::MAX_RELAYS, "Match the relay pool");

inline std::string escape(const char* value) {
    std::string result;
    for (const char* p = value; p && *p; ++p) {
        switch (*p) {
        case '&': result += "&amp;"; break;
        case '"': result += "&quot;"; break;
        case '<': result += "&lt;"; break;
        case '>': result += "&gt;"; break;
        default: result += *p;
        }
    }
    return result;
}

// Captive portal browsers may disable JavaScript. Render all values on the ESP.
inline std::string page(const Nostr::RelayPool& pool, const char* publicKey,
                        const char* bunker, Page view) {
    const bool saved = view == Page::Saved;
    const bool preview = view == Page::Defaults;
    std::string html = R"html(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Nostr Remote Signer</title>
<style>
*{box-sizing:border-box}
body{margin:0;padding:16px;background:#f4f5f7;color:#222831;font:16px/1.45 system-ui,sans-serif}
main{max-width:600px;margin:0 auto;padding:24px;background:white;border:1px solid #dedfe3;border-radius:12px}
h1{font-size:1.5rem;margin:0 0 18px}h2{font-size:1.12rem;margin:22px 0 4px}
label,summary{font-weight:600}label{display:block;margin:14px 0 5px}
input,button,.back{display:block;width:100%;padding:11px;border-radius:6px;font:inherit}
input{border:1px solid #959da8}small{display:block;color:#475364;font-size:.88rem;margin:5px 0}
button,.back{border:0;margin-top:20px;background:#176440;color:white;text-align:center;cursor:pointer;text-decoration:none}
summary{cursor:pointer}details{margin-top:18px}code{display:block;overflow-wrap:anywhere;padding:10px;background:#f1f4f7;border-radius:6px;margin-top:5px;font-size:.88rem}
a{color:#176440}
@media(max-width:440px){body{padding:8px}main{padding:15px}}
</style></head><body><main>)html";
    html += saved ? "<h1>Configuration saved</h1>" : "<h1>Nostr Remote Signer</h1>";
    if (*publicKey) {
        html += "<strong>Public key</strong><code>" + escape(publicKey) + "</code>";
    }
    if (saved) {
        html += "<h2>Nostr relays</h2>";
        for (unsigned i = 0; i < pool.count(); ++i)
            html += "<code>" + escape(pool.url(i)) + "</code>";
        html += "<p>Exit AP mode on the signer to reconnect to WiFi.</p>";
    } else {
        if (preview) {
            html += "<p>Default relays filled in. Save to apply them. <a href=\"/\">Cancel</a></p>";
        } else if (!Relay::usesDefaults(pool)) {
            html += "<p><a href=\"/?defaults=1\">Fill in default relays</a></p>";
        }
        html += R"html(<form action="/config" method="post" autocomplete="off">
<label for="private_key">Nostr private key</label>
<input type="password" id="private_key" name="private_key" maxlength="64"
 pattern="[a-fA-F0-9]{64}" autocomplete="new-password" spellcheck="false" autocapitalize="none")html";
        html += *publicKey ? "><small>Leave blank to keep the saved key. Enter 64 hex characters to replace it.</small>"
                           : " required><small>Enter the 64-character hex key only on your device's hotspot.</small>";
        html += "<h2>Nostr relays</h2><small>Enter one to three different wss:// URLs. Leave unused fields blank.</small>";
        for (unsigned i = 0; i < Relay::MAX_RELAYS; ++i) {
            const std::string name = FIELDS[i];
            const char* url = preview ? (i < Relay::DEFAULT_COUNT ? Relay::DEFAULTS[i] : "") : pool.url(i);
            html += "<label for=\"" + name + "\">Relay ";
            html += char('1' + i);
            html += i ? " (optional)</label>" : "</label>";
            html += "<input type=\"text\" autocapitalize=\"none\" spellcheck=\"false\" maxlength=\"192\" id=\"" +
                    name + "\" name=\"" + name + "\" placeholder=\"wss://\" value=\"" + escape(url) + "\"";
            html += i ? ">" : " required>";
        }
        html += "<small>Defaults are " + escape(Relay::DEFAULTS[0]) + " and " + escape(Relay::DEFAULTS[1]) + ".</small>";
        html += "<button type=\"submit\">Save configuration</button></form>";
    }
    if (!preview && *publicKey && *bunker) {
        html += "<details><summary>Pairing URL</summary><small>Only share this link with the app you want to pair.</small><code>" +
                escape(bunker) + "</code></details>";
    }
    if (saved) html += "<a class=\"back\" href=\"/\">Back to configuration</a>";
    return html + "</main></body></html>";
}
}
