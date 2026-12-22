#include "ControlCore.h"
#include "LocalApp.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "cJSON.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

namespace {

constexpr char kTag[] = "polyhouse";
constexpr char kSettingsNamespace[] = "local_ctrl";
constexpr char kSettingsKey[] = "setpoints";
constexpr uint32_t kSettingsMagic = 0x50484F55;
constexpr uint16_t kSettingsVersion = 1;
constexpr float kMinTemperatureC = 5.0f;
constexpr float kMaxTemperatureC = 45.0f;
constexpr float kMinHumidityRhPct = 20.0f;
constexpr float kMaxHumidityRhPct = 95.0f;

struct PersistedSettings {
  uint32_t magic;
  uint16_t version;
  uint16_t reserved;
  float temperature_setpoint_c;
  float humidity_setpoint_rh_pct;
};

struct LocalState {
  float temperature_setpoint_c = 25.0f;
  float humidity_setpoint_rh_pct = 70.0f;
  float temperature_c = 0.0f;
  float humidity_rh_pct = 0.0f;
  float voltage_v = 0.0f;
  float current_a = 0.0f;
  float power_w = 0.0f;
  float energy_kwh = 0.0f;
  float cooling_demand_pct = 0.0f;
  float humidification_demand_pct = 0.0f;
  bool environment_valid = false;
  bool energy_valid = false;
};

SemaphoreHandle_t g_state_mutex = nullptr;
LocalState g_state;

constexpr char kDashboardHtml[] = R"html(
<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#163c35">
<title>Polyhouse local control</title>
<style>
:root{color-scheme:light;--ink:#172b27;--muted:#60716c;--paper:#f3f5ef;--panel:#fff;--line:#dce4dc;--green:#176c55;--green-soft:#e4f2e9;--orange:#b45a2a;--orange-soft:#fbede3;--red:#a63832}
*{box-sizing:border-box}body{margin:0;background:var(--paper);color:var(--ink);font:16px/1.45 "Trebuchet MS",Verdana,sans-serif}
header{background:#163c35;color:#f4f3e8;padding:22px max(20px,calc((100vw - 1060px)/2));display:flex;align-items:center;justify-content:space-between;gap:16px}
h1{font:600 24px/1.1 Georgia,serif;margin:0;letter-spacing:0}header p{margin:6px 0 0;color:#c4d7cc;font-size:13px}.status{border:1px solid #6c8c7e;border-radius:4px;padding:7px 10px;font-size:12px;white-space:nowrap}
main{max-width:1060px;margin:26px auto;padding:0 20px 36px}.section-title{font:600 19px Georgia,serif;margin:27px 0 12px}.grid{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:12px}.tile,.settings,.control{background:var(--panel);border:1px solid var(--line);border-radius:5px;padding:17px}.tile-label{font-size:12px;text-transform:uppercase;color:var(--muted);letter-spacing:0}.value{font:600 30px Georgia,serif;margin:7px 0 2px}.unit{font:14px "Trebuchet MS",Verdana,sans-serif;color:var(--muted)}.detail{font-size:12px;color:var(--muted)}
.lower{display:grid;grid-template-columns:1fr 1fr;gap:12px}.settings form{display:grid;grid-template-columns:1fr 1fr;gap:12px}.field label{display:block;color:var(--muted);font-size:12px;margin-bottom:5px}.field input{width:100%;height:42px;border:1px solid #b8c8bd;border-radius:4px;padding:8px 10px;font:16px "Trebuchet MS",Verdana,sans-serif;color:var(--ink)}button{grid-column:1/-1;background:var(--green);border:0;border-radius:4px;color:#fff;padding:11px 15px;font:600 14px "Trebuchet MS",Verdana,sans-serif;cursor:pointer}button:disabled{opacity:.55;cursor:wait}.notice{min-height:20px;margin:9px 0 0;color:var(--muted);font-size:12px}.demand-row{margin:12px 0 17px}.demand-head{display:flex;justify-content:space-between;font-size:13px;margin-bottom:6px}.track{height:8px;background:#e8ede7;border-radius:1px;overflow:hidden}.fill{height:100%;width:0;background:var(--orange);transition:width .25s ease}.fill.humidity{background:var(--green)}.waiting{color:var(--orange);background:var(--orange-soft);padding:10px 12px;border-left:3px solid var(--orange);font-size:13px;margin-top:12px}.foot{font-size:12px;color:var(--muted);margin:18px 0 0}
@media(max-width:700px){header{align-items:flex-start;flex-direction:column}.grid{grid-template-columns:1fr 1fr}.lower{grid-template-columns:1fr}.value{font-size:26px}}@media(max-width:420px){main{padding:0 12px 24px}.grid{gap:8px}.tile{padding:13px}.value{font-size:23px}.settings form{grid-template-columns:1fr}}
</style>
</head>
<body>
<header><div><h1>Polyhouse Control</h1><p>Local controller · independent of internet and cloud</p></div><span class="status" id="system-status">OUTPUTS INHIBITED</span></header>
<main>
<h2 class="section-title">Live conditions</h2>
<section class="grid" aria-label="Current readings">
  <article class="tile"><div class="tile-label">Air temperature</div><div class="value" id="temperature">--<span class="unit"> °C</span></div><div class="detail" id="temperature-status">Waiting for sensor</div></article>
  <article class="tile"><div class="tile-label">Relative humidity</div><div class="value" id="humidity">--<span class="unit"> %RH</span></div><div class="detail" id="humidity-status">Waiting for sensor</div></article>
  <article class="tile"><div class="tile-label">Meter status</div><div class="value" id="meter-status">--</div><div class="detail">Energy readings</div></article>
  <article class="tile"><div class="tile-label">Voltage</div><div class="value" id="voltage">--<span class="unit"> V</span></div><div class="detail">Meter supplied</div></article>
  <article class="tile"><div class="tile-label">Active power</div><div class="value" id="power">--<span class="unit"> W</span></div><div class="detail" id="current">Current: -- A</div></article>
  <article class="tile"><div class="tile-label">Energy total</div><div class="value" id="energy">--<span class="unit"> kWh</span></div><div class="detail">Meter supplied</div></article>
</section>
<div class="waiting" id="interlock">Outputs are inhibited in this build. Verify sensors, relay polarity, interlocks, and commissioning tuning before enabling actuators.</div>
<div class="lower">
  <section class="settings"><h2 class="section-title" style="margin-top:0">Climate targets</h2>
    <form id="setpoints">
      <div class="field"><label for="temperature-setpoint">Temperature target (°C)</label><input id="temperature-setpoint" type="number" min="5" max="45" step="0.1" required></div>
      <div class="field"><label for="humidity-setpoint">Humidity target (%RH)</label><input id="humidity-setpoint" type="number" min="20" max="95" step="0.1" required></div>
      <button id="save" type="submit">Save local targets</button>
    </form><p class="notice" id="notice" role="status" aria-live="polite">Targets are provisional commissioning values.</p>
  </section>
  <section class="control"><h2 class="section-title" style="margin-top:0">Controller demand</h2>
    <div class="demand-row"><div class="demand-head"><span>Cooling</span><strong id="cooling-demand">0%</strong></div><div class="track"><div class="fill" id="cooling-bar"></div></div></div>
    <div class="demand-row"><div class="demand-head"><span>Humidification</span><strong id="humidity-demand">0%</strong></div><div class="track"><div class="fill humidity" id="humidity-bar"></div></div></div>
    <p class="detail">Demand uses provisional tuning and is informational only; relay outputs remain disabled.</p>
  </section>
</div>
<p class="foot">This local page remains available without Firebase. Sensor and energy values are shown only when valid data is supplied by verified device drivers.</p>
</main>
<script>
const byId=id=>document.getElementById(id);const fmt=(v,d=1)=>Number(v).toFixed(d);
async function refresh(){try{const r=await fetch('/api/state',{cache:'no-store'});if(!r.ok)throw Error('offline');const s=await r.json();byId('system-status').textContent=s.control_enabled?'AUTO READY':'LOCAL · INHIBITED';byId('temperature').innerHTML=s.environment_valid?`${fmt(s.temperature_c)}<span class="unit"> °C</span>`:'--<span class="unit"> °C</span>';byId('humidity').innerHTML=s.environment_valid?`${fmt(s.humidity_rh_pct)}<span class="unit"> %RH</span>`:'--<span class="unit"> %RH</span>';byId('temperature-status').textContent=s.environment_valid?'Sensor data valid':'Sensor offline / unverified';byId('humidity-status').textContent=s.environment_valid?'Sensor data valid':'Sensor offline / unverified';byId('meter-status').textContent=s.energy_valid?'ONLINE':'OFFLINE';byId('voltage').innerHTML=s.energy_valid?`${fmt(s.voltage_v)}<span class="unit"> V</span>`:'--<span class="unit"> V</span>';byId('power').innerHTML=s.energy_valid?`${fmt(s.power_w,0)}<span class="unit"> W</span>`:'--<span class="unit"> W</span>';byId('current').textContent=s.energy_valid?`Current: ${fmt(s.current_a)} A`:'Current: -- A';byId('energy').innerHTML=s.energy_valid?`${fmt(s.energy_kwh,2)}<span class="unit"> kWh</span>`:'--<span class="unit"> kWh</span>';byId('interlock').hidden=s.control_enabled;byId('cooling-demand').textContent=`${fmt(s.cooling_demand_pct,0)}%`;byId('humidity-demand').textContent=`${fmt(s.humidification_demand_pct,0)}%`;byId('cooling-bar').style.width=`${s.cooling_demand_pct}%`;byId('humidity-bar').style.width=`${s.humidification_demand_pct}%`;byId('temperature-setpoint').value=fmt(s.temperature_setpoint_c);byId('humidity-setpoint').value=fmt(s.humidity_setpoint_rh_pct)}catch{byId('system-status').textContent='RECONNECTING'}}
byId('setpoints').addEventListener('submit',async e=>{e.preventDefault();const button=byId('save');button.disabled=true;byId('notice').textContent='Saving…';try{const r=await fetch('/api/setpoints',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({temperature_setpoint_c:Number(byId('temperature-setpoint').value),humidity_setpoint_rh_pct:Number(byId('humidity-setpoint').value)})});const result=await r.json();if(!r.ok)throw Error(result.error||'Could not save targets');byId('notice').textContent='Targets saved to local controller.';await refresh()}catch(err){byId('notice').textContent=err.message}finally{button.disabled=false}});refresh();setInterval(refresh,2000);
</script>
</body></html>
)html";

bool valid_setpoints(float temperature_c, float humidity_rh_pct) {
  return std::isfinite(temperature_c) && std::isfinite(humidity_rh_pct) &&
         temperature_c >= kMinTemperatureC && temperature_c <= kMaxTemperatureC &&
         humidity_rh_pct >= kMinHumidityRhPct && humidity_rh_pct <= kMaxHumidityRhPct;
}

bool save_settings(float temperature_c, float humidity_rh_pct) {
  PersistedSettings settings{kSettingsMagic, kSettingsVersion, 0,
                             temperature_c, humidity_rh_pct};
  nvs_handle_t handle;
  if (nvs_open(kSettingsNamespace, NVS_READWRITE, &handle) != ESP_OK) return false;
  esp_err_t result = nvs_set_blob(handle, kSettingsKey, &settings, sizeof(settings));
  if (result == ESP_OK) result = nvs_commit(handle);
  nvs_close(handle);
  return result == ESP_OK;
}

void load_settings() {
  nvs_handle_t handle;
  if (nvs_open(kSettingsNamespace, NVS_READONLY, &handle) != ESP_OK) return;
  PersistedSettings settings{};
  size_t size = sizeof(settings);
  const esp_err_t result = nvs_get_blob(handle, kSettingsKey, &settings, &size);
  nvs_close(handle);
  if (result == ESP_OK && size == sizeof(settings) &&
      settings.magic == kSettingsMagic && settings.version == kSettingsVersion &&
      valid_setpoints(settings.temperature_setpoint_c,
                      settings.humidity_setpoint_rh_pct)) {
    g_state.temperature_setpoint_c = settings.temperature_setpoint_c;
    g_state.humidity_setpoint_rh_pct = settings.humidity_setpoint_rh_pct;
  }
}

bool copy_state(LocalState& state) {
  if (xSemaphoreTake(g_state_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return false;
  state = g_state;
  xSemaphoreGive(g_state_mutex);
  return true;
}

esp_err_t send_service_unavailable(httpd_req_t* request) {
  httpd_resp_set_status(request, "503 Service Unavailable");
  httpd_resp_set_type(request, "text/plain");
  return httpd_resp_send(request, "State temporarily unavailable",
                         HTTPD_RESP_USE_STRLEN);
}

esp_err_t handle_dashboard(httpd_req_t* request) {
  httpd_resp_set_type(request, "text/html; charset=utf-8");
  httpd_resp_set_hdr(request, "Cache-Control", "no-store");
  return httpd_resp_send(request, kDashboardHtml, HTTPD_RESP_USE_STRLEN);
}

esp_err_t handle_state(httpd_req_t* request) {
  LocalState state;
  if (!copy_state(state)) return send_service_unavailable(request);
  char body[640];
  const int length = std::snprintf(
      body, sizeof(body),
      "{\"temperature_setpoint_c\":%.2f,\"humidity_setpoint_rh_pct\":%.2f,"
      "\"environment_valid\":%s,\"temperature_c\":%.2f,\"humidity_rh_pct\":%.2f,"
      "\"energy_valid\":%s,\"voltage_v\":%.2f,\"current_a\":%.2f,"
      "\"power_w\":%.2f,\"energy_kwh\":%.3f,\"control_enabled\":%s,"
      "\"cooling_demand_pct\":%.1f,\"humidification_demand_pct\":%.1f}",
      state.temperature_setpoint_c, state.humidity_setpoint_rh_pct,
      state.environment_valid ? "true" : "false", state.temperature_c,
      state.humidity_rh_pct, state.energy_valid ? "true" : "false",
      state.voltage_v, state.current_a, state.power_w, state.energy_kwh,
      "false", state.cooling_demand_pct,
      state.humidification_demand_pct);
  if (length < 0 || static_cast<size_t>(length) >= sizeof(body)) {
    return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                               "Response serialization failed");
  }
  httpd_resp_set_type(request, "application/json");
  httpd_resp_set_hdr(request, "Cache-Control", "no-store");
  return httpd_resp_send(request, body, length);
}

esp_err_t handle_setpoints(httpd_req_t* request) {
  constexpr size_t kMaxBodyLength = 192;
  if (request->content_len == 0 || request->content_len > kMaxBodyLength) {
    return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid request size");
  }

  char body[kMaxBodyLength + 1];
  const int received = httpd_req_recv(request, body, request->content_len);
  if (received != static_cast<int>(request->content_len)) {
    return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Incomplete request");
  }
  body[received] = '\0';

  cJSON* root = cJSON_Parse(body);
  cJSON* temperature = root ? cJSON_GetObjectItemCaseSensitive(
                                  root, "temperature_setpoint_c") : nullptr;
  cJSON* humidity = root ? cJSON_GetObjectItemCaseSensitive(
                               root, "humidity_setpoint_rh_pct") : nullptr;
  if (!cJSON_IsNumber(temperature) || !cJSON_IsNumber(humidity) ||
      !valid_setpoints(static_cast<float>(temperature->valuedouble),
                       static_cast<float>(humidity->valuedouble))) {
    if (root) cJSON_Delete(root);
    httpd_resp_set_status(request, "400 Bad Request");
    httpd_resp_set_type(request, "application/json");
    return httpd_resp_send(request,
        "{\"error\":\"Targets must be 5-45 C and 20-95 %RH\"}", HTTPD_RESP_USE_STRLEN);
  }

  const float temperature_c = static_cast<float>(temperature->valuedouble);
  const float humidity_rh_pct = static_cast<float>(humidity->valuedouble);
  cJSON_Delete(root);

  if (!save_settings(temperature_c, humidity_rh_pct)) {
    return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                               "Could not persist targets");
  }

  if (xSemaphoreTake(g_state_mutex, pdMS_TO_TICKS(100)) != pdTRUE) {
    return send_service_unavailable(request);
  }
  g_state.temperature_setpoint_c = temperature_c;
  g_state.humidity_setpoint_rh_pct = humidity_rh_pct;
  xSemaphoreGive(g_state_mutex);

  httpd_resp_set_type(request, "application/json");
  return httpd_resp_send(request, "{\"saved\":true}", HTTPD_RESP_USE_STRLEN);
}

void start_http_server() {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.max_uri_handlers = 4;
  httpd_handle_t server = nullptr;
  ESP_ERROR_CHECK(httpd_start(&server, &config));

  const httpd_uri_t dashboard_uri = {"/", HTTP_GET, handle_dashboard, nullptr};
  const httpd_uri_t state_uri = {"/api/state", HTTP_GET, handle_state, nullptr};
  const httpd_uri_t setpoints_uri = {"/api/setpoints", HTTP_POST, handle_setpoints, nullptr};
  ESP_ERROR_CHECK(httpd_register_uri_handler(server, &dashboard_uri));
  ESP_ERROR_CHECK(httpd_register_uri_handler(server, &state_uri));
  ESP_ERROR_CHECK(httpd_register_uri_handler(server, &setpoints_uri));
}

void start_local_access_point() {
  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  ESP_ERROR_CHECK(esp_netif_create_default_wifi_ap() ? ESP_OK : ESP_FAIL);

  wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&init_config));

  uint8_t mac[6]{};
  ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_STA));
  char ssid[24];
  char password[24];
  std::snprintf(ssid, sizeof(ssid), "EPH-%02X%02X%02X", mac[3], mac[4], mac[5]);
  std::snprintf(password, sizeof(password), "Polyhouse-%02X%02X%02X",
                mac[3], mac[4], mac[5]);

  wifi_config_t wifi_config{};
  std::strncpy(reinterpret_cast<char*>(wifi_config.ap.ssid), ssid,
               sizeof(wifi_config.ap.ssid) - 1);
  std::strncpy(reinterpret_cast<char*>(wifi_config.ap.password), password,
               sizeof(wifi_config.ap.password) - 1);
  wifi_config.ap.ssid_len = std::strlen(ssid);
  wifi_config.ap.channel = 1;
  wifi_config.ap.max_connection = 2;
  wifi_config.ap.authmode = WIFI_AUTH_WPA2_PSK;

  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wifi_config));
  ESP_ERROR_CHECK(esp_wifi_start());
  ESP_LOGI(kTag, "Local HMI: http://192.168.4.1/  SSID=%s  password=%s",
           ssid, password);
}

void control_task(void*) {
  const polyhouse::PidConfig cooling_config{12.0f, 0.05f, 0.0f, 0.0f, 100.0f, 0.5f, 2.0f};
  const polyhouse::PidConfig humidity_config{5.0f, 0.02f, 0.0f, 0.0f, 100.0f, 2.0f, 0.0f};
  polyhouse::PidController cooling(cooling_config);
  polyhouse::PidController humidifying(humidity_config);
  TickType_t last_wake = xTaskGetTickCount();

  for (;;) {
    if (xSemaphoreTake(g_state_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      if (g_state.environment_valid) {
        float cooling_demand = 0.0f;
        float humidity_demand = 0.0f;
        const bool cooling_ok = cooling.update(
            g_state.temperature_c - g_state.temperature_setpoint_c,
            g_state.temperature_c, 1.0f, cooling_demand);
        const bool humidity_ok = humidifying.update(
            g_state.humidity_setpoint_rh_pct - g_state.humidity_rh_pct,
            g_state.humidity_rh_pct, 1.0f, humidity_demand);
        g_state.cooling_demand_pct = cooling_ok ? cooling_demand : 0.0f;
        g_state.humidification_demand_pct = humidity_ok ? humidity_demand : 0.0f;
      } else {
        cooling.reset();
        humidifying.reset();
        g_state.cooling_demand_pct = 0.0f;
        g_state.humidification_demand_pct = 0.0f;
      }
      xSemaphoreGive(g_state_mutex);
    }
    vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(1000));
  }
}

}  // namespace

namespace polyhouse {

void publish_environment_readings(float temperature_c, float humidity_rh_pct,
                                  bool valid) {
  if (!g_state_mutex || xSemaphoreTake(g_state_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return;
  g_state.environment_valid = valid && std::isfinite(temperature_c) &&
                              std::isfinite(humidity_rh_pct) &&
                              temperature_c >= -40.0f && temperature_c <= 100.0f &&
                              humidity_rh_pct >= 0.0f && humidity_rh_pct <= 100.0f;
  if (g_state.environment_valid) {
    g_state.temperature_c = temperature_c;
    g_state.humidity_rh_pct = humidity_rh_pct;
  }
  xSemaphoreGive(g_state_mutex);
}

void publish_energy_readings(float voltage_v, float current_a, float power_w,
                             float energy_kwh, bool valid) {
  if (!g_state_mutex || xSemaphoreTake(g_state_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return;
  g_state.energy_valid = valid && std::isfinite(voltage_v) &&
                         std::isfinite(current_a) && std::isfinite(power_w) &&
                         std::isfinite(energy_kwh) && voltage_v >= 0.0f &&
                         energy_kwh >= 0.0f;
  if (g_state.energy_valid) {
    g_state.voltage_v = voltage_v;
    g_state.current_a = current_a;
    g_state.power_w = power_w;
    g_state.energy_kwh = energy_kwh;
  }
  xSemaphoreGive(g_state_mutex);
}

}  // namespace polyhouse

extern "C" void app_main() {
  esp_err_t nvs_result = nvs_flash_init();
  if (nvs_result == ESP_ERR_NVS_NO_FREE_PAGES ||
      nvs_result == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    nvs_result = nvs_flash_init();
  }
  ESP_ERROR_CHECK(nvs_result);

  g_state_mutex = xSemaphoreCreateMutex();
  ESP_ERROR_CHECK(g_state_mutex ? ESP_OK : ESP_ERR_NO_MEM);
  load_settings();
  ESP_LOGW(kTag, "Setpoint defaults are commissioning values; outputs are inhibited");

  start_local_access_point();
  start_http_server();
  ESP_ERROR_CHECK(xTaskCreate(control_task, "local_control", 4096, nullptr, 5, nullptr) == pdPASS
                      ? ESP_OK : ESP_ERR_NO_MEM);
}