#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <ArduinoJson.h>

#include "OtaService.h"

// ============================================================================
// Project identity
// ============================================================================
constexpr char PROJECT_SHORT_NAME[] = "EPH";

// ============================================================================
// OTA configuration
// ============================================================================
const char* VERSION_URL    = "https://raw.githubusercontent.com/Techlora-india/e_shadow_polyhouse_io/main/var.txt";
const char* FIRMWARE_URL   = "https://raw.githubusercontent.com/Techlora-india/e_shadow_polyhouse_io/main/releases/firmware.bin";
const char* FIREBASE_TOKEN = "";  // optional

const int CURRENT_VERSION = 1;

// ============================================================================
// AP / provisioning configuration
// ============================================================================
const char* AP_PASSWORD        = "12345678";  // min 8 chars, or nullptr for open AP
const uint8_t BOOT_BUTTON_PIN  = 0;           // GPIO0 = BOOT button on most dev boards

// ============================================================================
// NVM (non-volatile memory) — WiFi credentials
// ============================================================================
static const char* NVS_NAMESPACE = "wifi";
static const char* NVS_KEY_SSID  = "ssid";
static const char* NVS_KEY_PASS  = "pass";

// ============================================================================
// Device ID — built from MAC at runtime
// ============================================================================
static char g_deviceId[32];

static void build_device_id() {
  uint64_t mac = ESP.getEfuseMac();
  snprintf(g_deviceId, sizeof(g_deviceId), "%s-%04X%08X",
           PROJECT_SHORT_NAME,
           (uint16_t)(mac >> 32),
           (uint32_t)mac);
  Serial.print("Device ID: ");
  Serial.println(g_deviceId);
}

static_assert(sizeof(PROJECT_SHORT_NAME) + 13 <= sizeof(g_deviceId),
              "g_deviceId buffer too small for project name + MAC");

// ============================================================================
// OTA config
// ============================================================================
static OtaConfig otaConfig = {
  CURRENT_VERSION,
  VERSION_URL,
  FIRMWARE_URL,
  g_deviceId,
  nullptr,
  FIREBASE_TOKEN
};

// ============================================================================
// Boot button check
// ============================================================================
static bool is_boot_button_held() {
  pinMode(BOOT_BUTTON_PIN, INPUT_PULLUP);
  delay(50);
  return digitalRead(BOOT_BUTTON_PIN) == LOW;
}

// ============================================================================
// NVM helpers
// ============================================================================
static bool load_wifi_creds(String& ssid, String& pass) {
  Preferences prefs;
  prefs.begin(NVS_NAMESPACE, true);
  ssid = prefs.getString(NVS_KEY_SSID, "");
  pass = prefs.getString(NVS_KEY_PASS, "");
  prefs.end();
  return ssid.length() > 0;
}

static void save_wifi_creds(const String& ssid, const String& pass) {
  Preferences prefs;
  prefs.begin(NVS_NAMESPACE, false);
  prefs.putString(NVS_KEY_SSID, ssid);
  prefs.putString(NVS_KEY_PASS, pass);
  prefs.end();
}

// ============================================================================
// AP provisioning web server
// ============================================================================
static WebServer apServer(80);

static const char* AP_PAGE_HTML = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width,initial-scale=1">
  <title>Device Setup</title>
  <style>
    body { font-family: system-ui, sans-serif; background: #f2f4f7; margin: 0; padding: 24px; }
    .card { max-width: 420px; margin: 0 auto; background: #fff; border-radius: 12px;
            padding: 24px; box-shadow: 0 2px 12px rgba(0,0,0,0.08); }
    h1 { font-size: 1.3rem; margin: 0 0 4px; }
    p.sub { color: #666; font-size: 0.85rem; margin: 0 0 20px; }
    label { display: block; font-size: 0.85rem; color: #333; margin: 14px 0 6px; }
    input { width: 100%; box-sizing: border-box; padding: 10px 12px; font-size: 1rem;
            border: 1px solid #ccd; border-radius: 8px; }
    button { margin-top: 22px; width: 100%; padding: 12px; font-size: 1rem; border: 0;
             border-radius: 8px; background: #2563eb; color: #fff; font-weight: 600; }
    button:active { background: #1d4ed8; }
    .msg { margin-top: 14px; font-size: 0.9rem; color: #b91c1c; }
  </style>
</head>
<body>
  <div class="card">
    <h1>Device Setup</h1>
    <p class="sub">Enter your WiFi details to connect this device.</p>
    <form method="POST" action="/save">
      <label for="ssid">WiFi Name (SSID)</label>
      <input id="ssid" name="ssid" type="text" required autocomplete="off">
      <label for="pass">WiFi Password</label>
      <input id="pass" name="pass" type="password" autocomplete="off">
      <button type="submit">Connect &amp; Save</button>
    </form>
    %MSG%
  </div>
</body>
</html>
)rawliteral";

static const char* AP_DONE_HTML = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width,initial-scale=1">
  <title>Saved</title>
  <style>
    body { font-family: system-ui, sans-serif; background: #f2f4f7; margin: 0; padding: 24px;
           text-align: center; }
    .card { max-width: 420px; margin: 40px auto; background: #fff; border-radius: 12px;
            padding: 32px 24px; box-shadow: 0 2px 12px rgba(0,0,0,0.08); }
    h1 { font-size: 1.3rem; margin: 0 0 8px; color: #16a34a; }
    p { color: #555; font-size: 0.95rem; }
  </style>
</head>
<body>
  <div class="card">
    <h1>&#10003; Credentials Saved</h1>
    <p>The device will now restart and connect to your WiFi network.</p>
    <p>You can close this page.</p>
  </div>
</body>
</html>
)rawliteral";

static void handle_ap_root() {
  String page = AP_PAGE_HTML;
  page.replace("%MSG%", "");
  apServer.send(200, "text/html", page);
}

static void handle_ap_save() {
  if (!apServer.hasArg("ssid") || apServer.arg("ssid").length() == 0) {
    String page = AP_PAGE_HTML;
    page.replace("%MSG%", "<div class='msg'>SSID is required.</div>");
    apServer.send(400, "text/html", page);
    return;
  }

  String ssid = apServer.arg("ssid");
  String pass = apServer.hasArg("pass") ? apServer.arg("pass") : "";

  Serial.printf("Provisioning: saving SSID '%s'\n", ssid.c_str());
  save_wifi_creds(ssid, pass);

  apServer.send(200, "text/html", AP_DONE_HTML);
  delay(1500);
  ESP.restart();
}

static void start_ap_mode() {
  String apSsid = String(g_deviceId);

  WiFi.disconnect(true);
  WiFi.mode(WIFI_AP);

  bool ok = (AP_PASSWORD && strlen(AP_PASSWORD) >= 8)
              ? WiFi.softAP(apSsid.c_str(), AP_PASSWORD)
              : WiFi.softAP(apSsid.c_str());

  Serial.println("=== AP MODE ===");
  Serial.print("SSID: "); Serial.println(apSsid);
  Serial.print("IP:   "); Serial.println(WiFi.softAPIP());
  Serial.println(ok ? "AP started" : "AP start FAILED");

  if (!ok) {
    Serial.println("AP start failed — restarting");
    delay(2000);
    ESP.restart();
  }

  apServer.on("/", HTTP_GET, handle_ap_root);
  apServer.on("/save", HTTP_POST, handle_ap_save);
  apServer.onNotFound([]() {
    apServer.sendHeader("Location", "/", true);
    apServer.send(302, "text/plain", "");
  });
  apServer.begin();

  Serial.println("Provisioning portal ready at http://" + WiFi.softAPIP().toString());

  while (true) {
    apServer.handleClient();
    delay(10);
  }
}

// ============================================================================
// WiFi connect — blocks until connected
// ============================================================================
static void connect_wifi(const String& ssid, const String& pass) {
  Serial.printf("WiFi: connecting to %s", ssid.c_str());
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(ssid.c_str(), pass.c_str());

  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();

  Serial.print("WiFi: connected, IP = ");
  Serial.println(WiFi.localIP());
}

// ============================================================================
// OTA + boot ack
// ============================================================================
static void run_ota_and_ack() {
  if (WiFi.status() != WL_CONNECTED) return;

  check_ota(otaConfig);

  JsonDocument ack;
  ack["device_id"] = g_deviceId;
  ack["version"]   = CURRENT_VERSION;
  ack["boot_ts"]   = millis();
  send_ota_ack(otaConfig, ack);
}

// ============================================================================
// setup
// ============================================================================
void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n=== Booting ===");

  build_device_id();

  if (is_boot_button_held()) {
    Serial.println("BOOT button held — entering AP mode");
    start_ap_mode();
  }

  String ssid, pass;
  if (!load_wifi_creds(ssid, pass)) {
    Serial.println("No WiFi creds in NVM — entering AP mode");
    start_ap_mode();
  }

  connect_wifi(ssid, pass);
  run_ota_and_ack();
}

// ============================================================================
// loop
// ============================================================================
void loop() {
  // Your application code here.
  delay(1000);
}