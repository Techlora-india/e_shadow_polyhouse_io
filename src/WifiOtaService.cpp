#include "WifiOtaService.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_https_ota.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "nvs.h"

namespace polyhouse {
namespace {

constexpr char kTag[] = "wifi_ota";
constexpr char kNvsNamespace[] = "wifi";
constexpr char kSsidKey[] = "ssid";
constexpr char kPasswordKey[] = "pass";
constexpr char kVersionUrl[] =
    "https://raw.githubusercontent.com/Techlora-india/"
    "e_shadow_polyhouse_io/main/var.txt";
constexpr char kFirmwareUrl[] =
    "https://raw.githubusercontent.com/Techlora-india/"
    "e_shadow_polyhouse_io/main/releases/firmware.bin";
constexpr char kBootAckBaseUrl[] =
    "https://techlora-369-default-rtdb.asia-southeast1.firebasedatabase.app/"
    "boot_ack";
constexpr char kBootAckAuthToken[] = "";
constexpr char kExpectedProjectName[] = "polyhouse_firmware";
constexpr int kCurrentFirmwareVersion = 1;
constexpr uint32_t kReconnectPeriodMs = 10000;
constexpr uint32_t kOtaCheckPeriodMs = 60000;
constexpr uint32_t kAckRetryPeriodMs = 30000;
constexpr int kHttpTimeoutMs = 15000;
constexpr EventBits_t kStationConnectedBit = BIT0;
constexpr std::size_t kMaxVersionBody = 16;
constexpr std::size_t kOtaBufferSize = 1024;

EventGroupHandle_t g_network_events = nullptr;
esp_netif_t* g_ap_netif = nullptr;
esp_netif_t* g_sta_netif = nullptr;
bool g_wifi_started = false;
bool g_credentials_configured = false;
bool g_firmware_startup_complete = false;
bool g_boot_ack_pending = true;
bool g_boot_ack_sent = false;
bool g_wifi_initialized = false;
char g_ap_password[17]{};
char g_ap_ssid[24]{};
char g_device_id[24]{};
uint32_t g_sta_disconnect_count = 0;
uint16_t g_sta_disconnect_reason = 0;

esp_err_t load_wifi_credentials(char* ssid, std::size_t ssid_capacity,
                                char* password,
                                std::size_t password_capacity,
                                bool& credentials_found) {
  credentials_found = false;
  nvs_handle_t handle;
  esp_err_t result =
      nvs_open(kNvsNamespace, NVS_READONLY, &handle);
  if (result == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
  if (result != ESP_OK) return result;

  std::size_t ssid_size = ssid_capacity;
  result = nvs_get_str(handle, kSsidKey, ssid, &ssid_size);
  if (result == ESP_ERR_NVS_NOT_FOUND) {
    nvs_close(handle);
    return ESP_OK;
  }
  if (result != ESP_OK) {
    nvs_close(handle);
    return result;
  }

  std::size_t password_size = password_capacity;
  const esp_err_t password_result =
      nvs_get_str(handle, kPasswordKey, password, &password_size);
  nvs_close(handle);
  if (password_result != ESP_OK && password_result != ESP_ERR_NVS_NOT_FOUND) {
    return password_result;
  }
  if (password_result == ESP_ERR_NVS_NOT_FOUND) password[0] = '\0';
  credentials_found = ssid[0] != '\0';
  return ESP_OK;
}

esp_err_t configure_station(const char* ssid, const char* password) {
  wifi_config_t station_config{};
  const std::size_t ssid_length = std::strlen(ssid);
  const std::size_t password_length = std::strlen(password);
  if (ssid_length == 0 || ssid_length > sizeof(station_config.sta.ssid) ||
      password_length >= sizeof(station_config.sta.password)) {
    return ESP_ERR_INVALID_ARG;
  }
  std::memcpy(station_config.sta.ssid, ssid, ssid_length);
  std::memcpy(station_config.sta.password, password, password_length);
  station_config.sta.threshold.authmode =
      password_length == 0 ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;

  esp_err_t result =
      esp_wifi_set_mode(WIFI_MODE_APSTA);
  if (result != ESP_OK) return result;
  result = esp_wifi_set_config(WIFI_IF_STA, &station_config);
  if (result != ESP_OK) return result;
  g_credentials_configured = true;
  g_sta_disconnect_reason = 0;
  if (g_wifi_started) {
    result = esp_wifi_connect();
    if (result != ESP_OK && result != ESP_ERR_WIFI_CONN) return result;
  }
  ESP_LOGI(kTag, "Station credentials configured for SSID '%s'", ssid);
  return ESP_OK;
}

void wifi_event_handler(void*, esp_event_base_t event_base, int32_t event_id,
                        void* event_data) {
  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
    const auto* disconnect =
        static_cast<const wifi_event_sta_disconnected_t*>(event_data);
    ++g_sta_disconnect_count;
    g_sta_disconnect_reason = disconnect ? disconnect->reason : 0;
    xEventGroupClearBits(g_network_events, kStationConnectedBit);
    ESP_LOGW(kTag,
             "Station disconnected (reason=%u, count=%lu); reconnect will retry",
             static_cast<unsigned>(g_sta_disconnect_reason),
             static_cast<unsigned long>(g_sta_disconnect_count));
  } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
    g_sta_disconnect_reason = 0;
    xEventGroupSetBits(g_network_events, kStationConnectedBit);
    ESP_LOGI(kTag, "Station connected; internet OTA/boot ACK enabled");
  }
}

esp_err_t read_http_body(const char* url, char* body, std::size_t capacity,
                         std::size_t& body_length) {
  esp_http_client_config_t config{};
  config.url = url;
  config.timeout_ms = kHttpTimeoutMs;
  config.crt_bundle_attach = esp_crt_bundle_attach;
  config.max_redirection_count = 5;
  config.buffer_size = 512;
  esp_http_client_handle_t client = esp_http_client_init(&config);
  if (!client) return ESP_ERR_NO_MEM;

  esp_err_t result = esp_http_client_open(client, 0);
  if (result == ESP_OK) result = esp_http_client_fetch_headers(client) < 0
                                     ? ESP_FAIL
                                     : ESP_OK;
  const int status_code =
      result == ESP_OK ? esp_http_client_get_status_code(client) : 0;
  if (result == ESP_OK && (status_code < 200 || status_code >= 300)) {
    ESP_LOGW(kTag, "GET %s returned HTTP %d", url, status_code);
    result = ESP_FAIL;
  }

  body_length = 0;
  while (result == ESP_OK) {
    if (body_length + 1 >= capacity) {
      result = ESP_ERR_INVALID_SIZE;
      break;
    }
    const int received = esp_http_client_read(
        client, body + body_length,
        static_cast<int>(capacity - body_length - 1));
    if (received < 0) {
      result = ESP_FAIL;
      break;
    }
    if (received == 0) break;
    body_length += static_cast<std::size_t>(received);
  }
  body[body_length] = '\0';
  esp_http_client_close(client);
  esp_http_client_cleanup(client);
  return result;
}

bool parse_firmware_version(const char* text, int& version) {
  if (!text || !*text) return false;
  char* end = nullptr;
  errno = 0;
  const long parsed = std::strtol(text, &end, 10);
  while (end && (*end == '\r' || *end == '\n' || *end == ' ' || *end == '\t')) {
    ++end;
  }
  if (errno != 0 || end == text || (end && *end != '\0') || parsed < 0 ||
      parsed > 2147483647L) {
    return false;
  }
  version = static_cast<int>(parsed);
  return true;
}

esp_err_t check_for_ota() {
  char body[kMaxVersionBody]{};
  std::size_t body_length = 0;
  esp_err_t result =
      read_http_body(kVersionUrl, body, sizeof(body), body_length);
  if (result != ESP_OK) {
    ESP_LOGW(kTag, "Firmware version check failed: %s", esp_err_to_name(result));
    return result;
  }

  int latest_version = 0;
  if (!parse_firmware_version(body, latest_version)) {
    ESP_LOGE(kTag, "Firmware version response is invalid");
    return ESP_ERR_INVALID_RESPONSE;
  }
  if (latest_version <= kCurrentFirmwareVersion) {
    ESP_LOGI(kTag, "Firmware current: local=%d remote=%d",
             kCurrentFirmwareVersion, latest_version);
    return ESP_OK;
  }

  esp_http_client_config_t http_config{};
  http_config.url = kFirmwareUrl;
  http_config.timeout_ms = 60000;
  http_config.crt_bundle_attach = esp_crt_bundle_attach;
  http_config.max_redirection_count = 5;
  http_config.buffer_size = 4096;
  esp_https_ota_config_t ota_config{};
  ota_config.http_config = &http_config;
  ota_config.buffer_caps = MALLOC_CAP_DEFAULT;

  esp_https_ota_handle_t ota_handle = nullptr;
  result = esp_https_ota_begin(&ota_config, &ota_handle);
  if (result != ESP_OK) {
    ESP_LOGE(kTag, "OTA begin failed: %s", esp_err_to_name(result));
    return result;
  }

  esp_app_desc_t image_description{};
  result = esp_https_ota_get_img_desc(ota_handle, &image_description);
  if (result == ESP_OK &&
      std::strncmp(image_description.project_name, kExpectedProjectName,
                   sizeof(image_description.project_name)) != 0) {
    ESP_LOGE(kTag, "OTA image rejected: project '%s' is not '%s'",
             image_description.project_name, kExpectedProjectName);
    result = ESP_ERR_INVALID_VERSION;
  }
  int image_version = 0;
  if (result == ESP_OK &&
      (!parse_firmware_version(image_description.version, image_version) ||
       image_version != latest_version)) {
    ESP_LOGE(kTag, "OTA image version does not match manifest %d",
             latest_version);
    result = ESP_ERR_INVALID_VERSION;
  }

  while (result == ESP_OK) {
    result = esp_https_ota_perform(ota_handle);
    if (result == ESP_ERR_HTTPS_OTA_IN_PROGRESS) {
      result = ESP_OK;
      taskYIELD();
      continue;
    }
    break;
  }

  if (result != ESP_OK) {
    const esp_err_t abort_result = esp_https_ota_abort(ota_handle);
    if (abort_result != ESP_OK) {
      ESP_LOGE(kTag, "OTA abort failed: %s", esp_err_to_name(abort_result));
    }
    ESP_LOGE(kTag, "OTA download failed: %s", esp_err_to_name(result));
    return result;
  }

  if (!esp_https_ota_is_complete_data_received(ota_handle)) {
    const esp_err_t abort_result = esp_https_ota_abort(ota_handle);
    if (abort_result != ESP_OK) {
      ESP_LOGE(kTag, "OTA abort failed: %s", esp_err_to_name(abort_result));
    }
    ESP_LOGE(kTag, "OTA image incomplete");
    return ESP_ERR_INVALID_SIZE;
  }

  result = esp_https_ota_finish(ota_handle);
  if (result != ESP_OK) {
    ESP_LOGE(kTag, "OTA image validation/finish failed: %s",
             esp_err_to_name(result));
    return result;
  }
  ESP_LOGW(kTag, "Verified firmware v%d installed; restarting", latest_version);
  vTaskDelay(pdMS_TO_TICKS(1000));
  esp_restart();
  return ESP_OK;
}

esp_err_t send_boot_ack() {
  char url[320];
  const int url_length = std::snprintf(
      url, sizeof(url), "%s/%s.json%s%s", kBootAckBaseUrl, g_device_id,
      kBootAckAuthToken[0] == '\0' ? "" : "?auth=",
      kBootAckAuthToken);
  if (url_length < 0 || static_cast<std::size_t>(url_length) >= sizeof(url)) {
    return ESP_ERR_INVALID_SIZE;
  }

  char body[256];
  const int body_length = std::snprintf(
      body, sizeof(body),
      "{\"device_id\":\"%s\",\"version\":%d,\"boot_ts\":%llu}",
      g_device_id, kCurrentFirmwareVersion,
      static_cast<unsigned long long>(esp_timer_get_time() / 1000));
  if (body_length < 0 || static_cast<std::size_t>(body_length) >= sizeof(body)) {
    return ESP_ERR_INVALID_SIZE;
  }

  esp_http_client_config_t config{};
  config.url = url;
  config.method = HTTP_METHOD_PUT;
  config.timeout_ms = kHttpTimeoutMs;
  config.crt_bundle_attach = esp_crt_bundle_attach;
  config.max_redirection_count = 3;
  esp_http_client_handle_t client = esp_http_client_init(&config);
  if (!client) return ESP_ERR_NO_MEM;

  esp_http_client_set_header(client, "Content-Type", "application/json");
  esp_http_client_set_post_field(client, body, body_length);

  esp_err_t result = esp_http_client_perform(client);
  if (result == ESP_OK) {
    const int status = esp_http_client_get_status_code(client);
    if (status >= 200 && status < 300) {
      ESP_LOGI(kTag, "Boot ACK accepted by RTDB (HTTP %d)", status);
      g_boot_ack_pending = false;
      g_boot_ack_sent = true;
    } else {
      ESP_LOGW(kTag, "Boot ACK rejected by RTDB (HTTP %d); will retry", status);
      result = ESP_FAIL;
    }
  } else {
    ESP_LOGW(kTag, "Boot ACK request failed: %s; will retry",
             esp_err_to_name(result));
  }
  esp_http_client_cleanup(client);
  return result;
}

void network_task(void*) {
  TickType_t last_wake = xTaskGetTickCount();
  uint32_t last_reconnect_ms = 0;
  uint32_t last_ota_check_ms = 0;
  uint32_t last_ack_attempt_ms = 0;

  for (;;) {
    const uint32_t now_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;
    const bool connected = wifi_station_connected();
    if (g_credentials_configured && !connected &&
        (!last_reconnect_ms ||
         now_ms - last_reconnect_ms >= kReconnectPeriodMs)) {
      last_reconnect_ms = now_ms;
      const esp_err_t result = esp_wifi_connect();
      if (result != ESP_OK && result != ESP_ERR_WIFI_CONN) {
        ESP_LOGW(kTag, "Wi-Fi reconnect request failed: %s",
                 esp_err_to_name(result));
      }
    }

    if (connected && g_firmware_startup_complete) {
      if (g_boot_ack_pending &&
          (!last_ack_attempt_ms ||
           now_ms - last_ack_attempt_ms >= kAckRetryPeriodMs)) {
        last_ack_attempt_ms = now_ms;
        send_boot_ack();
      }
      if (!last_ota_check_ms ||
          now_ms - last_ota_check_ms >= kOtaCheckPeriodMs) {
        last_ota_check_ms = now_ms;
        check_for_ota();
      }
    }
    vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(1000));
  }
}

void build_ap_identity() {
  uint8_t mac[6]{};
  ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_STA));
  std::snprintf(g_device_id, sizeof(g_device_id),
                "EPH-%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2],
                mac[3], mac[4], mac[5]);
  std::snprintf(g_ap_ssid, sizeof(g_ap_ssid), "%s", g_device_id);
  uint8_t random_bytes[8]{};
  esp_fill_random(random_bytes, sizeof(random_bytes));
  std::snprintf(g_ap_password, sizeof(g_ap_password),
                "%02X%02X%02X%02X%02X%02X%02X%02X", random_bytes[0],
                random_bytes[1], random_bytes[2], random_bytes[3],
                random_bytes[4], random_bytes[5], random_bytes[6],
                random_bytes[7]);
}

esp_err_t initialize_wifi() {
  esp_err_t result = esp_netif_init();
  if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) return result;
  result = esp_event_loop_create_default();
  if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) return result;

  g_ap_netif = esp_netif_create_default_wifi_ap();
  if (!g_ap_netif) return ESP_FAIL;
  g_sta_netif = esp_netif_create_default_wifi_sta();
  if (!g_sta_netif) return ESP_FAIL;

  wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
  result = esp_wifi_init(&init_config);
  if (result != ESP_OK) return result;
  result = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                      wifi_event_handler, nullptr);
  if (result != ESP_OK) return result;
  result = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                      wifi_event_handler, nullptr);
  if (result != ESP_OK) return result;

  wifi_config_t ap_config{};
  const std::size_t ssid_length = std::strlen(g_ap_ssid);
  std::memcpy(ap_config.ap.ssid, g_ap_ssid, ssid_length);
  std::strncpy(reinterpret_cast<char*>(ap_config.ap.password), g_ap_password,
               sizeof(ap_config.ap.password) - 1);
  ap_config.ap.ssid_len = static_cast<uint8_t>(ssid_length);
  ap_config.ap.channel = 1;
  ap_config.ap.max_connection = 4;
  ap_config.ap.authmode = WIFI_AUTH_WPA2_PSK;
  ap_config.ap.pmf_cfg.capable = true;
  result = esp_wifi_set_mode(WIFI_MODE_AP);
  if (result != ESP_OK) return result;
  result = esp_wifi_set_config(WIFI_IF_AP, &ap_config);
  if (result != ESP_OK) return result;

  g_network_events = xEventGroupCreate();
  if (!g_network_events) return ESP_ERR_NO_MEM;

  char ssid[33]{};
  char password[65]{};
  bool credentials_found = false;
  result = load_wifi_credentials(ssid, sizeof(ssid), password,
                                 sizeof(password), credentials_found);
  if (result != ESP_OK) {
    ESP_LOGE(kTag, "Could not load station credentials: %s",
             esp_err_to_name(result));
    return result;
  }
  if (credentials_found) {
    result = configure_station(ssid, password);
    if (result != ESP_OK) return result;
  }

  result = esp_wifi_start();
  if (result != ESP_OK) return result;
  g_wifi_started = true;
  g_wifi_initialized = true;
  ESP_LOGI(kTag, "Provisioning AP SSID=%s password=%s; HMI at http://192.168.4.1/",
           g_ap_ssid, g_ap_password);
  if (!credentials_found) {
    ESP_LOGI(kTag, "No router credentials stored; configure Wi-Fi in the local HMI");
  } else {
    ESP_LOGI(kTag, "Loaded router credentials; connecting in AP+STA mode");
    result = esp_wifi_connect();
    if (result != ESP_OK && result != ESP_ERR_WIFI_CONN) return result;
  }
  return ESP_OK;
}

}  // namespace

esp_err_t start_wifi_ota_service() {
  if (g_wifi_initialized) return ESP_ERR_INVALID_STATE;
  build_ap_identity();
  const esp_err_t result = initialize_wifi();
  if (result != ESP_OK) return result;
  const BaseType_t task_result =
      xTaskCreate(network_task, "wifi_ota", 8192, nullptr, 2, nullptr);
  return task_result == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t save_wifi_credentials(const char* ssid, const char* password) {
  if (!ssid || !password) return ESP_ERR_INVALID_ARG;
  const std::size_t ssid_length = std::strlen(ssid);
  const std::size_t password_length = std::strlen(password);
  if (ssid_length == 0 || ssid_length > 32 ||
      (password_length != 0 &&
       (password_length < 8 || password_length > 63))) {
    return ESP_ERR_INVALID_ARG;
  }

  nvs_handle_t handle;
  esp_err_t result = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
  if (result != ESP_OK) return result;
  result = nvs_set_str(handle, kSsidKey, ssid);
  if (result == ESP_OK) result = nvs_set_str(handle, kPasswordKey, password);
  if (result == ESP_OK) result = nvs_commit(handle);
  nvs_close(handle);
  if (result != ESP_OK) {
    ESP_LOGE(kTag, "Could not persist router credentials: %s",
             esp_err_to_name(result));
    return result;
  }

  result = configure_station(ssid, password);
  if (result != ESP_OK) {
    ESP_LOGE(kTag, "Could not start station connection: %s",
             esp_err_to_name(result));
    return result;
  }
  ESP_LOGI(kTag, "Router credentials saved; AP remains active while STA connects");
  return ESP_OK;
}

bool wifi_station_connected() {
  return g_network_events &&
         (xEventGroupGetBits(g_network_events) & kStationConnectedBit) != 0;
}

bool wifi_credentials_configured() {
  return g_credentials_configured;
}

uint16_t wifi_station_disconnect_reason() {
  return g_sta_disconnect_reason;
}

esp_err_t complete_firmware_startup() {
  const esp_partition_t* running_partition = esp_ota_get_running_partition();
  if (running_partition) {
    esp_ota_img_states_t state;
    const esp_err_t state_result =
        esp_ota_get_state_partition(running_partition, &state);
    if (state_result == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY) {
      const esp_err_t validation_result =
          esp_ota_mark_app_valid_cancel_rollback();
      if (validation_result != ESP_OK) {
        ESP_LOGE(kTag, "Could not confirm OTA image: %s",
                 esp_err_to_name(validation_result));
        return validation_result;
      }
      ESP_LOGI(kTag, "OTA image passed startup checks and is confirmed");
    } else if (state_result != ESP_OK &&
               state_result != ESP_ERR_NOT_SUPPORTED) {
      ESP_LOGW(kTag, "Could not read OTA state: %s",
               esp_err_to_name(state_result));
    }
  }
  g_firmware_startup_complete = true;
  return ESP_OK;
}

}  // namespace polyhouse
