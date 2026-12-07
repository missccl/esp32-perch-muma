#include "wifi_portal.h"

#include <Arduino.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <qrcode.h>
#include <stdio.h>
#include <string.h>

#include "birdnet_link.h"
#include "board_config.h"
#include "display.h"

namespace {
constexpr const char* NVS_NAMESPACE = "perch_wifi";
constexpr uint16_t DNS_PORT = 53;

DNSServer s_dns;
WebServer s_http(80);
bool s_active = false;
bool s_pendingExit = false;
uint32_t s_pendingExitAt = 0;
char s_apSsid[24] = "Perch-Setup";

void makeApSsid() {
    const uint64_t mac = ESP.getEfuseMac();
    const uint16_t suffix = (uint16_t)((mac >> 32) ^ (mac & 0xFFFFU));
    snprintf(s_apSsid, sizeof(s_apSsid), "Perch-%04X", (unsigned)suffix);
}

int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool decodeHex(const char* hex, char* out, size_t cap) {
    if (!hex || !out || cap == 0) return false;
    if (strcmp(hex, "-") == 0) {
        out[0] = '\0';
        return true;
    }
    const size_t len = strlen(hex);
    if ((len % 2) != 0 || (len / 2) >= cap) return false;
    for (size_t i = 0; i < len; i += 2) {
        const int hi = hexVal(hex[i]);
        const int lo = hexVal(hex[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i / 2] = (char)((hi << 4) | lo);
    }
    out[len / 2] = '\0';
    return true;
}

String jsonEscape(const String& s) {
    String out;
    out.reserve(s.length() + 8);
    for (size_t i = 0; i < s.length(); i++) {
        const char c = s[i];
        if (c == '\\' || c == '"') {
            out += '\\';
            out += c;
        } else if ((unsigned char)c >= 0x20) {
            out += c;
        }
    }
    return out;
}

void drawCenteredText(int16_t y, uint8_t size, uint16_t fg, uint16_t bg, const char* text) {
    const int16_t charW = 6 * (int16_t)size;
    const int16_t width = (int16_t)strlen(text) * charW;
    int16_t x = (board::LCD_WIDTH - width) / 2;
    if (x < 0) x = 0;
    Arduino_GFX& gfx = displayGfx();
    gfx.setTextSize(size);
    gfx.setTextColor(fg, bg);
    gfx.setCursor(x, y);
    gfx.print(text);
}

void renderQrCallback(esp_qrcode_handle_t qrcode) {
    Arduino_GFX& gfx = displayGfx();
    const int qrSize = esp_qrcode_get_size(qrcode);
    constexpr int16_t boxSize = 156;
    constexpr int16_t boxX = (board::LCD_WIDTH - boxSize) / 2;
    constexpr int16_t boxY = 28;

    gfx.fillRect(boxX, boxY, boxSize, boxSize, RGB565_WHITE);
    if (qrSize <= 0) return;

    // Leave at least 2 modules of white quiet zone around the QR code.
    int scale = (boxSize - 16) / qrSize;
    if (scale < 2) scale = 2;
    const int16_t drawPx = (int16_t)(qrSize * scale);
    const int16_t startX = boxX + (boxSize - drawPx) / 2;
    const int16_t startY = boxY + (boxSize - drawPx) / 2;

    for (int y = 0; y < qrSize; y++) {
        for (int x = 0; x < qrSize; x++) {
            if (esp_qrcode_get_module(qrcode, x, y)) {
                gfx.fillRect(startX + x * scale, startY + y * scale, scale, scale, RGB565_BLACK);
            }
        }
    }
}

void drawPortalScreen() {
    Arduino_GFX& gfx = displayGfx();
    gfx.fillScreen(RGB565_BLACK);
    drawCenteredText(7, 2, RGB565_WHITE, RGB565_BLACK, "WIFI SETUP");

    char qrPayload[64];
    snprintf(qrPayload, sizeof(qrPayload), "WIFI:T:nopass;S:%s;;", s_apSsid);
    esp_qrcode_config_t cfg = ESP_QRCODE_CONFIG_DEFAULT();
    cfg.display_func = renderQrCallback;
    cfg.max_qrcode_version = 6;
    cfg.qrcode_ecc_level = ESP_QRCODE_ECC_MED;
    esp_qrcode_generate(&cfg, qrPayload);

    char apLine[36];
    snprintf(apLine, sizeof(apLine), "AP: %s", s_apSsid);
    drawCenteredText(192, 1, rgb565(120, 235, 200), RGB565_BLACK, apLine);
    drawCenteredText(206, 1, RGB565_WHITE, RGB565_BLACK, "http://192.168.4.1");
    drawCenteredText(222, 1, rgb565(140, 150, 165), RGB565_BLACK, "TAP OR BOOT TO SKIP");
}

const char PORTAL_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="zh-Hant-HK">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Perch Wi-Fi 配網</title>
<style>
body{font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",sans-serif;background:#fafbfc;color:#10161f;margin:0;padding:20px;line-height:1.5}
main{max-width:420px;margin:0 auto}
h1{font-size:20px;margin:0 0 6px}
p{color:#52606f;font-size:14px;margin:0 0 16px}
label{display:block;font-size:13px;font-weight:600;margin:12px 0 4px}
input{width:100%;box-sizing:border-box;padding:10px 12px;font-size:15px;border:1px solid #b9c2ce;border-radius:4px;background:#fff}
button{margin-top:14px;padding:10px 16px;font-size:14px;font-weight:600;border-radius:4px;border:1px solid #10161f;background:#10161f;color:#fff;cursor:pointer}
button.sec{background:#fff;color:#10161f;border-color:#b9c2ce;margin-left:8px}
#nets{margin:12px 0;display:flex;flex-direction:column;gap:6px}
.net{text-align:left;margin:0;padding:8px 10px;background:#fff;color:#10161f;border:1px solid #d8dee7;font-weight:500;display:flex;justify-content:space-between}
.hint{font-size:12px;color:#6b7785;margin-top:12px}
</style>
</head>
<body>
<main>
<h1>Perch Wi-Fi 配網</h1>
<p>選擇或輸入 2.4 GHz Wi-Fi 名稱與密碼，儲存後裝置將自動連接並記住此網絡。</p>
<div><button type="button" class="sec" style="margin-left:0" onclick="scan()">掃描附近 Wi-Fi</button></div>
<div id="nets"></div>
<form method="POST" action="/save">
<label for="ssid">Wi-Fi 名稱 (SSID，僅支援 2.4 GHz)</label>
<input id="ssid" name="ssid" required maxlength="32" autocomplete="off" placeholder="輸入 Wi-Fi 名稱">
<label for="pass">Wi-Fi 密碼 (開放網絡可留空)</label>
<input id="pass" name="pass" type="password" maxlength="64" autocomplete="off" placeholder="輸入密碼">
<label for="server">雲端 BirdNET 伺服器 URL (可選，留空用區域網絡主機)</label>
<input id="server" name="server" type="url" maxlength="160" autocomplete="off" placeholder="https://用戶名稱-perch-birdnet.hf.space">
<button type="submit">儲存並連線</button>
</form>
<p class="hint">填寫 Hugging Face Spaces / Cloud Run 位址後，無需室內電腦即可在花園直接識鳥。</p>
</main>
<script>
async function scan(){
  const box=document.getElementById('nets');
  box.textContent='正在掃描 2.4 GHz 網絡…';
  try{
    const r=await fetch('/scan');
    const list=await r.json();
    box.textContent='';
    if(!list.length){box.textContent='未發現網絡，請手動輸入。';return;}
    for(const item of list){
      const b=document.createElement('button');
      b.type='button';b.className='net';
      b.innerHTML='<span></span><span></span>';
      b.children[0].textContent=item.ssid;
      b.children[1].textContent=item.rssi+' dBm';
      b.onclick=()=>{document.getElementById('ssid').value=item.ssid;document.getElementById('pass').focus();};
      box.appendChild(b);
    }
  }catch(e){box.textContent='掃描失敗，請手動輸入 SSID。';}
}
scan();
</script>
</body>
</html>)HTML";

void handleRoot() {
    s_http.send_P(200, "text/html; charset=utf-8", PORTAL_HTML);
}

void handleScan() {
    const int n = WiFi.scanNetworks(false, false);
    String json = "[";
    int emitted = 0;
    for (int i = 0; i < n && emitted < 12; i++) {
        const String ssid = WiFi.SSID(i);
        if (!ssid.length()) continue;
        bool dup = false;
        for (int j = 0; j < i; j++) {
            if (WiFi.SSID(j) == ssid) {
                dup = true;
                break;
            }
        }
        if (dup) continue;
        if (emitted > 0) json += ",";
        json += "{\"ssid\":\"";
        json += jsonEscape(ssid);
        json += "\",\"rssi\":";
        json += String(WiFi.RSSI(i));
        json += "}";
        emitted++;
    }
    json += "]";
    WiFi.scanDelete();
    s_http.send(200, "application/json; charset=utf-8", json);
}

void handleSave() {
    String ssid = s_http.arg("ssid");
    String pass = s_http.arg("pass");
    String server = s_http.arg("server");
    ssid.trim();
    server.trim();
    if (!ssid.length() || ssid.length() > 32 || pass.length() > 64 || server.length() > 160) {
        s_http.send(400, "text/html; charset=utf-8",
                    "<!doctype html><meta charset=utf-8><body style='font-family:sans-serif;padding:20px'>"
                    "<h2>輸入參數無效</h2><p><a href='/'>返回重試</a></p></body>");
        return;
    }
    wifiConfigSave(ssid.c_str(), pass.c_str());
    if (server.length() > 0) {
        wifiServerUrlSave(server.c_str());
    }
    Serial.printf("wifi: saved via portal ssid=%s server=%s\n", ssid.c_str(), server.c_str());
    s_http.send(200, "text/html; charset=utf-8",
                "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
                "<body style='font-family:sans-serif;padding:24px;color:#10161f'>"
                "<h2>已儲存設定</h2>"
                "<p>開發板正在關閉配網熱點並連接至您的 Wi-Fi，請切回正常網絡。</p></body>");
    s_pendingExit = true;
    s_pendingExitAt = millis() + 700;
}

void handleRedirect() {
    s_http.sendHeader("Location", "http://192.168.4.1/", true);
    s_http.send(302, "text/plain", "");
}
}  // namespace

bool wifiConfigLoad(char* ssid, size_t ssidCap, char* pass, size_t passCap) {
    if (ssid && ssidCap) ssid[0] = '\0';
    if (pass && passCap) pass[0] = '\0';

    Preferences prefs;
    if (prefs.begin(NVS_NAMESPACE, true)) {
        String s = prefs.getString("ssid", "");
        String p = prefs.getString("pass", "");
        prefs.end();
        if (s.length() > 0) {
            if (ssid && ssidCap) snprintf(ssid, ssidCap, "%s", s.c_str());
            if (pass && passCap) snprintf(pass, passCap, "%s", p.c_str());
            return true;
        }
    }

    if (strlen(PERCH_WIFI_SSID) > 0) {
        if (ssid && ssidCap) snprintf(ssid, ssidCap, "%s", PERCH_WIFI_SSID);
        if (pass && passCap) snprintf(pass, passCap, "%s", PERCH_WIFI_PASSWORD);
        return true;
    }
    return false;
}

bool wifiConfigSave(const char* ssid, const char* pass) {
    if (!ssid || !ssid[0]) return false;
    Preferences prefs;
    if (!prefs.begin(NVS_NAMESPACE, false)) return false;
    prefs.putString("ssid", ssid);
    prefs.putString("pass", pass ? pass : "");
    prefs.end();
    return true;
}

void wifiConfigClear() {
    Preferences prefs;
    if (prefs.begin(NVS_NAMESPACE, false)) {
        prefs.remove("ssid");
        prefs.remove("pass");
        prefs.end();
    }
}

bool wifiConfigHasSsid() {
    char ssid[36];
    char pass[68];
    return wifiConfigLoad(ssid, sizeof(ssid), pass, sizeof(pass));
}

bool wifiServerUrlLoad(char* url, size_t cap) {
    if (url && cap) url[0] = '\0';
    Preferences prefs;
    if (!prefs.begin(NVS_NAMESPACE, true)) return false;
    String s = prefs.getString("server", "");
    prefs.end();
    s.trim();
    while (s.endsWith("/")) s.remove(s.length() - 1);
    if (!s.length()) return false;
    if (url && cap) snprintf(url, cap, "%s", s.c_str());
    return true;
}

bool wifiServerUrlSave(const char* url) {
    Preferences prefs;
    if (!prefs.begin(NVS_NAMESPACE, false)) return false;
    if (!url || !url[0]) {
        prefs.remove("server");
        prefs.end();
        return true;
    }
    String clean(url);
    clean.trim();
    while (clean.endsWith("/")) clean.remove(clean.length() - 1);
    if (!clean.length()) {
        prefs.remove("server");
        prefs.end();
        return true;
    }
    if (!clean.startsWith("http://") && !clean.startsWith("https://")) {
        prefs.end();
        return false;
    }
    prefs.putString("server", clean);
    prefs.end();
    return true;
}

bool wifiServerUrlConfigured() {
    char url[164];
    return wifiServerUrlLoad(url, sizeof(url));
}

bool wifiPortalIsActive() { return s_active; }

void wifiPortalStart() {
    if (s_active) {
        drawPortalScreen();
        return;
    }
    makeApSsid();
    s_pendingExit = false;
    WiFi.disconnect(false, false);
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1), IPAddress(255, 255, 255, 0));
    WiFi.softAP(s_apSsid);
    delay(100);

    s_dns.setErrorReplyCode(DNSReplyCode::NoError);
    s_dns.start(DNS_PORT, "*", IPAddress(192, 168, 4, 1));

    s_http.on("/", HTTP_GET, handleRoot);
    s_http.on("/scan", HTTP_GET, handleScan);
    s_http.on("/save", HTTP_POST, handleSave);
    s_http.on("/generate_204", HTTP_GET, handleRedirect);
    s_http.on("/hotspot-detect.html", HTTP_GET, handleRedirect);
    s_http.on("/ncsi.txt", HTTP_GET, handleRedirect);
    s_http.on("/connecttest.txt", HTTP_GET, handleRedirect);
    s_http.on("/fwlink", HTTP_GET, handleRedirect);
    s_http.onNotFound(handleRedirect);
    s_http.begin();

    s_active = true;
    drawPortalScreen();
    Serial.printf("WIFI_PORTAL_STARTED ap=%s ip=192.168.4.1\n", s_apSsid);
}

void wifiPortalStop(bool reconnectSta) {
    if (!s_active) return;
    s_http.stop();
    s_dns.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    s_active = false;
    s_pendingExit = false;
    Serial.println("WIFI_PORTAL_STOPPED");
    if (reconnectSta) {
        linkReconnectWifi();
    }
}

bool wifiPortalLoop() {
    if (!s_active) return false;
    s_dns.processNextRequest();
    s_http.handleClient();
    if (s_pendingExit && (int32_t)(millis() - s_pendingExitAt) >= 0) {
        wifiPortalStop(true);
        return true;
    }
    return false;
}

void wifiPortalPrintStatus() {
    char ssid[36];
    char pass[68];
    const bool configured = wifiConfigLoad(ssid, sizeof(ssid), pass, sizeof(pass));
    const bool connected = WiFi.status() == WL_CONNECTED;
    Serial.printf("WIFI_STATUS configured=%d ssid=%s connected=%d ip=%s portal=%d\n",
                  configured ? 1 : 0,
                  configured ? ssid : "",
                  connected ? 1 : 0,
                  connected ? WiFi.localIP().toString().c_str() : "0.0.0.0",
                  s_active ? 1 : 0);
}

bool wifiPortalSetFromHex(const char* hexSsid, const char* hexPass) {
    char ssid[36];
    char pass[68];
    if (!decodeHex(hexSsid, ssid, sizeof(ssid)) || !ssid[0]) {
        Serial.println("WIFI_SET_ERROR invalid_ssid");
        return false;
    }
    if (!decodeHex(hexPass ? hexPass : "-", pass, sizeof(pass))) {
        Serial.println("WIFI_SET_ERROR invalid_pass");
        return false;
    }
    if (!wifiConfigSave(ssid, pass)) {
        Serial.println("WIFI_SET_ERROR nvs_write");
        return false;
    }
    if (s_active) {
        wifiPortalStop(false);
    }
    linkReconnectWifi();
    Serial.printf("WIFI_SET_OK ssid=%s\n", ssid);
    return true;
}

void wifiPortalPrintServerUrl() {
    char url[164] = {0};
    const bool configured = wifiServerUrlLoad(url, sizeof(url));
    Serial.printf("SERVER_URL configured=%d url=%s\n", configured ? 1 : 0, configured ? url : "");
}

bool wifiPortalSetServerFromHex(const char* hexUrl) {
    char url[164] = {0};
    if (!decodeHex(hexUrl ? hexUrl : "-", url, sizeof(url))) {
        Serial.println("SERVER_SET_ERROR invalid_hex");
        return false;
    }
    if (!wifiServerUrlSave(url)) {
        Serial.println("SERVER_SET_ERROR invalid_url");
        return false;
    }
    if (url[0]) {
        Serial.printf("SERVER_SET_OK url=%s\n", url);
    } else {
        Serial.println("SERVER_SET_OK cleared");
    }
    return true;
}
