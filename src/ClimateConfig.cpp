#include "ClimateConfig.h"

#include <cmath>

#include "LocalApp.h"
#include "esp_log.h"
#include "nvs.h"

namespace polyhouse {
namespace {

constexpr char kTag[] = "climate_config";
constexpr char kSettingsNamespace[] = "local_ctrl";
constexpr char kSettingsKey[] = "setpoints";
constexpr uint32_t kSettingsMagic = 0x50484F55;
constexpr uint16_t kSettingsVersion = 1;

struct PersistedSettings {
  uint32_t magic;
  uint16_t version;
  uint16_t reserved;
  float temperature_setpoint_c;
  float humidity_setpoint_rh_pct;
};
static_assert(sizeof(PersistedSettings) == 16,
              "Persisted climate settings layout changed");

esp_err_t write_settings(float temperature_c, float humidity_rh_pct) {
  const PersistedSettings settings{kSettingsMagic, kSettingsVersion, 0,
                                   temperature_c, humidity_rh_pct};
  nvs_handle_t handle;
  esp_err_t result =
      nvs_open(kSettingsNamespace, NVS_READWRITE, &handle);
  if (result != ESP_OK) return result;

  result = nvs_set_blob(handle, kSettingsKey, &settings, sizeof(settings));
  if (result == ESP_OK) result = nvs_commit(handle);
  nvs_close(handle);
  return result;
}

}  // namespace

bool valid_climate_setpoints(float temperature_c, float humidity_rh_pct) {
  return std::isfinite(temperature_c) && std::isfinite(humidity_rh_pct) &&
         temperature_c >= kMinimumTemperatureSetpointC &&
         temperature_c <= kMaximumTemperatureSetpointC &&
         humidity_rh_pct >= kMinimumHumiditySetpointPct &&
         humidity_rh_pct <= kMaximumHumiditySetpointPct;
}

esp_err_t initialize_climate_config() {
  float temperature_c = kDefaultTemperatureSetpointC;
  float humidity_rh_pct = kDefaultHumiditySetpointPct;
  nvs_handle_t handle;
  const esp_err_t open_result =
      nvs_open(kSettingsNamespace, NVS_READONLY, &handle);
  if (open_result == ESP_OK) {
    PersistedSettings settings{};
    size_t size = sizeof(settings);
    const esp_err_t read_result =
        nvs_get_blob(handle, kSettingsKey, &settings, &size);
    nvs_close(handle);

    if (read_result == ESP_OK) {
      if (size == sizeof(settings) && settings.magic == kSettingsMagic &&
          settings.version == kSettingsVersion &&
          valid_climate_setpoints(settings.temperature_setpoint_c,
                                  settings.humidity_setpoint_rh_pct)) {
        temperature_c = settings.temperature_setpoint_c;
        humidity_rh_pct = settings.humidity_setpoint_rh_pct;
      } else {
        ESP_LOGW(kTag, "Stored setpoints invalid; using commissioning defaults");
      }
    } else if (read_result != ESP_ERR_NVS_NOT_FOUND) {
      ESP_LOGE(kTag, "Could not read setpoints: %s",
               esp_err_to_name(read_result));
      return read_result;
    }
  } else if (open_result != ESP_ERR_NVS_NOT_FOUND) {
    ESP_LOGE(kTag, "Could not open NVS settings: %s",
             esp_err_to_name(open_result));
    return open_result;
  }

  if (!update_local_setpoints(temperature_c, humidity_rh_pct)) {
    ESP_LOGE(kTag, "Could not publish initial setpoints to local state");
    return ESP_ERR_TIMEOUT;
  }
  return ESP_OK;
}

esp_err_t save_climate_setpoints(float temperature_c, float humidity_rh_pct) {
  if (!valid_climate_setpoints(temperature_c, humidity_rh_pct)) {
    return ESP_ERR_INVALID_ARG;
  }

  const esp_err_t result = write_settings(temperature_c, humidity_rh_pct);
  if (result != ESP_OK) {
    ESP_LOGE(kTag, "Could not persist setpoints: %s", esp_err_to_name(result));
    return result;
  }

  if (!update_local_setpoints(temperature_c, humidity_rh_pct)) {
    ESP_LOGE(kTag, "Setpoints persisted but local state update timed out");
    return ESP_ERR_TIMEOUT;
  }
  return ESP_OK;
}

}  // namespace polyhouse
