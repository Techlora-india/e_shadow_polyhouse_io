#pragma once

#include <cstdint>

#include "esp_err.h"

namespace polyhouse {

struct SdCardStatus {
  bool mounted = false;
  uint64_t total_bytes = 0;
  uint64_t free_bytes = 0;
  uint32_t write_error_count = 0;
  int32_t last_error = ESP_OK;
  int64_t last_write_at_us = 0;
};

bool read_sd_card_status(SdCardStatus& status);
esp_err_t start_sd_card_service();

}  // namespace polyhouse
