#include "SdCardService.h"

#include <cstdio>

#include "BoardConfig.h"
#include "LocalApp.h"
#include "driver/sdspi_host.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"

namespace polyhouse {
namespace {

constexpr char kTag[] = "sd_card";
constexpr char kMountPath[] = "/sdcard";
constexpr char kLogPath[] = "/sdcard/polyhouse.csv";
constexpr uint32_t kLogPeriodMs = 10000;
constexpr std::size_t kMaxTransferSize = 4096;

SemaphoreHandle_t g_status_mutex = nullptr;
SdCardStatus g_status;
sdmmc_card_t* g_card = nullptr;
bool g_spi_bus_initialized = false;

void update_status(const SdCardStatus& status) {
  if (xSemaphoreTake(g_status_mutex, pdMS_TO_TICKS(25)) != pdTRUE) {
    ESP_LOGW(kTag, "Could not update SD status snapshot");
    return;
  }
  g_status = status;
  xSemaphoreGive(g_status_mutex);
}

esp_err_t mount_card() {
  spi_bus_config_t bus_config{};
  bus_config.mosi_io_num = board::kSdMosiGpio;
  bus_config.miso_io_num = board::kSdMisoGpio;
  bus_config.sclk_io_num = board::kSdClockGpio;
  bus_config.quadwp_io_num = GPIO_NUM_NC;
  bus_config.quadhd_io_num = GPIO_NUM_NC;
  bus_config.max_transfer_sz = kMaxTransferSize;

  esp_err_t result = ESP_OK;
  if (!g_spi_bus_initialized) {
    result =
        spi_bus_initialize(board::kSdSpiHost, &bus_config, SPI_DMA_CH_AUTO);
    if (result != ESP_OK) return result;
    g_spi_bus_initialized = true;
  }

  sdmmc_host_t host_config = SDSPI_HOST_DEFAULT();
  host_config.max_freq_khz = 10000;
  sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
  slot_config.host_id = board::kSdSpiHost;
  slot_config.gpio_cs = board::kSdChipSelectGpio;

  esp_vfs_fat_mount_config_t mount_config{};
  mount_config.format_if_mount_failed = false;
  mount_config.max_files = 4;
  mount_config.allocation_unit_size = 16 * 1024;
  result = esp_vfs_fat_sdspi_mount(kMountPath, &host_config, &slot_config,
                                   &mount_config, &g_card);
  if (result != ESP_OK) {
    const esp_err_t free_result = spi_bus_free(board::kSdSpiHost);
    if (free_result != ESP_OK) {
      ESP_LOGE(kTag, "SPI bus cleanup failed: %s",
               esp_err_to_name(free_result));
    } else {
      g_spi_bus_initialized = false;
    }
    return result;
  }

  SdCardStatus status;
  read_sd_card_status(status);
  status.mounted = true;
  status.last_error = ESP_OK;
  result = esp_vfs_fat_info(kMountPath, &status.total_bytes,
                            &status.free_bytes);
  if (result != ESP_OK) {
    status.last_error = result;
    ESP_LOGW(kTag, "Could not query card capacity: %s",
             esp_err_to_name(result));
  }
  update_status(status);
  ESP_LOGI(kTag, "Mounted SPI SD card on SPI2 CS=%d MOSI=%d MISO=%d SCK=%d",
           board::kSdChipSelectGpio, board::kSdMosiGpio,
           board::kSdMisoGpio, board::kSdClockGpio);
  sdmmc_card_print_info(stdout, g_card);
  return ESP_OK;
}

void unmount_card() {
  if (!g_card) return;
  const esp_err_t result = esp_vfs_fat_sdcard_unmount(kMountPath, g_card);
  if (result != ESP_OK) {
    ESP_LOGE(kTag, "Unmount failed: %s", esp_err_to_name(result));
    return;
  }
  g_card = nullptr;

  if (g_spi_bus_initialized) {
    const esp_err_t free_result = spi_bus_free(board::kSdSpiHost);
    if (free_result == ESP_OK) {
      g_spi_bus_initialized = false;
    } else {
      ESP_LOGE(kTag, "SPI bus release failed: %s",
               esp_err_to_name(free_result));
    }
  }
}

esp_err_t append_snapshot() {
  LocalState state;
  if (!read_local_state(state)) return ESP_ERR_TIMEOUT;

  FILE* file = std::fopen(kLogPath, "a");
  if (!file) return ESP_FAIL;

  bool success = true;
  if (std::ftell(file) == 0) {
    success = std::fprintf(
                  file,
                  "uptime_ms,environment_valid,temperature_c,humidity_rh_pct,"
                  "temperature_setpoint_c,humidity_setpoint_rh_pct,"
                  "cooling_demand_pct,humidification_demand_pct,energy_valid,"
                  "voltage_v,current_a,power_w,energy_kwh,sensor_error_count\n") >
              0;
  }

  if (success) {
    const long long uptime_ms =
        static_cast<long long>(esp_timer_get_time() / 1000);
    success = std::fprintf(
                  file,
                  "%lld,%u,%.2f,%.2f,%.2f,%.2f,%.1f,%.1f,%u,%.2f,%.3f,"
                  "%.2f,%.3f,%lu\n",
                  uptime_ms, state.environment_valid ? 1U : 0U,
                  state.temperature_c, state.humidity_rh_pct,
                  state.temperature_setpoint_c,
                  state.humidity_setpoint_rh_pct, state.cooling_demand_pct,
                  state.humidification_demand_pct, state.energy_valid ? 1U : 0U,
                  state.voltage_v, state.current_a, state.power_w,
                  state.energy_kwh,
                  static_cast<unsigned long>(state.sensor_error_count)) > 0;
  }

  if (success) success = std::fflush(file) == 0;
  if (std::fclose(file) != 0) success = false;
  return success ? ESP_OK : ESP_FAIL;
}

void sd_card_task(void*) {
  TickType_t last_wake = xTaskGetTickCount();
  for (;;) {
    esp_err_t result = ESP_OK;
    if (!g_card) {
      result = mount_card();
      if (result != ESP_OK) {
        SdCardStatus status;
        if (read_sd_card_status(status)) {
          status.mounted = false;
          status.last_error = result;
          update_status(status);
        }
        ESP_LOGW(kTag, "Card mount failed; retrying: %s",
                 esp_err_to_name(result));
      }
    }

    if (g_card) {
      result = append_snapshot();
      if (result == ESP_OK) {
        SdCardStatus status;
        if (read_sd_card_status(status)) {
          status.mounted = true;
          status.last_write_at_us = esp_timer_get_time();
          const esp_err_t info_result =
              esp_vfs_fat_info(kMountPath, &status.total_bytes,
                               &status.free_bytes);
          status.last_error = info_result;
          if (info_result != ESP_OK) {
            ESP_LOGW(kTag, "Could not refresh card capacity: %s",
                     esp_err_to_name(info_result));
          }
          update_status(status);
        }
      } else {
        if (result == ESP_ERR_TIMEOUT) {
          ESP_LOGW(kTag, "Skipped CSV sample: state snapshot unavailable");
        } else {
          SdCardStatus status;
          if (read_sd_card_status(status)) {
            ++status.write_error_count;
            status.last_error = result;
            status.mounted = false;
            update_status(status);
          }
          ESP_LOGE(kTag, "CSV append failed: %s", esp_err_to_name(result));
          unmount_card();
        }
      }
    }
    vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(kLogPeriodMs));
  }
}

}  // namespace

bool read_sd_card_status(SdCardStatus& status) {
  if (!g_status_mutex ||
      xSemaphoreTake(g_status_mutex, pdMS_TO_TICKS(25)) != pdTRUE) {
    return false;
  }
  status = g_status;
  xSemaphoreGive(g_status_mutex);
  return true;
}

esp_err_t start_sd_card_service() {
  if (!g_status_mutex) g_status_mutex = xSemaphoreCreateMutex();
  if (!g_status_mutex) return ESP_ERR_NO_MEM;

  const BaseType_t result =
      xTaskCreate(sd_card_task, "sd_card_log", 4096, nullptr, 2, nullptr);
  return result == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

}  // namespace polyhouse
