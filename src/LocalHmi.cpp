#include "ClimateConfig.h"
#include "LocalHmi.h"
#include "LocalApp.h"
#include "WifiOtaService.h"

#include <cstdio>
#include <cstring>

#include "cJSON.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_timer.h"

namespace {

constexpr char kTag[] = "polyhouse";
constexpr int64_t kEnvironmentStaleAfterUs = 10000000;
using polyhouse::LocalState;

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
<div class="waiting" id="interlock">Relay outputs are intentionally inhibited. Verify relay polarity, plant safety interlocks, and commissioning tuning before enabling actuators.</div>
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
    <p class="detail">PID demand uses provisional commissioning tuning. Physical relay outputs remain disabled.</p>
  </section>
</div>
<section class="settings" style="margin-top:12px"><h2 class="section-title" style="margin-top:0">Router Wi-Fi / OTA</h2>
  <form id="wifi-form">
    <div class="field"><label for="wifi-ssid">Router SSID</label><input id="wifi-ssid" maxlength="32" required autocomplete="off"></div>
    <div class="field"><label for="wifi-password">Router password (blank for open network)</label><input id="wifi-password" type="password" maxlength="63" autocomplete="new-password"></div>
    <button id="wifi-save" type="submit">Save Wi-Fi and connect</button>
  </form><p class="notice" id="wifi-notice" role="status" aria-live="polite">Checking router connection…</p>
</section>
<p class="foot">This local page remains available without Firebase. Verify the provisional MD02 address/register profile against the exact sensor before relying on its readings.</p>
</main>
<script>
const byId=id=>document.getElementById(id);const fmt=(v,d=1)=>Number(v).toFixed(d);
async function refresh(){try{const r=await fetch('/api/state',{cache:'no-store'});if(!r.ok)throw Error('offline');const s=await r.json();byId('system-status').textContent=s.control_enabled?'AUTO READY':'LOCAL · OUTPUTS INHIBITED';byId('temperature').innerHTML=s.environment_valid?`${fmt(s.temperature_c)}<span class="unit"> °C</span>`:'--<span class="unit"> °C</span>';byId('humidity').innerHTML=s.environment_valid?`${fmt(s.humidity_rh_pct)}<span class="unit"> %RH</span>`:'--<span class="unit"> %RH</span>';const age=s.environment_age_ms===4294967295?'no valid sample':`${fmt(s.environment_age_ms/1000,1)} s since last sample`;const sensorDetail=s.environment_valid?`Fresh · ${age}`:`Invalid/stale · ${age} · ${s.sensor_error_count} failed polls`;byId('temperature-status').textContent=sensorDetail;byId('humidity-status').textContent=sensorDetail;byId('meter-status').textContent=s.energy_valid?'ONLINE':'OFFLINE';byId('voltage').innerHTML=s.energy_valid?`${fmt(s.voltage_v)}<span class="unit"> V</span>`:'--<span class="unit"> V</span>';byId('power').innerHTML=s.energy_valid?`${fmt(s.power_w,0)}<span class="unit"> W</span>`:'--<span class="unit"> W</span>';byId('current').textContent=s.energy_valid?`Current: ${fmt(s.current_a)} A`:'Current: -- A';byId('energy').innerHTML=s.energy_valid?`${fmt(s.energy_kwh,2)}<span class="unit"> kWh</span>`:'--<span class="unit"> kWh</span>';byId('interlock').hidden=s.control_enabled;byId('cooling-demand').textContent=`${fmt(s.cooling_demand_pct,0)}%`;byId('humidity-demand').textContent=`${fmt(s.humidification_demand_pct,0)}%`;byId('cooling-bar').style.width=`${s.cooling_demand_pct}%`;byId('humidity-bar').style.width=`${s.humidification_demand_pct}%`;byId('temperature-setpoint').value=fmt(s.temperature_setpoint_c);byId('humidity-setpoint').value=fmt(s.humidity_setpoint_rh_pct)}catch{byId('system-status').textContent='RECONNECTING'}}
byId('setpoints').addEventListener('submit',async e=>{e.preventDefault();const button=byId('save');button.disabled=true;byId('notice').textContent='Saving…';try{const r=await fetch('/api/setpoints',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({temperature_setpoint_c:Number(byId('temperature-setpoint').value),humidity_setpoint_rh_pct:Number(byId('humidity-setpoint').value)})});const result=await r.json();if(!r.ok)throw Error(result.error||'Could not save targets');byId('notice').textContent='Targets saved to local controller.';await refresh()}catch(err){byId('notice').textContent=err.message}finally{button.disabled=false}});refresh();setInterval(refresh,2000);
async function refreshNetwork(){try{const r=await fetch('/api/network',{cache:'no-store'});if(!r.ok)throw Error();const n=await r.json();byId('wifi-notice').textContent=n.connected?'Router connected; HTTPS OTA and boot ACK are enabled.':(n.credentials_configured?(n.disconnect_reason?`Router connection failed (Wi-Fi reason ${n.disconnect_reason}); verify credentials/network. Retrying.`:'Saved; connecting to router. Local AP stays available.'):'Enter router credentials to enable internet OTA and boot ACK.')}catch{byId('wifi-notice').textContent='Router status unavailable'}}
byId('wifi-form').addEventListener('submit',async e=>{e.preventDefault();const button=byId('wifi-save');button.disabled=true;byId('wifi-notice').textContent='Saving credentials and connecting…';try{const r=await fetch('/api/wifi',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({ssid:byId('wifi-ssid').value,password:byId('wifi-password').value})});const result=await r.json();if(!r.ok)throw Error(result.error||'Could not configure router Wi-Fi');byId('wifi-password').value='';byId('wifi-notice').textContent='Credentials saved. The local AP remains active while the router connection is attempted.'}catch(err){byId('wifi-notice').textContent=err.message}finally{button.disabled=false}});
refreshNetwork();setInterval(refreshNetwork,5000);
</script>
</body></html>
)html";

bool copy_state(LocalState& state) {
  return polyhouse::read_local_state(state);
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
  const int64_t now_us = esp_timer_get_time();
  const bool has_measurement_age =
      state.environment_received_at_us > 0 &&
      now_us >= static_cast<int64_t>(state.environment_received_at_us);
  const uint64_t age_us =
      has_measurement_age
          ? static_cast<uint64_t>(
                now_us -
                static_cast<int64_t>(state.environment_received_at_us))
          : 0;
  const bool environment_fresh =
      state.environment_valid && has_measurement_age &&
      age_us <= kEnvironmentStaleAfterUs;
  const uint64_t age_ms = age_us / 1000U;
  const uint32_t environment_age_ms =
      !has_measurement_age || age_ms > 0xFFFFFFFFULL
          ? 0xFFFFFFFFUL
          : static_cast<uint32_t>(age_ms);
  char body[640];
  const int length = std::snprintf(
      body, sizeof(body),
      "{\"temperature_setpoint_c\":%.2f,\"humidity_setpoint_rh_pct\":%.2f,"
      "\"environment_valid\":%s,\"environment_age_ms\":%lu,"
      "\"sensor_error_count\":%lu,\"temperature_c\":%.2f,\"humidity_rh_pct\":%.2f,"
      "\"energy_valid\":%s,\"voltage_v\":%.2f,\"current_a\":%.2f,"
      "\"power_w\":%.2f,\"energy_kwh\":%.3f,\"control_enabled\":%s,"
      "\"cooling_demand_pct\":%.1f,\"humidification_demand_pct\":%.1f}",
      state.temperature_setpoint_c, state.humidity_setpoint_rh_pct,
      environment_fresh ? "true" : "false",
      static_cast<unsigned long>(environment_age_ms),
      static_cast<unsigned long>(state.sensor_error_count),
      state.temperature_c, state.humidity_rh_pct,
      state.energy_valid ? "true" : "false",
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
  size_t total_received = 0;
  while (total_received < request->content_len) {
    const int received = httpd_req_recv(
        request, body + total_received, request->content_len - total_received);
    if (received <= 0) {
      return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                 "Incomplete request body");
    }
    total_received += static_cast<size_t>(received);
  }
  body[total_received] = '\0';

  cJSON* root = cJSON_Parse(body);
  cJSON* temperature = root ? cJSON_GetObjectItemCaseSensitive(
                                  root, "temperature_setpoint_c") : nullptr;
  cJSON* humidity = root ? cJSON_GetObjectItemCaseSensitive(
                               root, "humidity_setpoint_rh_pct") : nullptr;
  if (!cJSON_IsNumber(temperature) || !cJSON_IsNumber(humidity) ||
      !polyhouse::valid_climate_setpoints(
          static_cast<float>(temperature->valuedouble),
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

  const esp_err_t save_result =
      polyhouse::save_climate_setpoints(temperature_c, humidity_rh_pct);
  if (save_result != ESP_OK) {
    ESP_LOGE(kTag, "Could not apply local setpoints: %s",
             esp_err_to_name(save_result));
    if (save_result == ESP_ERR_INVALID_ARG) {
      return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                 "Invalid climate targets");
    }
    return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                               "Could not persist/apply targets");
  }

  httpd_resp_set_type(request, "application/json");
  return httpd_resp_send(request, "{\"saved\":true}", HTTPD_RESP_USE_STRLEN);
}

esp_err_t handle_network_status(httpd_req_t* request) {
  char body[96];
  const int length = std::snprintf(
      body, sizeof(body),
      "{\"connected\":%s,\"credentials_configured\":%s,"
      "\"disconnect_reason\":%u}",
      polyhouse::wifi_station_connected() ? "true" : "false",
      polyhouse::wifi_credentials_configured() ? "true" : "false",
      static_cast<unsigned>(polyhouse::wifi_station_disconnect_reason()));
  if (length < 0 || static_cast<std::size_t>(length) >= sizeof(body)) {
    return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                               "Network status serialization failed");
  }
  httpd_resp_set_type(request, "application/json");
  httpd_resp_set_hdr(request, "Cache-Control", "no-store");
  return httpd_resp_send(request, body, length);
}

esp_err_t handle_wifi_credentials(httpd_req_t* request) {
  constexpr std::size_t kMaxBodyLength = 192;
  if (request->content_len == 0 || request->content_len > kMaxBodyLength) {
    return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                               "Invalid request size");
  }

  char body[kMaxBodyLength + 1];
  std::size_t total_received = 0;
  while (total_received < request->content_len) {
    const int received = httpd_req_recv(
        request, body + total_received, request->content_len - total_received);
    if (received <= 0) {
      return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                 "Incomplete request body");
    }
    total_received += static_cast<std::size_t>(received);
  }
  body[total_received] = '\0';

  cJSON* root = cJSON_Parse(body);
  cJSON* ssid = root ? cJSON_GetObjectItemCaseSensitive(root, "ssid") : nullptr;
  cJSON* password =
      root ? cJSON_GetObjectItemCaseSensitive(root, "password") : nullptr;
  if (!cJSON_IsString(ssid) || !cJSON_IsString(password)) {
    if (root) cJSON_Delete(root);
    return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                               "SSID and password must be strings");
  }

  const esp_err_t result =
      polyhouse::save_wifi_credentials(ssid->valuestring, password->valuestring);
  cJSON_Delete(root);
  if (result != ESP_OK) {
    ESP_LOGW(kTag, "Wi-Fi credentials rejected: %s", esp_err_to_name(result));
    if (result == ESP_ERR_INVALID_ARG) {
      return httpd_resp_send_err(
          request, HTTPD_400_BAD_REQUEST,
          "SSID must be 1-32 bytes; password must be blank or 8-63 bytes");
    }
    return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                               "Could not save/apply Wi-Fi credentials");
  }

  httpd_resp_set_status(request, "202 Accepted");
  httpd_resp_set_type(request, "application/json");
  return httpd_resp_send(request,
                         "{\"saved\":true,\"status\":\"connecting\"}",
                         HTTPD_RESP_USE_STRLEN);
}

esp_err_t start_http_server() {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.max_uri_handlers = 6;
  httpd_handle_t server = nullptr;
  esp_err_t result = httpd_start(&server, &config);
  if (result != ESP_OK) {
    ESP_LOGE(kTag, "Could not start local HMI HTTP server: %s",
             esp_err_to_name(result));
    return result;
  }

  const httpd_uri_t dashboard_uri = {"/", HTTP_GET, handle_dashboard, nullptr};
  const httpd_uri_t state_uri = {"/api/state", HTTP_GET, handle_state, nullptr};
  const httpd_uri_t setpoints_uri = {"/api/setpoints", HTTP_POST, handle_setpoints, nullptr};
  const httpd_uri_t network_uri = {"/api/network", HTTP_GET, handle_network_status, nullptr};
  const httpd_uri_t wifi_uri = {"/api/wifi", HTTP_POST, handle_wifi_credentials, nullptr};
  result = httpd_register_uri_handler(server, &dashboard_uri);
  if (result == ESP_OK) result = httpd_register_uri_handler(server, &state_uri);
  if (result == ESP_OK) result = httpd_register_uri_handler(server, &setpoints_uri);
  if (result == ESP_OK) result = httpd_register_uri_handler(server, &network_uri);
  if (result == ESP_OK) result = httpd_register_uri_handler(server, &wifi_uri);
  if (result != ESP_OK) {
    ESP_LOGE(kTag, "Could not register local HMI route: %s",
             esp_err_to_name(result));
    const esp_err_t stop_result = httpd_stop(server);
    if (stop_result != ESP_OK) {
      ESP_LOGE(kTag, "Could not stop incomplete HMI server: %s",
               esp_err_to_name(stop_result));
    }
    return result;
  }
  ESP_LOGI(kTag, "Local HMI HTTP server ready at http://192.168.4.1/");
  return ESP_OK;
}

}  // namespace

namespace polyhouse {

esp_err_t start_local_hmi() {
  return start_http_server();
}

}  // namespace polyhouse

