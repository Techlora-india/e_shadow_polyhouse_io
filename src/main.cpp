#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include <ArduinoJson.h>

#include "OtaService.h"

// ---- OTA configuration ----
const char* VERSION_URL    = "https://raw.githubusercontent.com/Techlora-india/e_shadow_polyhouse_io/main/var.txt";
const char* FIRMWARE_URL   = "https://raw.githubusercontent.com/Techlora-india/e_shadow_polyhouse_io/main/releases/firmware.bin";
const char* FIREBASE_TOKEN = "";  // optional

const int CURRENT_VERSION = 1;

// ---- AP mode config ----
const char* AP_PASSWORD        = "12345678";  // min 8 chars, or nullptr for open AP
const uint8_t BOOT_BUTTON_PIN  = 0;           // GPIO0 = BOOT button on most dev boards

// ---- NVM ----
Preferences prefs;
const char* NVS_NAMESPACE = "wifi";
const char* NVS_KEY_SSID  = "ssid";
const char* NVS_KEY_PASS  = "pass";

// ---- Device ID (built from MAC at runtime) ----
static char g_deviceId[32];

OtaConfig otaConfig = {
  CURRENT_VERSION,
  VERSION_URL,
  FIRMWARE_URL,
  g_deviceId,
  nullptr,        // use default boot_ack base URL
  FIREBASE_TOKEN
};

// ---- Build "text-<MAC>" device id ----
static void build_device_id() {
  uint64_t mac = ESP.getEfuseMac();
  snprintf(g_deviceId, sizeof(g_deviceId), "text-%04X%08X",
           (uint16_t)(mac >> 32), (uint32_t)mac);
  Serial.print("Device ID: ");
  Serial.println(g_deviceId);
}

// ---- Boot button check ----
static bool is_boot_button_held() {
  pinMode(BOOT_BUTTON_PIN, INPUT_PULLUP);
  delay(50);
  return digitalRead(BOOT_BUTTON_PIN) == LOW;
}

// ---- NVM helpers ----
static bool load_wifi_creds(String& ssid, String& pass) {
  prefs.begin(NVS_NAMESPACE, true);  // read-only
  ssid = prefs.getString(NVS_KEY_SSID, "");
  pass = prefs.getString(NVS_KEY_PASS, "");
  prefs.end();
  return ssid.length() > 0;
}

static void save_wifi_creds(const String& ssid, const String& pass) {
  prefs.begin(NVS_NAMESPACE, false);
  prefs.putString(NVS_KEY_SSID, ssid);
  prefs.putString(NVS_KEY_PASS, pass);
  prefs.end();
}

// ---- AP mode (blocking until reset) ----
static void start_ap_mode() {
  String apSsid = String(g_deviceId);  // e.g. "text-A1B2C3D4E5F6"

  WiFi.disconnect(true);
  WiFi.mode(WIFI_AP);

  bool ok = (AP_PASSWORD && strlen(AP_PASSWORD) >= 8)
              ? WiFi.softAP(apSsid.c_str(), AP_PASSWORD)
              : WiFi.softAP(apSsid.c_str());

  Serial.println("=== AP MODE ===");
  Serial.print("SSID: "); Serial.println(apSsid);
  Serial.print("IP:   "); Serial.println(WiFi.softAPIP());
  Serial.println(ok ? "AP started" : "AP start FAILED");

  // TODO: plug in your provisioning web server here later.
  while (true) delay(1000);
}

// ---- Connect to WiFi using stored creds ----
static bool connect_wifi(const String& ssid, const String& pass) {
  Serial.printf("WiFi: connecting to %s", ssid.c_str());
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid.c_str(), pass.c_str());

  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("WiFi: connected, IP = ");
    Serial.println(WiFi.localIP());
    return true;
  }
  Serial.println("WiFi: connection failed");
  return false;
}

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n=== Booting ===");

  build_device_id();

  // Boot button held -> AP mode (overrides everything)
  if (is_boot_button_held()) {
    Serial.println("BOOT button held — entering AP mode");
    start_ap_mode();
  }

  // Load creds from NVM
  String ssid, pass;
  if (!load_wifi_creds(ssid, pass)) {
    Serial.println("No WiFi creds in NVM — entering AP mode");
    start_ap_mode();
  }

  // Connect (no AP fallback on timeout — just continue offline)
  if (!connect_wifi(ssid, pass)) {
    Serial.println("WiFi connect failed — continuing offline");
    return;
  }

  // OTA check (reboots automatically if update applied)
  check_ota(otaConfig);

  // Boot acknowledgement
  JsonDocument ack;
  ack["device_id"] = g_deviceId;
  ack["version"]   = CURRENT_VERSION;
  ack["boot_ts"]   = millis();
  send_ota_ack(otaConfig, ack);
}

void loop() {
  // Your application code here.
  delay(1000);
}