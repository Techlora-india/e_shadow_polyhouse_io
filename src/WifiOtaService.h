#pragma once

#include <cstdint>

#include "esp_err.h"

namespace polyhouse {

esp_err_t start_wifi_ota_service();
esp_err_t save_wifi_credentials(const char* ssid, const char* password);
bool wifi_station_connected();
bool wifi_credentials_configured();
uint16_t wifi_station_disconnect_reason();
esp_err_t complete_firmware_startup();

}  // namespace polyhouse
