#include "ControlService.h"

#include "ClimateControl.h"
#include "LocalApp.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace polyhouse {
namespace {

constexpr char kTag[] = "control";
constexpr uint32_t kControlPeriodMs = 2000;

void control_task(void*) {
  ClimateControl controller;
  TickType_t last_wake = xTaskGetTickCount();

  for (;;) {
    LocalState state;
    if (read_local_state(state)) {
      float cooling_pct = 0.0f;
      float humidification_pct = 0.0f;
      controller.update(state, esp_timer_get_time(), cooling_pct,
                        humidification_pct);
      if (!update_local_control_demand(cooling_pct, humidification_pct,
                                       state.setpoint_revision)) {
        ESP_LOGW(kTag, "Demand not applied: state busy or setpoints changed");
      }
    } else {
      controller.reset();
      ESP_LOGW(kTag, "Control iteration skipped: local state unavailable");
    }
    vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(kControlPeriodMs));
  }
}

}  // namespace

esp_err_t start_control_service() {
  const BaseType_t result =
      xTaskCreate(control_task, "local_control", 4096, nullptr, 5, nullptr);
  return result == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

}  // namespace polyhouse
