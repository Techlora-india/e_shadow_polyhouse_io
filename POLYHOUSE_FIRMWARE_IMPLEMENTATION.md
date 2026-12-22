# IoT Polyhouse Controller — Firmware Implementation Guide for Copilot

**Document type:** Firmware architecture, module contracts, implementation sequence and test requirements  
**Revision:** 1.0  
**Framework:** Native ESP-IDF with C++ and FreeRTOS  
**Target:** Waveshare ESP32-S3-Relay-6CH  
**Companion system specification:** `POLYHOUSE_SYSTEM_PLAN.md`

> **Primary instruction for Copilot:** Read this file and `POLYHOUSE_SYSTEM_PLAN.md` before changing code. The system plan defines required behavior; this file defines firmware structure. Implement one phase at a time, build and test it, and do not silently decide unresolved hardware details. Never generate a complete production firmware in one response.

---

## 1. Copilot operating contract

Copilot must follow these rules throughout development:

1. Use native ESP-IDF with C++ and FreeRTOS. Do not switch to Arduino framework or introduce an unrelated framework unless the project owner explicitly changes this requirement.
2. Follow `POLYHOUSE_SYSTEM_PLAN.md` as the system-level source of truth.
3. Implement only the current requested phase. Do not create later-phase modules as speculative placeholders unless the current phase explicitly asks for interfaces/stubs.
4. Never invent GPIO assignments, sensor registers, meter registers, communication parameters, relay polarity, contactor coil voltage, HMI packet format or safety input polarity.
5. Keep all hardware-specific pin definitions in one board configuration file. Do not scatter raw GPIO numbers through the application.
6. Only `RelayDriver` may write the six relay GPIOs. Other modules submit requests to `OutputManager`.
7. Temperature/humidity controllers must be hardware-independent. They calculate demand; they do not write GPIOs or communicate with Modbus/HMI/Firebase.
8. `SafetyManager` and `OutputManager` arbitrate all actuator requests. A user, HMI or cloud command must never bypass them.
9. Use monotonic time for intervals, compressor timers, timeout calculation and scheduling. Use UTC wall-clock time only for records and display.
10. No blocking network, filesystem, HMI or Modbus operation is allowed inside the control calculation path.
11. Use bounded queues, bounded buffers, explicit timeouts and error returns. Avoid unbounded dynamic allocation in long-running tasks.
12. Add unit tests for pure logic and hardware-independent state machines before connecting real loads.
13. Build after each implementation phase. Report build/test results and all hardware items still requiring verification.
14. Do not treat the system as production-ready until all Phase 0 decisions and commissioning acceptance tests are completed.

### 1.1 First response expected from Copilot

Before writing code, Copilot should:

- Summarize the current repository state.
- Identify ESP-IDF version/toolchain and target configuration.
- Identify whether any project already exists and preserve it where possible.
- List conflicts or missing hardware details that block the current phase.
- Propose the smallest implementation for the requested phase.

---

## 2. Technology and project conventions

### 2.1 Framework

- ESP-IDF native project.
- C++ application code with ESP-IDF C APIs where required.
- FreeRTOS tasks, queues, event groups and task notifications as appropriate.
- CMake-based build.
- ESP-IDF logging (`ESP_LOGE/W/I/D`) with consistent tags.
- ESP-IDF NVS for persistent configuration.
- Unit tests for controller/staging/state-machine logic.

Pin the actual ESP-IDF version in the development environment and record it in `README.md`. Do not claim compatibility with an untested version.

### 2.2 Coding conventions

- Use explicit units in field/member names: `_c`, `_rh_pct`, `_seconds`, `_ms`, `_percent`, `_w`, `_kwh`.
- Prefer strongly typed enums for mode, system state, device state and fault code.
- Represent validity and freshness explicitly; never use `0.0` as a sensor-failure sentinel.
- Avoid hidden global mutable state. Use owned objects and explicit interfaces.
- Keep driver APIs non-blocking where feasible; when a driver must block, it must have a bounded timeout and run outside the control task.
- All queues must have fixed capacities and documented full-queue behavior.
- All configuration values must have units, ranges, defaults marked as provisional, and validation.
- Never persist runtime output commands as a boot-restored ON state.
- No HMI/cloud module is allowed to call `gpio_set_level()` or `RelayDriver::set_channel()` directly.

---

## 3. Project directory structure

Use this structure as the target organization. It may be introduced incrementally, phase by phase.

```text
polyhouse-controller/
├── CMakeLists.txt
├── sdkconfig.defaults
├── partitions.csv                    # only if required by chosen storage/update plan
├── README.md
├── POLYHOUSE_SYSTEM_PLAN.md
├── POLYHOUSE_FIRMWARE_IMPLEMENTATION.md
├── hardware/
│   ├── board_profile.md
│   ├── relay_mapping.md
│   ├── rs485_bus.md
│   ├── wiring_and_terminal_schedule.md
│   └── manuals/                       # vendor manuals; do not fabricate
├── main/
│   ├── CMakeLists.txt
│   ├── main.cpp
│   ├── app/
│   │   ├── app_startup.cpp
│   │   ├── system_manager.cpp
│   │   ├── control_task.cpp
│   │   └── diagnostics.cpp
│   ├── board/
│   │   ├── board_config.h
│   │   └── board_config.cpp
│   ├── drivers/
│   │   ├── relay_driver.cpp
│   │   ├── rs485_port.cpp
│   │   ├── modbus_rtu.cpp
│   │   ├── md02_driver.cpp
│   │   ├── energy_meter_driver.cpp
│   │   ├── dwin_uart_driver.cpp
│   │   ├── sd_card_driver.cpp
│   │   └── rtc_driver.cpp
│   ├── sensors/
│   │   └── sensor_manager.cpp
│   ├── control/
│   │   ├── pid_controller.cpp
│   │   ├── pi_controller.cpp
│   │   ├── temperature_controller.cpp
│   │   ├── humidity_controller.cpp
│   │   ├── output_stager.cpp
│   │   └── compressor_manager.cpp
│   ├── safety/
│   │   ├── safety_manager.cpp
│   │   ├── fault_manager.cpp
│   │   └── permissive_manager.cpp
│   ├── outputs/
│   │   └── output_manager.cpp
│   ├── services/
│   │   ├── config_manager.cpp
│   │   ├── alarm_manager.cpp
│   │   ├── storage_manager.cpp
│   │   ├── wifi_manager.cpp
│   │   └── cloud_manager.cpp
│   ├── hmi/
│   │   ├── dwin_protocol.cpp
│   │   ├── hmi_manager.cpp
│   │   └── hmi_register_map.h
│   └── include/
│       └── polyhouse_types.h
├── test/
│   ├── test_pid_controller.cpp
│   ├── test_pi_controller.cpp
│   ├── test_output_stager.cpp
│   ├── test_compressor_manager.cpp
│   ├── test_safety_manager.cpp
│   └── test_config_validation.cpp
└── docs/
    ├── control_tuning_record.md
    ├── modbus_register_map.md
    ├── hmi_variable_map.md
    └── commissioning_test_record.md
```

Do not create fake source files for unknown hardware. For example, `energy_meter_driver.cpp` should not contain invented registers while the meter manual is unavailable.

---

## 4. Hardware configuration contract

### 4.1 Waveshare board pin map

Place the verified board mapping in `board/board_config.h` only:

```cpp
#pragma once

#include <stdint.h>

namespace board {

constexpr int RELAY_CH1_GPIO = 1;   // Fan 1
constexpr int RELAY_CH2_GPIO = 2;   // Fan 2
constexpr int RELAY_CH3_GPIO = 41;  // Fan 3
constexpr int RELAY_CH4_GPIO = 42;  // Compressor 1
constexpr int RELAY_CH5_GPIO = 45;  // Compressor 2
constexpr int RELAY_CH6_GPIO = 46;  // Humidifier

constexpr int RS485_TX_GPIO = 17;
constexpr int RS485_RX_GPIO = 18;

// Do not add SPI, I2C, HMI UART or digital-input pin assignments until
// checked against the selected board revision and all shared peripherals.

}  // namespace board
```

The channel-to-function mapping follows the current Waveshare board documentation. Before any physical output test, verify the actual module revision, relay contact state, GPIO active level, reset behavior and output polarity. Do not assume that a GPIO LOW means relay OFF without measurement.

### 4.2 Relay driver requirements

`RelayDriver` owns relay GPIO initialization and writes. Required behavior:

- Drive all relay outputs to the verified OFF level as early as safely possible.
- Configure outputs only after confirming GPIO behavior and board boot constraints.
- Provide `initialize()`, `set_channel(channel, state)`, `all_off()` and `get_commanded_state()`.
- Reject invalid channel IDs.
- Return/record GPIO errors.
- Never restore a prior ON state from NVS.
- Optionally provide a startup self-test only with disconnected/safe loads and explicit commissioning enable.

Use a strongly typed `RelayChannel` enum. Do not expose arbitrary GPIO write APIs to other modules.

### 4.3 Hardware pin freeze gate

Before wiring SD, RTC, HMI or discrete inputs, create and review a complete pin allocation table. Account for UART pins, RS485 pins GPIO17/18, relay outputs, GPIO38 RGB, GPIO21 buzzer, boot/strapping requirements, USB/JTAG and any reserved pins. No Copilot-generated pin assignment should be treated as correct without schematic verification.

---

## 5. Core application data types

Create common types in `include/polyhouse_types.h`. Use names and fields similar to these; refine them as the implementation grows.

```cpp
enum class OperatingMode : uint8_t {
    Off,
    Auto,
    Manual
};

enum class SystemState : uint8_t {
    BootSafe,
    Initializing,
    WaitForValidSensors,
    Auto,
    Manual,
    Degraded,
    Fault
};

enum class DeviceStatus : uint8_t {
    Unknown,
    Healthy,
    Stale,
    CommunicationFault,
    OutOfRange,
    Disagreement
};

enum class RelayChannel : uint8_t {
    Fan1 = 1,
    Fan2 = 2,
    Fan3 = 3,
    Compressor1 = 4,
    Compressor2 = 5,
    Humidifier = 6
};

struct Measurement {
    float value;
    bool valid;
    uint64_t received_at_us; // monotonic timestamp
    DeviceStatus status;
};

struct EnvironmentalSnapshot {
    Measurement temperature_c;
    Measurement humidity_rh_pct;
    uint64_t sequence;
};

struct Setpoints {
    float temperature_c;
    float humidity_rh_pct;
    uint32_t revision;
    bool configured;
};

struct ControllerDemand {
    float temperature_cooling_pct; // 0..100
    float humidity_addition_pct;   // 0..100
};

struct OutputCommand {
    bool fan1;
    bool fan2;
    bool fan3;
    bool compressor1;
    bool compressor2;
    bool humidifier;
};

struct OutputFeedback {
    bool valid;
    bool fan1_running;
    bool fan2_running;
    bool fan3_running;
    bool compressor1_contactor_on;
    bool compressor2_contactor_on;
    bool humidifier_running;
};
```

These are illustrative interface contracts, not permission to assume physical feedback exists. A field must be marked unavailable/invalid until the corresponding sensor/input is actually installed.

---

## 6. Software module responsibilities and API boundaries

### 6.1 `RelayDriver`

**Owns:** GPIO initialization and relay GPIO writes only.  
**Does not own:** PID, operating modes, safety decisions, compressor timers or HMI/cloud commands.

### 6.2 `ModbusRtu` and `Rs485Port`

**Owns:** RTU frame encoding/decoding, CRC-16 validation, serial TX/RX, direction control if required, bounded response timeout and exception handling.

Requirements:

- One transaction in flight on the RS485 bus.
- Validate slave ID, function, byte count, CRC and exception responses.
- Handle partial frames and inter-frame timing.
- Increment communication counters.
- Never publish a failed/old read as a new valid measurement.
- Do not block the environmental control calculation.

### 6.3 `MD02Driver`

Owns the exact sensor register map after the sensor variant is verified. Return engineering-unit values with validity/status and receive timestamp. Keep raw Modbus registers available in diagnostics during commissioning.

Provisional common XY-MD02 profile (must be confirmed on the actual unit):

- Address: configured per device, proposed sensor 1 address 2.
- 9600 baud, 8N1.
- Function `0x04`.
- Temperature register `0x0001`.
- RH register `0x0002`.
- Scale 0.1.

Do not hard-code the provisional profile as universal MD02 behavior. Put it in a sensor configuration/profile and document the verified manual revision.

### 6.4 `EnergyMeterDriver`

Do not implement actual register reads until the exact amiciSense model and Modbus manual are provided. Implement only a clean interface/stub returning `NotConfigured` until then. No guessed addresses or scaling.

### 6.5 `SensorManager`

- Schedules environmental sensor polls.
- Converts driver responses to validated measurements.
- Maintains last-good value and freshness age separately.
- Marks a reading stale after configured timeout.
- Checks configured engineering ranges and plausibility.
- Compares sensors when multiple sensors exist.
- Publishes an immutable/latest `EnvironmentalSnapshot` to the control task.
- Does not call the PID class while executing Modbus transactions.

### 6.6 `TemperatureController`

- Consumes temperature measurement and setpoint.
- Runs the temperature PID at a fixed interval.
- Returns cooling demand 0–100% and controller status.
- Has no GPIO, relay, Wi-Fi, SD or Modbus dependency.

### 6.7 `HumidityController`

- Consumes RH measurement and RH setpoint.
- Runs independent PI control.
- Returns humidity-addition demand 0–100%.
- Converts demand into a humidifier duty request using a separate time-window state machine, with min ON/OFF timers.
- Has no GPIO, relay, Wi-Fi, SD or Modbus dependency.

### 6.8 `OutputStager`

Converts cooling demand to desired logical fan/compressor stage requests using configurable thresholds and hysteresis. It does not write relay GPIOs and does not decide whether a compressor is safe to start.

### 6.9 `CompressorManager`

One instance per compressor (or a clearly defined two-compressor coordinator). Owns:

- Compressor state (`Disabled`, `OffLockout`, `Ready`, `Starting`, `Running`, `Stopping`, `Tripped`).
- Minimum OFF timer.
- Minimum normal ON timer.
- Start-count window and maximum starts/hour.
- Lead/lag and start-spacing logic.
- Fan/airflow permissives.
- Contactor feedback mismatch handling.
- Trip/latch/reset rules.

Use monotonic timestamps. A hardwired safety trip must be allowed to stop a compressor immediately; it overrides minimum normal ON time.

### 6.10 `SafetyManager`

Evaluates sensor validity, high/low limits, hardwired safety inputs, feedback discrepancies, configuration validity and system state. Produces explicit inhibits/faults and the approved fault-response policy. It must not silently make a plant-specific decision that is still unresolved in the system plan.

### 6.11 `OutputManager`

The only application module allowed to pass final actuator commands to `RelayDriver`.

Input sources:

- AUTO controller/stager requests.
- MANUAL operator requests.
- OFF mode request.
- Safety and compressor permission results.

Priority order:

1. Hardwired safety chain / emergency input.
2. Latched critical fault and device-specific trip.
3. Sensor/configuration permissives.
4. Operating mode (`OFF`, `AUTO`, `MANUAL`).
5. Normal staging/manual request.

For each output, define the fault-state action from a reviewed fault-response configuration. Do not assume all fan outputs should always be OFF or always ON during every fault. The production fault-response table must be approved before physical plant operation.

### 6.12 `ConfigManager`

Owns schema-versioned configuration in NVS:

- Setpoints.
- PID/PI coefficients.
- Controller sample times.
- Stage thresholds/hysteresis.
- Compressor timer/starts-per-hour settings.
- Humidifier time-proportioning parameters.
- Safety thresholds.
- Sensor profiles/addresses/timeouts.
- Manual timeout.
- Logging intervals.
- Local/cloud permissions.

Requirements:

- Range-validate all fields before commit.
- Commit new configuration atomically where possible.
- Preserve last known-good configuration.
- Include schema version and revision counter.
- Do not allow invalid/partial config to enter AUTO.
- Set an explicit `commissioned`/`auto_enable` gate; initial factory config must not silently activate a physical plant.

### 6.13 `HmiManager`

- Owns DWIN serial protocol parsing and transmission.
- Converts HMI actions to validated application requests.
- Sends acknowledgements/rejections and authoritative state back to DWIN.
- Does not write relay GPIOs or manipulate controller internals directly.
- HMI communication failures must not block or stop AUTO.

### 6.14 `StorageManager`

- Receives telemetry/events through bounded queues.
- Writes buffered, recoverable records to SD.
- Reports storage health and queue overflow/drop counters.
- Never blocks control task.

### 6.15 `WiFiManager` and `CloudManager`

- Handle network connection/reconnection and authenticated Firebase communication.
- Upload telemetry asynchronously.
- Consume remote commands into a command-validation layer.
- Permit only explicitly allowed remote settings changes.
- Never directly command outputs, bypass SafetyManager or enable MANUAL.
- On loss of internet/cloud, report offline state and continue local functions.

---

## 7. Control algorithm requirements

## 7.1 Temperature PID sign convention

This is a **cooling-only** loop. Use this convention consistently:

```text
temperature_error = measured_temperature_c - temperature_setpoint_c
```

- Positive error: too hot; cooling demand should increase.
- Zero/negative error: at/below target; cooling demand should reduce toward zero.

Use a discrete PID form with output 0–100%:

```text
P = Kp * error
I = integral_state
D = Kd * filtered_d(measured_temperature)/dt
output = clamp(P + I + D, 0, 100)
```

The exact scaling and coefficient units must be documented in the code and HMI. The derivative term should be based on the measured temperature (with the correct sign for cooling convention), not on the setpoint error, to avoid setpoint kick. Copilot must unit-test the sign of the derivative contribution and the complete response.

Required features:

- Fixed sample interval (initial software target: 2 seconds; adjust after sensor/control review).
- Kp/Ki/Kd configurable.
- Output clamp 0–100%.
- Integral anti-windup (conditional integration or back-calculation).
- Derivative low-pass filtering.
- Configurable temperature deadband.
- Controller output forced to 0 when temperature is at/below the cooling target/deadband, with documented integral handling.
- Bounded `dt`; skip/reinitialize derivative after missed/long interval.
- No blocking I/O.
- Unit tests for heating/cooling sign, saturation, anti-windup, deadband, setpoint change and sensor invalidity.

**Tuning rule:** Begin commissioning with fans only. Kd may be configured to zero initially while Kp/Ki are tuned. This does not change the PID-capable architecture; it avoids applying an unproven derivative term to a slow/noisy thermal process.

## 7.2 Cooling demand to discrete output stages

Initial commissioning-only thresholds:

| Output | ON at demand >= | OFF at demand <= |
|---|---:|---:|
| Fan 1 | 15% | 10% |
| Fan 2 | 35% | 30% |
| Fan 3 | 55% | 50% |
| Compressor 1 request | 70% | 65% |
| Compressor 2 request | 90% | 85% |

These values must be configuration values, not magic numbers. Add validation:

- Each ON threshold is greater than its OFF threshold.
- Stage thresholds are ordered if staged order is enabled.
- Thresholds lie in 0–100%.
- Compressor stage requests are passed through `CompressorManager`.
- Stage state does not chatter when demand oscillates around the switching point.

Plant-specific fan dependencies, run-on delays and compressor airflow proof must be configurable and commissioning-approved.

## 7.3 Compressor state machine

Implement a state machine, not scattered `if` statements. Each compressor must track:

- Last start time.
- Last stop time.
- Current run start time.
- Starts within rolling hour/window.
- Demand request.
- Safety/permissive state.
- Contactor command and feedback.
- Latched trip status.

Normal OFF request may wait for a configured minimum ON duration. A protective trip or emergency safety action must stop immediately. After a normal or protective stop, apply the correct restart lockout per manufacturer/plant rules. Record each start/stop/trip as an event.

Development placeholder values such as 180 seconds minimum ON/OFF are for simulation only. Production configuration must be based on the compressor manufacturer and refrigeration designer. Do not set a guessed maximum starts/hour.

## 7.4 Humidity PI and humidifier relay

Use:

```text
humidity_error = humidity_setpoint_rh_pct - measured_humidity_rh_pct
```

- Positive error: RH below setpoint; humidification demand increases.
- RH at/above target: output demand reduces toward zero.

PI output is 0–100%. Use anti-windup and a fixed control sample interval. Convert output to a slow time-proportioning window. Provisional simulation settings: 300-second window, 30-second minimum ON, 60-second minimum OFF. These must be checked against the humidifier manufacturer's requirements before connecting the device.

Humidifier OFF conditions:

- OFF operating mode.
- Humidity measurement invalid or stale.
- High-RH cutoff active.
- Critical fault requiring humidifier inhibit.
- No valid configuration/commissioning enable.
- Manual request OFF.

Normal time-proportioning may honor minimum ON/OFF. Safety shutdown overrides those normal timers.

---

## 8. FreeRTOS task model

Tasks are separated so that an I/O delay cannot block the control calculation. Initial scheduling values are targets for implementation and test; adjust after profiling.

| Task | Initial period/trigger | Priority intent | Responsibilities |
|---|---|---|---|
| Safety/task supervisor | 100 ms | Highest application priority | Sample cached safety inputs, watchdog health, critical interlocks; no slow I/O |
| Environmental control | 2 s fixed cadence | High | Read latest validated snapshot, run controllers, stage outputs, request OutputManager update |
| RS485 scheduler | Event/timed | High/medium | Poll MD02 and schedule lower-priority meter requests; one transaction at a time |
| HMI task | Event-driven; UI refresh 2–5 Hz | Medium | Parse actions, send display updates, acknowledgements |
| Storage task | Queue/event-driven | Low | SD writes and file management |
| Energy meter | 5–10 s initial target | Low | Meter polling through RS485 scheduler once configured |
| Network/cloud | Event-driven/periodic | Low | Wi-Fi, Firebase telemetry and command polling/listening |
| Diagnostics | 1–5 s | Low | Health counters, heap, task stack and uptime telemetry |

Rules:

- Do not perform Modbus transactions inside the environmental control task.
- Do not perform SD writes inside the environmental control task.
- Do not perform HTTPS/Firebase operations inside the environmental control task.
- Use immutable snapshots or message passing between tasks.
- Watch queue depth and define overflow behavior.
- Use task watchdog and/or interrupt watchdog as appropriate, but do not feed watchdog blindly from a central timer if critical tasks are stuck.
- A watchdog reset must result in safe boot initialization, not restoration of old output commands.

---

## 9. Startup and operating state machine

Recommended top-level states:

```text
POWER_ON
   |
   v
BOOT_SAFE  -- explicitly drive controlled relays OFF
   |
   v
INITIALIZING -- NVS, board, UART, RS485, timers, storage, HMI
   |
   v
VALIDATE_CONFIG -- schema/ranges/commissioning enable
   |
   v
WAIT_FOR_VALID_SENSORS -- fresh environment data and safety inputs
   |
   +------ valid config + required sensor + permissives ------+
   |                                                           |
   v                                                           v
AUTO <---------------- authorized mode request -------------- MANUAL
   |
   +---- fault/permissive loss ----> DEGRADED or FAULT

OFF mode may be selected from AUTO/MANUAL; safety supervision remains active.
```

Startup rules:

1. Set relay outputs to verified OFF as the first controlled hardware action.
2. Initialize watchdogs and diagnostic counters.
3. Load and validate NVS configuration.
4. Initialize field buses and peripheral drivers.
5. Obtain fresh sensor data and safety state.
6. Do not enable AUTO until the required commissioning/configuration flags, valid measurements and permissives are satisfied.
7. Start from OFF after every reboot; do not restore MANUAL or any individual ON request.
8. Publish boot reason, firmware version, config revision and startup faults.

`DEGRADED` must be explicitly defined per fault. It is not a generic permission to continue all previous outputs.

---

## 10. Modbus scheduler and sensor freshness

### 10.1 Single-bus scheduler

Implement a queue/scheduler that serializes requests to the RS485 trunk. Suggested priority:

1. Environmental sensor 1/2 requests.
2. Any safety-related Modbus input module (if used; hardwired safety is still preferred).
3. Energy meter requests.

Use finite transaction timeout and bounded retries. A failed request updates communication status and counters; it must not reuse an old measurement as a fresh one.

### 10.2 Measurement validity

Each measurement should include:

- Value in engineering units.
- Valid flag.
- Status enum.
- Last-success monotonic timestamp.
- Raw register value for diagnostics where appropriate.

A measurement is stale when `now_us - received_at_us` exceeds its configured timeout. The control task must explicitly check freshness every cycle.

### 10.3 Two-sensor policy

If two sensors are installed, do not average by default. Implement the policy selected during commissioning:

- designated primary with secondary plausibility monitor;
- fixed-zone controller with independent sensors per zone; or
- validated average/worst-case selection where the physical design justifies it.

Sensor disagreement threshold and fallback policy must be configuration items with documented engineering rationale.

---

## 11. HMI protocol and command validation

The DWIN implementation must be based on the exact HMI model, selected UART mode, configured baud rate and DGUS variable map. Do not invent packet headers, VP addresses, frame checksums or page IDs.

Recommended flow:

```text
HMI touch event
    -> DwinProtocol parser
    -> HmiManager request
    -> validate range / permissions / mode
    -> ConfigManager or SystemManager request
    -> accepted or rejected acknowledgement
    -> HMI redraws authoritative ESP32 value
```

Required messages/operations:

- Set temperature target.
- Set RH target.
- Set operating mode (`OFF`, `AUTO`, `MANUAL`) subject to access control.
- Edit allowed PID/PI and staging parameters (advanced-protected).
- Request manual output operation (maintenance-protected; safety rules still apply).
- Acknowledge eligible alarms.
- Read current values, output commands, physical feedback, status and alarms.

HMI communication timeout/disconnection must raise a diagnostic alarm but must not stop AUTO control if local configuration and sensors remain valid.

---

## 12. Configuration schema and validation

Persist a versioned configuration. Suggested logical groups:

```text
DeviceConfig
  schema_version
  device_id
  firmware_version
  config_revision
  commissioned

EnvironmentConfig
  temperature_setpoint_c
  humidity_setpoint_rh_pct
  temperature_deadband_c
  high_temperature_limit_c
  high_humidity_cutoff_rh_pct

TemperaturePidConfig
  kp
  ki
  kd
  sample_period_ms
  derivative_filter_tau_s

HumidityPiConfig
  kp
  ki
  sample_period_ms
  window_s
  minimum_on_s
  minimum_off_s

StagingConfig
  fan1_on_pct / fan1_off_pct
  fan2_on_pct / fan2_off_pct
  fan3_on_pct / fan3_off_pct
  compressor1_on_pct / compressor1_off_pct
  compressor2_on_pct / compressor2_off_pct
  fan_prerequisites
  fan_run_on_s

CompressorConfig[2]
  enabled
  minimum_on_s
  minimum_off_s
  maximum_starts_per_hour
  start_spacing_s
  lead_lag_role

SensorConfig[]
  slave_address
  baud_rate
  parity
  stop_bits
  timeout_ms
  stale_after_ms
  temperature_offset_c
  humidity_offset_rh_pct

SystemConfig
  manual_timeout_s
  telemetry_period_s
  sd_log_period_s
  remote_setpoint_enable
```

The schema is illustrative. Do not populate production values until approved. All values require min/max validation and cross-field validation. For example, humidifier minimum ON/OFF times must fit within the selected time window; stage thresholds must be ordered when sequential staging is enabled; compressor maximum starts/hour must be nonzero and within manufacturer's approved limit; setpoints must be within the crop/site-approved range.

If NVS data is missing/corrupt or fails validation, boot in OFF/FAULT and require a valid configuration. Never silently substitute aggressive operational defaults.

---

## 13. Logging, alarms and cloud command contracts

### 13.1 Log records

Create structured log/event records with:

- `timestamp_utc` (nullable/quality flag when RTC not synchronized).
- `uptime_ms` or monotonic timestamp.
- Firmware version and config revision.
- Temperature/RH, validity and age.
- Temperature/RH setpoints.
- Temperature PID / humidity PI demand.
- All six relay command states.
- Available physical feedback states.
- Energy meter data/status.
- Mode/system state.
- Alarm/fault code and state transition.

Use a bounded queue. If full, increment a dropped-record counter and prioritize alarm/fault/configuration/output-transition events over periodic samples.

### 13.2 Event codes

Use stable numeric/string fault identifiers, not only human-readable text. Suggested categories:

- `SENSOR_TEMP_INVALID`
- `SENSOR_RH_INVALID`
- `SENSOR_STALE`
- `SENSOR_DISAGREEMENT`
- `MODBUS_TIMEOUT`
- `MODBUS_CRC_ERROR`
- `COMPRESSOR1_OVERLOAD`
- `COMPRESSOR2_OVERLOAD`
- `COMPRESSOR_FEEDBACK_MISMATCH`
- `SAFETY_CHAIN_OPEN`
- `HIGH_TEMPERATURE_LIMIT`
- `HIGH_HUMIDITY_CUTOFF`
- `HMI_OFFLINE`
- `SD_CARD_ERROR`
- `ENERGY_METER_OFFLINE`
- `WIFI_OFFLINE`
- `FIREBASE_ERROR`
- `CONFIG_INVALID`
- `WATCHDOG_RESET`

The list must be updated as real hardware feedback and safety design are finalized.

### 13.3 Remote command envelope

Cloud command messages should include at minimum:

```json
{
  "command_id": "unique-id",
  "device_id": "polyhouse_001",
  "command_type": "set_temperature_setpoint",
  "value": 28.0,
  "issued_at_utc": "ISO-8601 timestamp",
  "expires_at_utc": "ISO-8601 timestamp",
  "config_revision": 12
}
```

This example illustrates the schema, not a production secret or finalized cloud API. Validate authentication, device ID, command type, value range, expiry, duplicate ID and configuration revision. Acknowledge accepted/rejected state and reason. No remote relay command is permitted.

---

## 14. Testing strategy

### 14.1 Hardware-independent unit tests

Write tests for:

- PID sign and response.
- PI sign and response.
- Output saturation and anti-windup.
- Derivative filtering and missed sample behavior.
- Temperature deadband.
- Fan staging hysteresis.
- Compressor min ON/OFF timers.
- Compressor start spacing and starts/hour accounting.
- Lead/lag selection.
- Humidifier time-proportioning and min ON/OFF behavior.
- Safety priority over AUTO/MANUAL requests.
- Config validation and cross-field validation.
- Sensor stale/invalid/disagreement handling.
- Remote command expiry/duplication/version checks.

### 14.2 Hardware integration tests

| Test | Expected result |
|---|---|
| Relay initialization | All controlled outputs verified OFF before normal operation |
| Repeated reset/power cycle | No unintended relay activation |
| Relay polarity | Actual ON/OFF physical contact behavior documented |
| MD02 normal read | Values/scaling agree with trusted reference |
| MD02 invalid CRC | Reject frame, retain old value only as stale, raise counter/alarm |
| MD02 unplugged | Timeout detected within configured bound |
| RS485 bus contention | Scheduler prevents overlapping transactions |
| HMI disconnected | AUTO remains active; HMI alarm raised |
| SD removed | Control remains active; storage fault raised |
| Energy meter disconnected | Control remains active; meter fault raised |
| Wi-Fi/Firebase disconnected | Local control remains active |
| Compressor overload/trip | Affected compressor command removed; trip reported |
| Contactor feedback mismatch | Alarm/inhibit according to approved policy |
| High-RH cutoff | Humidifier forced OFF immediately |
| Invalid temperature | Compressor auto control inhibited; approved fan fault policy applied |
| Reboot in MANUAL | Returns to OFF; previous ON request is not restored |

### 14.3 Long-duration and environmental tests

- 72-hour bench soak with telemetry and task/heap diagnostics.
- Monitored field trial in representative operating conditions.
- EMI/noise check during real contactor and motor switching.
- Verify no unexpected reboot, serial corruption, output glitch or SD corruption.
- Inspect relay/contactor temperatures and switching duty.
- Check recovery after router, cloud, sensor, HMI and SD outages.

---

## 15. Implementation roadmap and Copilot prompts

Implement in this exact order. Do not advance until the phase exit condition is met.

### Phase 0 — Repository and hardware freeze

**Tasks:** Inspect project, create documentation folder, record ESP-IDF version, verify board revision and create hardware interface register. Resolve critical assumptions in `POLYHOUSE_SYSTEM_PLAN.md`.

**Exit:** GPIO/relay map and output polarity verified; compressor and fan physical roles defined; essential protections and sensor choices documented.

### Phase 1 — Safe ESP-IDF base

**Copilot prompt:**

> Read `POLYHOUSE_SYSTEM_PLAN.md` and `POLYHOUSE_FIRMWARE_IMPLEMENTATION.md`. Implement Phase 1 only. Set up or inspect the native ESP-IDF C++ project. Create `board_config.h` with the verified Waveshare relay/RS485 pins, a `RelayDriver` that owns all six relay GPIOs, and an `OutputManager` interface that starts in OFF. Initialize all relay channels to the verified physical OFF level before starting other services. Do not add PID, Modbus sensor polling, HMI, SD, Wi-Fi or Firebase in this phase. Do not assume active-high/active-low polarity; make it a hardware-profile setting that must be verified. Add a safe bench test procedure and unit tests for channel validation. Build the project and report exact results.

**Exit:** Build passes; relay OFF behavior verified with a safe test setup; reset/power-cycle test does not energize loads unexpectedly.

### Phase 2 — Modbus RTU and MD02

**Copilot prompt:**

> Implement Phase 2 only. Add a bounded Modbus RTU master/scheduler for the Waveshare onboard RS485 port (TX GPIO17, RX GPIO18). Implement CRC-16, response timeout, exception handling, one-request-at-a-time scheduling and diagnostics. Add an MD02 sensor driver using a configurable profile. Treat address 2, 9600 8N1, function 0x04, registers 0x0001/0x0002 and scale 0.1 as provisional until verified against the exact sensor manual and physical unit. Publish validated measurements with monotonic timestamps and stale status. Do not implement the energy meter without its manual. Do not call Modbus from the control task. Add unit tests for RTU framing/CRC/timeout and build.

**Exit:** Sensor readings match a trusted reference; disconnect/CRC/timeout behavior is tested.

### Phase 3 — Hardware-independent control algorithms

**Copilot prompt:**

> Implement Phase 3 only. Create hardware-independent temperature PID, humidity PI, output staging and humidifier time-proportioning classes. Use the sign conventions and constraints in the implementation guide. Temperature demand must be 0–100% cooling demand; humidity demand must be 0–100% humidification demand. Add anti-windup, limits, hysteresis and deterministic time-based logic. Do not access GPIO, Modbus, HMI, SD or Wi-Fi from these classes. Add unit tests for sign, saturation, deadband, hysteresis, timing and invalid measurements. Use provisional staging values only as test configuration, not production defaults. Build and report all test results.

**Exit:** Pure logic tests pass across simulated temperature/RH ramps and edge cases.

### Phase 4 — Compressor and safety arbitration

**Copilot prompt:**

> Implement Phase 4 only. Add the compressor state machine, fault/permissive types, `SafetyManager` and `OutputManager` arbitration. Implement independent per-compressor monotonic timers, configurable min ON/OFF, starts/hour, start spacing, lead/lag and optional feedback requirements. Do not use guessed production protection limits; keep unapproved settings disabled or marked uncommissioned. Hardwired safety trips must override minimum runtime. Add a configurable fault-response table; do not assume every fan should be forced ON or OFF for every fault. Only OutputManager may call RelayDriver. Add exhaustive unit tests and build.

**Exit:** All defined state transitions, interlocks and fault priority tests pass.

### Phase 5 — DWIN HMI

**Copilot prompt:**

> Implement Phase 5 only. Add a dedicated DWIN UART protocol layer and HMI manager. Use the exact DMG80480T050_A5WTR UART mode and electrical interface confirmed by the datasheet/hardware. UART2 is RS232 by default, so do not connect it directly to ESP32 GPIO; use an appropriate RS232 transceiver. Do not invent DGUS VP addresses, page IDs or packet details. Create a clearly marked HMI mapping file that remains incomplete until the DWIN project is supplied. HMI writes must become validated application requests and receive an acknowledgement. HMI loss must not stop AUTO. Add parser tests with known captured frames only.

**Exit:** Setpoint/mode/action round-trips and disconnect behavior are validated with the actual HMI project.

### Phase 6 — RTC, SD and energy meter

**Copilot prompt:**

> Implement Phase 6 only. Add the selected RTC and SD drivers after the exact modules and pin map are confirmed. Use bounded queues and a separate storage task; do not write files in the control task. Implement recoverable CSV or structured log files with timestamps and event priority. Add energy meter support only after its full model number and Modbus register manual are present. Do not invent meter registers/scaling. Meter outage must not affect environmental control. Add tests for queue overflow and storage error handling.

**Exit:** Logs recover through interruption; meter data matches the meter display/reference; storage/meter faults do not block control.

### Phase 7 — Wi-Fi and Firebase

**Copilot prompt:**

> Implement Phase 7 only. Add Wi-Fi event handling and a separate cloud task/client for the approved Firebase design. Implement telemetry upload, authenticated device identity, offline behavior, command IDs, expiry, duplicate rejection, configuration revision checks and acknowledgements. Only allow approved setpoint/configuration commands. Never accept direct relay commands or remote MANUAL mode. Never put service-account/admin secrets in firmware. Cloud requests must be asynchronous/bounded and must never block the control task. Add disconnected/reconnect and invalid-command tests.

**Exit:** Router/Firebase outage and recovery do not change local AUTO behavior; invalid/expired/duplicate commands are rejected.

### Phase 8 — Commissioning and release

**Copilot prompt:**

> Implement only release/commissioning support. Review the whole codebase against both project documents. Produce a traceability matrix linking every requirement to source module and test. Find concurrency hazards, blocking operations, unbounded allocation, stale sensor use, state persistence mistakes, output bypasses and safety gaps. Add diagnostics for reset reason, heap, task stack high-water marks, queue overflow, Modbus counters, sensor age and output transitions. Do not tune production PID constants or compressor limits without measured plant data and manufacturer requirements. Generate a commissioning checklist and release notes.

**Exit:** Signed hardware/safety review, all tests passed, stable soak test and approved commissioning parameters.

---

## 16. Definition of done

Firmware is not complete merely because it compiles or shows sensor values. A release candidate is complete only when:

- Every requirement in the system plan has an implementation or an explicit not-in-scope/open status.
- The relay map and actual relay polarity have been verified on the real board.
- All actuators are controlled only through OutputManager and SafetyManager.
- The temperature PID and humidity PI pass hardware-independent tests.
- Compressor protection behavior is based on the exact compressor documentation and approved safety design.
- Sensor timeout, invalid reading and sensor disagreement behavior are tested.
- HMI, SD, energy meter, Wi-Fi and cloud outages do not block local control.
- No stale measurement is treated as fresh.
- Power-cycle recovery always returns to OFF before re-arming AUTO.
- Local logs and alarms accurately distinguish requested output from physical feedback.
- The commissioning record lists actual setpoints, PID gains, thresholds, protection times, sensor offsets and test results.
- The 72-hour bench soak and monitored field trial are completed and reviewed.

---

## 17. External technical references

- Waveshare ESP32-S3-Relay-6CH board documentation and GPIO map: <https://docs.waveshare.com/ESP32-S3-Relay-6CH>
- Waveshare ESP32-S3-Relay-6CH schematic: <https://files.waveshare.com/wiki/ESP32-S3-Relay-6CH/ESP32-S3-Relay-6CH-Sch.pdf>
- DWIN DMG80480T050_A5WTR datasheet: <https://dwin.shop/upload/iblock/cca/btyakngh7ndchhwnu4u63s5r68w1v6na/DMG80480T050_A5WTR.pdf>
- ESP-IDF watchdog documentation: <https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/system/wdts.html>
- Firebase Realtime Database REST API: <https://firebase.google.com/docs/database/rest/start>

> **Safety note for Copilot:** Do not output instructions that imply the ESP32 relay board alone is a certified motor controller or safety controller. Keep hardwired safety functions independent of firmware. Do not generate mains wiring instructions based on incomplete load data.
