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
const char* FIREBASE_TOKEN = "";

const int CURRENT_VERSION = 2;

// ============================================================================
// AP / provisioning configuration
// ============================================================================
const char* AP_PASSWORD       = "12345678";  // min 8 chars, or nullptr for open AP
const uint8_t BOOT_BUTTON_PIN = 0;           // GPIO0 = BOOT button on DevKitC-1

// Hold BOOT for this long after boot to enter AP mode.
constexpr uint32_t AP_TRIGGER_HOLD_MS = 10000;
constexpr uint32_t BUTTON_DEBOUNCE_MS = 30;
constexpr uint32_t PROVISION_CONNECT_TIMEOUT_MS = 20000;
constexpr uint32_t OTA_CHECK_INTERVAL_MS = 10000UL; // check for OTA updates every 10 seconds (for testing; increase in production)

// ============================================================================
// NVM keys — DO NOT CHANGE across releases (OTA depends on these)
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
  uint8_t b[6];
  for (int i = 0; i < 6; i++) b[i] = (mac >> (8 * i)) & 0xFF;

  snprintf(g_deviceId, sizeof(g_deviceId), "%s-%02X%02X%02X%02X%02X%02X",  //a4:cb:8f:d9:62:2c
           PROJECT_SHORT_NAME, b[0], b[1], b[2], b[3], b[4], b[5]);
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

static bool g_bootAckAttempted = false;
static uint32_t g_lastOtaCheckAt = 0;

// ============================================================================
// NVM helpers
// ============================================================================
static bool load_wifi_creds(String& ssid, String& pass) {
  Preferences prefs;
  if (!prefs.begin(NVS_NAMESPACE, true)) {
    Serial.println("[NVM] open failed (read)");
    return false;
  }
  ssid = prefs.getString(NVS_KEY_SSID, "");
  pass = prefs.getString(NVS_KEY_PASS, "");
  prefs.end();

  if (ssid.length() == 0) {
    Serial.println("[NVM] no credentials stored");
    return false;
  }
  Serial.printf("[NVM] loaded SSID='%s' pass=%s\n",
                ssid.c_str(), pass.length() ? "(set)" : "(empty)");
  return true;
}

static bool save_wifi_creds(const String& ssid, const String& pass) {
  Preferences prefs;
  if (!prefs.begin(NVS_NAMESPACE, false)) {
    Serial.println("[NVM] open failed (write)");
    return false;
  }
  bool ok = prefs.putString(NVS_KEY_SSID, ssid) > 0 &&
            prefs.putString(NVS_KEY_PASS, pass) > 0;
  prefs.end();
  Serial.printf("[NVM] save %s\n", ok ? "OK" : "FAILED");
  return ok;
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
    input, select { width: 100%; box-sizing: border-box; padding: 10px 12px; font-size: 1rem;
            border: 1px solid #ccd; border-radius: 8px; }
    button { margin-top: 22px; width: 100%; padding: 12px; font-size: 1rem; border: 0;
             border-radius: 8px; background: #2563eb; color: #fff; font-weight: 600; }
    button:active { background: #1d4ed8; }
    button:disabled { opacity: 0.6; }
    button.secondary { margin-top: 8px; background: #e8eefc; color: #1d4ed8; }
    .msg { min-height: 1.2em; margin-top: 14px; font-size: 0.9rem; color: #b91c1c; }
  </style>
</head>
<body>
  <div class="card">
    <h1>Device Setup</h1>
    <p class="sub">Select a nearby network or enter its name, then connect.</p>
    <form id="wifi-form" method="POST" action="/save">
      <label for="networks">Nearby networks</label>
      <select id="networks" hidden>
        <option value="">Select a scanned network</option>
      </select>
      <button id="scan-button" class="secondary" type="button">Scan nearby networks</button>
      <label for="ssid">WiFi Name (SSID)</label>
      <input id="ssid" name="ssid" type="text" maxlength="32" required autocomplete="off">
      <label for="pass">WiFi Password</label>
      <input id="pass" name="pass" type="password" maxlength="64" autocomplete="off">
      <button id="submit-button" type="submit">Connect &amp; Save</button>
    </form>
    <p id="status" class="msg" role="status" aria-live="polite"></p>
  </div>
  <script>
    const form = document.getElementById('wifi-form');
    const ssidInput = document.getElementById('ssid');
    const networkSelect = document.getElementById('networks');
    const scanButton = document.getElementById('scan-button');
    const submitButton = document.getElementById('submit-button');
    const status = document.getElementById('status');

    scanButton.addEventListener('click', async () => {
      scanButton.disabled = true;
      scanButton.textContent = 'Scanning...';
      status.textContent = '';
      try {
        const response = await fetch('/scan');
        const result = await response.json();
        if (!response.ok) throw new Error(result.error || 'Scan failed. Try again.');

        networkSelect.replaceChildren(new Option('Select a scanned network', ''));
        result.networks.forEach(network => {
          const option = new Option(
            `${network.ssid} - ${network.rssi} dBm - ${network.secure ? 'secured' : 'open'}`,
            network.ssid
          );
          networkSelect.add(option);
        });
        networkSelect.hidden = false;
        status.textContent = result.networks.length
          ? `Found ${result.networks.length} network(s).`
          : 'No networks found. You can enter the SSID manually.';
      } catch (error) {
        status.textContent = error.message || 'Scan failed. Try again.';
      } finally {
        scanButton.disabled = false;
        scanButton.textContent = 'Scan nearby networks';
      }
    });

    networkSelect.addEventListener('change', () => {
      if (networkSelect.value) ssidInput.value = networkSelect.value;
    });

    form.addEventListener('submit', async event => {
      event.preventDefault();
      submitButton.disabled = true;
      submitButton.textContent = 'Connecting...';
      status.textContent = 'Checking the WiFi connection...';
      try {
        const response = await fetch(form.action, {
          method: 'POST',
          body: new URLSearchParams(new FormData(form))
        });
        const body = await response.text();
        if (!response.ok) throw new Error(body || 'Could not connect. Please try again.');
        document.open();
        document.write(body);
        document.close();
      } catch (error) {
        status.textContent = error.message || 'Could not connect. Please try again.';
        submitButton.disabled = false;
        submitButton.textContent = 'Connect & Save';
      }
    });
  </script>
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

static void handle_ap_scan() {
  Serial.println("[AP] scanning for WiFi networks");
  const int count = WiFi.scanNetworks();
  if (count < 0) {
    Serial.printf("[AP] WiFi scan failed: %d\n", count);
    WiFi.scanDelete();
    apServer.send(503, "application/json", "{\"error\":\"Network scan failed. Try again.\"}");
    return;
  }

  JsonDocument response;
  JsonArray networks = response["networks"].to<JsonArray>();
  for (int i = 0; i < count; ++i) {
    const String ssid = WiFi.SSID(i);
    if (ssid.length() == 0) continue;

    JsonObject network = networks.add<JsonObject>();
    network["ssid"] = ssid;
    network["rssi"] = WiFi.RSSI(i);
    network["secure"] = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
  }

  String body;
  serializeJson(response, body);
  WiFi.scanDelete();
  apServer.send(200, "application/json", body);
  Serial.printf("[AP] scan complete: %d network(s)\n", count);
}

static void handle_ap_root() {
  apServer.send(200, "text/html", AP_PAGE_HTML);
}

static void handle_ap_save() {
  if (!apServer.hasArg("ssid") || apServer.arg("ssid").length() == 0) {
    Serial.println("[AP] save rejected: empty SSID");
    apServer.send(400, "text/plain", "SSID is required. Please try again.");
    return;
  }

  String ssid = apServer.arg("ssid");
  String pass = apServer.hasArg("pass") ? apServer.arg("pass") : "";
  if (ssid.length() > 32 || pass.length() > 64) {
    Serial.println("[AP] save rejected: SSID or password is too long");
    apServer.send(400, "text/plain", "SSID or password is too long. Please try again.");
    return;
  }

  Serial.printf("[AP] save SSID='%s' pass=%s\n",
                ssid.c_str(), pass.length() ? "(set)" : "(empty)");

  WiFi.setAutoReconnect(false);
  WiFi.begin(ssid.c_str(), pass.c_str());
  const uint32_t connectStartedAt = millis();
  while (WiFi.status() != WL_CONNECTED &&
         millis() - connectStartedAt < PROVISION_CONNECT_TIMEOUT_MS) {
    delay(250);
  }

  if (WiFi.status() != WL_CONNECTED) {
    Serial.printf("[AP] connection failed for SSID='%s'; credentials not saved\n",
                  ssid.c_str());
    WiFi.disconnect(false, false);
    apServer.send(503, "text/plain",
                  "Could not connect to that WiFi network. Check the SSID and password, then try again.");
    return;
  }

  Serial.printf("[AP] connected to '%s' IP=%s\n",
                ssid.c_str(), WiFi.localIP().toString().c_str());
  if (!save_wifi_creds(ssid, pass)) {
    apServer.send(500, "text/plain",
                  "Connected, but credentials could not be saved. Please try again.");
    return;
  }

  WiFi.setAutoReconnect(true);
  apServer.send(200, "text/html", AP_DONE_HTML);
  delay(1500);
  ESP.restart();
}

static void start_ap_mode() {
  String apSsid = String(g_deviceId);

  Serial.println("[AP] starting");
  WiFi.disconnect(true);
  WiFi.mode(WIFI_AP_STA);

  bool ok = (AP_PASSWORD && strlen(AP_PASSWORD) >= 8)
              ? WiFi.softAP(apSsid.c_str(), AP_PASSWORD)
              : WiFi.softAP(apSsid.c_str());

  if (!ok) {
    Serial.println("[AP] softAP start FAILED, restarting");
    delay(2000);
    ESP.restart();
  }

  Serial.printf("[AP] SSID='%s' pass=%s\n",
                apSsid.c_str(),
                (AP_PASSWORD && strlen(AP_PASSWORD) >= 8) ? "(set)" : "(open)");
  Serial.printf("[AP] portal ready at http://%s\n",
                WiFi.softAPIP().toString().c_str());

  apServer.on("/", HTTP_GET, handle_ap_root);
  apServer.on("/scan", HTTP_GET, handle_ap_scan);
  apServer.on("/save", HTTP_POST, handle_ap_save);
  apServer.onNotFound([]() {
    apServer.sendHeader("Location", "/", true);
    apServer.send(302, "text/plain", "");
  });
  apServer.begin();

  // Blocking — reboot to leave AP mode.
  while (true) {
    apServer.handleClient();
    delay(10);
  }
}

// ============================================================================
// Runtime BOOT button watcher (active-low on GPIO0)
// ----------------------------------------------------------------------------
// Holding GPIO0 during reset selects the ESP32 ROM download mode. To enter AP
// mode, press BOOT after reset has completed and keep it held for the threshold.
// ============================================================================
struct ButtonWatch {
  bool     lastReading = false;
  bool     pressed     = false;
  uint32_t changedAt   = 0;
  uint32_t pressedAt   = 0;
  bool     fired       = false;

  void begin() {
    pinMode(BOOT_BUTTON_PIN, INPUT_PULLUP);
    lastReading = (digitalRead(BOOT_BUTTON_PIN) == LOW);
    pressed     = lastReading;
    changedAt   = millis();
    pressedAt   = changedAt;
  }

  // Returns true exactly once when the hold threshold is reached.
  bool poll() {
    const uint32_t now = millis();
    const bool reading = (digitalRead(BOOT_BUTTON_PIN) == LOW);

    if (reading != lastReading) {
      lastReading = reading;
      changedAt   = now;
    }

    if ((now - changedAt) >= BUTTON_DEBOUNCE_MS && reading != pressed) {
      pressed = reading;
      if (pressed) {
        pressedAt = now;
        fired     = false;
        Serial.println("[BTN] pressed");
      } else {
        Serial.printf("[BTN] released after %lu ms\n",
                      (unsigned long)(now - pressedAt));
      }
    }

    if (pressed && reading && !fired &&
        (now - pressedAt) >= AP_TRIGGER_HOLD_MS) {
      fired = true;
      return true;
    }
    return false;
  }
};

static ButtonWatch g_button;

static void enter_ap_if_button_held() {
  if (g_button.poll()) {
    Serial.println("[BTN] long-press -> AP mode");
    start_ap_mode();
  }
}

// ============================================================================
// WiFi connect — retries indefinitely, while still watching for BOOT long-press.
// ============================================================================
static void connect_wifi(const String& ssid, const String& pass) {
  Serial.printf("[WIFI] connecting to '%s'\n", ssid.c_str());
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(ssid.c_str(), pass.c_str());

  uint32_t lastStatusAt = millis();
  while (WiFi.status() != WL_CONNECTED) {
    enter_ap_if_button_held();

    const uint32_t now = millis();
    if (now - lastStatusAt >= 10000) {
      Serial.printf("\n[WIFI] still connecting... status=%d\n", WiFi.status());
      lastStatusAt = now;
    }
    delay(20);
  }

  enter_ap_if_button_held();
  Serial.printf("\n[WIFI] connected IP=%s RSSI=%d\n",
                WiFi.localIP().toString().c_str(), WiFi.RSSI());
}

// ============================================================================
// OTA boot acknowledgement and periodic checks
// ============================================================================
static void send_boot_ack_once() {
  if (g_bootAckAttempted) return;
  g_bootAckAttempted = true;

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[BOOT_ACK] skipped (no WiFi)");
    return;
  }

  JsonDocument ack;
  ack["device_id"] = g_deviceId;
  ack["version"]   = CURRENT_VERSION;
  ack["boot_ts"]   = millis();
  send_ota_ack(otaConfig, ack);
}

static void check_ota_periodically() {
  const uint32_t now = millis();
  if (WiFi.status() != WL_CONNECTED ||
      now - g_lastOtaCheckAt < OTA_CHECK_INTERVAL_MS) {
    return;
  }

  g_lastOtaCheckAt = now;
  Serial.println("[OTA] periodic update check");
  check_ota(otaConfig);
}

// ============================================================================
// setup
// ============================================================================
void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println();
  Serial.println("[BOOT] === starting ===");

  build_device_id();
  Serial.printf("[BOOT] device_id=%s fw=v%d\n", g_deviceId, CURRENT_VERSION);

  // Start button tracking; a held button is acted on after the full hold time.
  g_button.begin();

  // First-time setup: no creds in NVM -> AP mode.
  String ssid, pass;
  if (!load_wifi_creds(ssid, pass)) {
    Serial.println("[BOOT] no creds -> AP mode");
    start_ap_mode();
  }

  connect_wifi(ssid, pass);
  send_boot_ack_once();
  Serial.printf("[OTA] current version=%d\n", CURRENT_VERSION);
  check_ota(otaConfig);
  g_lastOtaCheckAt = millis();

  Serial.println("[BOOT] setup complete -> loop()");
}

// ============================================================================
// loop
// ============================================================================
void loop() {
  // Long-press BOOT after boot -> AP mode.
  enter_ap_if_button_held();
  check_ota_periodically();

  // --------------------------------------------------------------------------
  // Your application code here.
  // --------------------------------------------------------------------------

  delay(10);  // poll at ~100 Hz
}