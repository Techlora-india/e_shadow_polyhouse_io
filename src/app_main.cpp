#include "ClimateConfig.h"
#include "ControlService.h"
#include "LocalApp.h"
#include "LocalHmi.h"
#include "Md02Sensor.h"
#include "SdCardService.h"
#include "SerialDebug.h"
#include "WifiOtaService.h"

#include "esp_err.h"
#include "esp_log.h"
#include "nvs_flash.h"

namespace {

constexpr char kTag[] = "polyhouse";

void initialize_nvs() {
  esp_err_t result = nvs_flash_init();
  if (result == ESP_ERR_NVS_NO_FREE_PAGES ||
      result == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_LOGW(kTag, "NVS requires format/recovery; existing NVS data will be erased");
    ESP_ERROR_CHECK(nvs_flash_erase());
    result = nvs_flash_init();
  }
  ESP_ERROR_CHECK(result);
}

}  // namespace

extern "C" void app_main() {
  initialize_nvs();
  ESP_ERROR_CHECK(polyhouse::initialize_local_state() ? ESP_OK : ESP_ERR_NO_MEM);
  ESP_ERROR_CHECK(polyhouse::initialize_climate_config());
  ESP_ERROR_CHECK(polyhouse::start_md02_sensor_service());
  ESP_ERROR_CHECK(polyhouse::start_control_service());
  ESP_ERROR_CHECK(polyhouse::start_sd_card_service());
  ESP_ERROR_CHECK(polyhouse::start_serial_debug_service());

  const esp_err_t wifi_result = polyhouse::start_wifi_ota_service();
  if (wifi_result != ESP_OK) {
    ESP_LOGE(kTag, "Wi-Fi/OTA service unavailable; local control continues: %s",
             esp_err_to_name(wifi_result));
  }
  const esp_err_t hmi_result = polyhouse::start_local_hmi();
  if (hmi_result != ESP_OK) {
    ESP_LOGE(kTag, "Local HMI unavailable; local control continues: %s",
             esp_err_to_name(hmi_result));
  }
  ESP_ERROR_CHECK(polyhouse::complete_firmware_startup());
  ESP_LOGW(kTag,
           "Local control active; physical outputs and unverified DWIN UART "
           "remain disabled");
}
