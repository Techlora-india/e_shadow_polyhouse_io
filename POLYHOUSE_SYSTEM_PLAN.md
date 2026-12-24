# IoT Polyhouse Environmental Controller — System Plan

**Document type:** System requirements, architecture and commissioning baseline  
**Revision:** 1.0  
**Status:** Design baseline — hardware freeze and commissioning decisions remain open  
**Primary controller:** Waveshare ESP32-S3-Relay-6CH  
**Primary local interface:** DWIN DMG80480T050_A5WTR 5-inch HMI  
**Initial cloud proposal:** Firebase Realtime Database

> **Purpose of this file:** This is the system-level source of truth. It defines what the polyhouse controller must do, which hardware is expected, how the devices interact, and what must be verified before production operation. The companion file `POLYHOUSE_FIRMWARE_IMPLEMENTATION.md` defines how to implement this system in firmware.

---

## 1. Project objective

Design and implement an industrial-style, IoT-connected polyhouse environmental controller that:

1. Measures air temperature and relative humidity inside the polyhouse.
2. Maintains operator-configured temperature and humidity setpoints using local closed-loop control.
3. Controls three fan outputs, two compressor outputs and one humidifier output.
4. Uses a temperature PID controller to calculate cooling demand and a separate humidity PI controller to calculate humidification demand.
5. Converts controller demand into discrete relay commands through a dedicated actuator-management layer.
6. Protects compressors against short cycling, excessive starts, invalid operating conditions and conflicting commands.
7. Provides local monitoring, configuration, alarm acknowledgement and maintenance operation through a DWIN HMI.
8. Records environmental values, setpoints, controller demand, output states, energy data and events locally on an SD card.
9. Synchronizes telemetry and approved configuration commands with Firebase when Wi-Fi/internet is available.
10. Continues local control during internet, Wi-Fi, Firebase, dashboard, HMI, SD-card or energy-meter outages, subject to the fault-specific policy defined in this document.

### 1.1 Non-negotiable system rule

**Real-time environmental control must execute entirely on the ESP32-S3.** Wi-Fi, Firebase, web dashboard, SD-card operations and HMI communication must not be required for a control-loop iteration and must never block it.

### 1.2 Meaning of “PID control” in this system

The relays are ON/OFF devices. They cannot provide continuously variable power. The temperature PID therefore produces a normalized cooling demand from 0–100%; a separate output-staging manager translates that demand into discrete fan and compressor states. The humidity controller produces 0–100% humidification demand; the humidifier relay is operated using slow time-proportioning with minimum ON/OFF limits.

The PID does **not** directly toggle relay GPIOs. Only the central `OutputManager` may request physical relay-state changes.

---

## 2. Scope and capability boundary

### 2.1 Included in the present scope

- Temperature measurement.
- Relative-humidity measurement.
- Three independent fan relay outputs.
- Two independently managed compressor relay outputs, **provided they are two separate compressor units**.
- One humidifier relay output.
- Temperature PID cooling-demand calculation.
- Humidity PI humidification-demand calculation.
- Fan staging, compressor staging and anti-short-cycle protection.
- Local HMI operation.
- Local SD-card logging and RTC-backed timestamps.
- Three-phase energy-meter integration, after its exact model/register map is confirmed.
- Wi-Fi and Firebase telemetry/approved remote setpoint updates.
- Alarm/event history and fault handling.

### 2.2 Not provided by the present actuator list

| Environmental condition | Present capability |
|---|---|
| Temperature above setpoint | Cooling through fans/compressors, subject to plant layout and capacity |
| Temperature below setpoint | No active heating output |
| Humidity below setpoint | Humidification |
| Humidity above setpoint | Humidifier OFF and alarm; no dedicated dehumidifier |

This system must not be described as capable of full bidirectional temperature or humidity regulation unless heating/dehumidification equipment and its control/safety interfaces are added.

Fan operation does not guarantee that humidity will decrease. The result depends on outside-air temperature and moisture content, greenhouse ventilation design and crop conditions. If controlled humidity reduction is a requirement, add outside-air temperature/RH measurement and a verified dehumidification or ventilation strategy.

---

## 3. Hardware baseline

The user's two-page architecture sketch identifies the following equipment.

| Subsystem | Selected equipment / baseline | Status |
|---|---|---|
| Main controller | Waveshare Industrial ESP32-S3 6-Channel Relay Module | Selected |
| Environmental sensor | MD02 / XY-MD02 SHT20 temperature/RH Modbus transmitter | Selected; exact variant to verify |
| Local HMI | DWIN DMG80480T050_A5WTR, 5-inch, 800×480 | Selected |
| Energy meter | amiciSense three-phase RS485 energy meter | Selected by concept; full model and register map unknown |
| Local storage | External SD-card module | Shown in sketch; exact module/interface to verify |
| Timekeeping | Battery-backed external RTC | Recommended; not shown in original sketch |
| Connectivity | 2.4 GHz Wi-Fi router | Selected concept |
| Cloud | Firebase | Proposed; database type/auth design to be frozen |
| Remote interface | Web dashboard | Required; implementation stack not yet specified |
| Safety feedback | Isolated digital-input module / hardwired safety chain | Required for production design; not in sketch |
| Power interface | Industrial DC power supply and protected field power | To be engineered from load/device data |

### 3.1 Main controller verified interface facts

For the Waveshare ESP32-S3-Relay-6CH documentation currently referenced:

| Board interface | Assignment |
|---|---|
| CH1 relay control | GPIO1 |
| CH2 relay control | GPIO2 |
| CH3 relay control | GPIO41 |
| CH4 relay control | GPIO42 |
| CH5 relay control | GPIO45 |
| CH6 relay control | GPIO46 |
| Onboard RS485 TX | GPIO17 |
| Onboard RS485 RX | GPIO18 |
| RGB LED | GPIO38 |
| Buzzer | GPIO21 |
| Main DC input | 7–36 VDC (USB-C 5 V input is also documented) |

The manufacturer describes relay contacts as up to 10 A at 250 VAC or 10 A at 30 VDC. This is a contact rating, **not a blanket motor/compressor rating**. Motor inrush, inductive switching, contactor duty, short-circuit protection and installation conditions must be separately engineered.

Official hardware references:
- Waveshare board documentation: <https://docs.waveshare.com/ESP32-S3-Relay-6CH>
- Waveshare schematic: <https://files.waveshare.com/wiki/ESP32-S3-Relay-6CH/ESP32-S3-Relay-6CH-Sch.pdf>

### 3.2 Board installation environment

The Waveshare documentation warns against using the relay module in humid, overheated, flammable, explosive or dusty environments. Do not mount the controller board exposed inside the crop/wet zone of the polyhouse. Put it inside a suitable electrical control cabinet, with enclosure/IP rating, ventilation/thermal design, cable glands, condensation management and separation of mains/low-voltage wiring selected for the actual site conditions.

The enclosure and installation must be designed by a competent electrical professional. Do not treat the module's “industrial-grade” product description as an environmental or functional-safety certification.

### 3.3 DWIN interface baseline

The selected DWIN model's datasheet identifies UART2 as RS232 by default. UART4 and UART5 require the relevant DWIN OS configuration to enable their alternative serial functions; UART5 is the RS485 interface. For the initial architecture, use the DWIN UART2 as a dedicated point-to-point serial link through a suitable RS232 transceiver (for example, a correctly selected MAX3232 interface), after verifying the exact voltage levels, cable pinout and wiring against the exact HMI revision.
Do not connect DWIN serial framing directly to the Modbus sensor bus. Do not connect RS232 voltage levels directly to ESP32 GPIO pins.

The VP/frame map in `DWIN_HMI_Config.md` is available for protocol encoding, but its stated ESP32 RS485/115200 transport is not a verified board connection and conflicts with this UART2/RS232 baseline. The onboard Waveshare RS485 UART is assigned to the MD02 field bus; do not share it with the HMI. Keep DWIN transport disabled until a separate UART, electrical interface, wiring, and HMI serial configuration are confirmed.
DWIN datasheet reference: <https://dwin.shop/upload/iblock/cca/btyakngh7ndchhwnu4u63s5r68w1v6na/DMG80480T050_A5WTR.pdf>

---

## 4. Actuator allocation

The firmware allocation below is the initial project baseline. Channel assignment must remain configurable only at build-time/hardware-profile level; the operator must not be able to remap relays from the HMI.

| Relay | GPIO | Assigned function | Command type |
|---|---:|---|---|
| CH1 | GPIO1 | Temperature fan 1 | Staged ON/OFF |
| CH2 | GPIO2 | Temperature fan 2 | Staged ON/OFF |
| CH3 | GPIO41 | Temperature fan 3 | Staged ON/OFF |
| CH4 | GPIO42 | Compressor 1 | Protected ON/OFF |
| CH5 | GPIO45 | Compressor 2 | Protected ON/OFF |
| CH6 | GPIO46 | Humidifier | Slow time-proportioned ON/OFF |

### 4.1 Mandatory plant assumption to verify

The above mapping assumes CH4 and CH5 operate **two independent compressor units**. If they are two contactors, two windings, or two stages of one compressor, do not use the independent two-compressor logic. Redesign the electrical interlock and firmware state machine from the compressor manufacturer's wiring diagram.

### 4.2 Motor switching policy

Default implementation policy: ESP32 board relay contacts operate appropriately rated low-voltage control circuits or interposing relay/contactor coils, not motor power directly. Any direct motor switching proposal requires documented verification of motor load category, inrush, contact rating, short-circuit protection and manufacturer approval. Compressors must use correctly selected motor contactors, overload protection and the manufacturer's required pressure/thermal/safety devices.

Each field load must have separately sized branch protection. Suppression (for example, suitable RC snubber/varistor for AC coils or flyback suppression for DC coils) must match the actual coil/load. Do not assume a 24 VDC contactor coil until selected.

---

## 5. Electrical architecture

```text
                         SITE AC SUPPLY
                               |
                 Main isolator / protection / earthing
                               |
           +-------------------+-------------------+
           |                   |                   |
      Control PSU         Fan motor branches   Compressor branches
      (selected DC)             |                   |
           |              motor protection      motor protection
           |              + contactor           + contactor
           |                   |                   |
           |                Fan motors          Compressors
           |
    Waveshare ESP32-S3-Relay-6CH
           |
           +-- CH1..CH6 relay contacts --> protected control circuits
           |
           +-- isolated RS485 bus --> MD02 sensor(s), energy meter,
           |                         optional Modbus DI module
           |
           +-- dedicated UART + RS232 transceiver --> DWIN HMI UART2
           |
           +-- SPI interface --> SD module (subject to verified pin allocation)
           |
           +-- I2C interface --> RTC (subject to verified pin allocation)
           |
           +-- Wi-Fi --> router --> internet --> Firebase --> web dashboard
```

### 5.1 Power and cabinet design requirements

- Select the controller supply voltage within the board's documented range and according to total load and power-quality requirements.
- Use separate, correctly protected power branches for controller electronics, sensors, HMI and actuator coils where appropriate.
- Size the DC supply for startup/inrush of connected control devices, not merely average consumption.
- Provide surge protection, earthing, branch protection and isolation appropriate to local electrical codes and the installation.
- Separate mains wiring from RS485, UART, sensor and other low-voltage signal wiring.
- Use terminal labels, ferrules, wiring ducts, a wiring schedule and a cabinet thermal calculation.
- Protect the controller/HMI from condensation, direct mist, washdown, corrosive fertilizer vapour and excessive temperature.
- Provide safe isolation and lockout/tagout procedure for maintenance.

This document is not a substitute for a site-specific electrical drawing, protection coordination or statutory inspection.

---

## 6. Communication architecture

### 6.1 RS485 Modbus RTU field bus

Use the onboard isolated RS485 interface for compatible field devices. The expected bus is a daisy-chain trunk with short stubs, twisted pair, correct polarity, a reference/grounding strategy specified by the transceiver/device manuals, and termination at the two physical ends only. Check whether the Waveshare onboard 120-ohm termination jumper is enabled; do not add extra terminators indiscriminately.

One Modbus transaction may be active on the bus at a time. The scheduler must prioritize environmental sensor polling over energy-meter polling. Each device must have a unique address. Every connected device on a shared bus must use compatible baud rate, parity and stop-bit settings; if the meter requires different serial settings, use a separate bus/interface or resolve this at hardware design time.

### 6.2 Device addresses and serial parameters

The older project configuration assigns MD02 sensor 1 to ID 1, sensor 2 to ID 2, and the energy meter to ID 3. The system sketch instead proposes sensor 1 ID 2 and energy meter ID 5. The current debug firmware follows the requested addresses, MD02 ID 2 and meter ID 5; verify the actual devices' configured addresses before relying on measurements. For bench diagnostics only, the firmware polls the prototype's candidate meter map and labels decoded values `UNVERIFIED`; it does not feed those values into controller or HMI state. Verify the meter's actual map before using the values operationally. The DWIN HMI on its dedicated serial link is not automatically a Modbus slave with an address.

| Device | Proposed bus/interface | Proposed address | Serial settings | Status |
|---|---|---:|---|---|
| MD02 sensor 1 | Modbus RTU / RS485 | 2 (current debug profile) | 9600, 8N1 provisional | Confirm actual variant/address |
| MD02 sensor 2 | Modbus RTU / RS485 | 3 (future candidate) | 9600, 8N1 provisional | Confirm before adding |
| Energy meter | Modbus RTU / RS485 | 5 (current debug candidate) | 9600 8N1 candidate only | Candidate map is debug-only/unverified; validate against the exact meter manual |
| HMI | Dedicated UART2/RS232 | Not applicable | 115200, N81 provisional | Confirm HMI configuration |
| Digital input module | Modbus RTU / RS485 or discrete I/O | 6 provisional | Unknown | Select exact module |

### 6.3 MD02 sensor register baseline

For the common XY-MD02 variant, the provisional protocol baseline is:

- Modbus RTU.
- Factory address often defaults to 1; configure the unit to the intended unique address.
- 9600 baud, 8 data bits, no parity, one stop bit as an initial assumption.
- Function code `0x04` (Read Input Registers).
- Temperature input register `0x0001`.
- Humidity input register `0x0002`.
- Scale factor 0.1 for the common register map.

These settings must be verified against the exact sensor label/manual and a real unit before driver acceptance. Validate signed temperature representation, range, scaling, byte order, CRC and error responses. Do not assume every MD02-branded device uses the same register map.

### 6.4 Energy meter

The architecture sketch does not provide the exact amiciSense model or the meter's register map. Do not invent Modbus function codes, register addresses, scale factors, signedness, word order, baud rate or parity. The meter driver remains blocked until the exact model and its communication manual are available. Environmental control must continue if the meter is unavailable.

### 6.5 HMI

The HMI uses a separate point-to-point serial channel. The ESP32 owns all control and configuration state. The HMI sends operator requests and displays values/acknowledgements received from the ESP32. The HMI must not independently implement a second copy of the PID logic.

---

## 7. Control system requirements

## 7.1 Temperature control

### Objective

Maintain the configured temperature setpoint using cooling capacity from fans and compressors. The current system is cooling-only.

### Controller direction and demand

Define:

`temperature_error = measured_temperature_C - temperature_setpoint_C`

Positive error means the measured temperature is above the setpoint and cooling demand should increase. The controller output is clamped to `0–100%`.

Use a configurable discrete-time PID controller with a fixed sample interval. Derivative action must be calculated on the measured process variable, not on the error, to reduce setpoint kick. Filter the derivative term. Implement integral anti-windup and output clamping. A configurable neutral/deadband region around the setpoint may be used to prevent unnecessary cycling; its exact value is a commissioning parameter.

### Output staging baseline

The controller output is converted to stages using configurable ON/OFF thresholds. The values below are **simulation/commissioning starting values only**. They are not verified for the greenhouse volume, fan capacity, compressor capacity, crop or climate.

| Stage | Output | ON threshold | OFF threshold |
|---:|---|---:|---:|
| 1 | Fan 1 | 15% | 10% |
| 2 | Fan 2 | 35% | 30% |
| 3 | Fan 3 | 55% | 50% |
| 4 | Compressor 1 | 70% | 65% |
| 5 | Compressor 2 | 90% | 85% |

Requirements:

- Thresholds are configurable and validated for sensible ordering.
- Each stage has hysteresis; ON and OFF thresholds must not be identical.
- Stage order and prerequisites must be confirmed against the actual plant layout.
- Fans may need to start before compressor enable and remain on for a run-on period after compressor stop. The exact fan dependency is plant-specific.
- If a compressor requires airflow proof, the required feedback must be wired and checked before the compressor can start.
- Do not start a compressor until its demand threshold is crossed **and** all compressor-specific timers, permissives and safety inputs allow it.
- No rapid time-proportioning or high-frequency PWM of compressor relays.

### Temperature control scope limitation

No heating output is included. Below-setpoint conditions cannot be actively corrected by the present hardware. The controller should report that condition without inventing a heating response.

## 7.2 Compressor protection and sequencing

Treat each compressor as an independent machine only after verifying there are two physically independent compressor units.

Each compressor has its own state and timers:

- Minimum OFF/restart lockout.
- Minimum normal ON time.
- Maximum starts per hour.
- Start spacing/delay between compressors.
- Lead/lag assignment and runtime balancing.
- Required fan/airflow permissives.
- Contactor auxiliary feedback (recommended/required for production diagnostics).
- Overload/trip and hardwired pressure/thermal safety-chain status.

Initial development values such as 180 seconds minimum OFF and 180 seconds minimum ON may be used in simulation only. Production values must come from the compressor manufacturer, refrigeration design and commissioning authority. The manufacturer's limits take precedence over any firmware default.

Protective trips and emergency shutdown override minimum normal runtime. Do not delay a safety shutdown to satisfy a minimum-run timer.

## 7.3 Humidity control

### Objective

Maintain the configured RH target when humidity is below target by controlling the single humidifier output.

Define:

`humidity_error = humidity_setpoint_RH_percent - measured_humidity_RH_percent`

Positive error means the air is below the RH target and humidification demand should increase. Use a separate PI controller with output clamped to `0–100%`.

### Relay time-proportioning

Convert PI demand to a slow time-proportioning window. A provisional 300-second window, 30-second minimum ON and 60-second minimum OFF may be used in simulation. Before physical operation, confirm the humidifier's allowed switching frequency, minimum run time and whether it is safe to cycle its power input. Some humidifiers require a dedicated enable input or have their own internal control; use the manufacturer's specified interface.

Requirements:

- Humidifier OFF when the RH sensor is invalid/stale.
- Humidifier OFF at or above the independent high-RH cutoff.
- Humidifier OFF in OFF mode and on critical safety fault.
- Minimum ON/OFF times respected during normal operation.
- Safety shutdown overrides normal minimum ON time.
- Humidity control is independent of temperature PID.

No active dehumidification function is included.

---

## 8. Operating modes and operator roles

The controller shall implement exactly three top-level modes:

| Mode | Behavior |
|---|---|
| `OFF` | All controlled actuator requests are OFF. Safety protection remains active. |
| `AUTO` | Local temperature PID and humidity PI generate requests; the safety/output layers arbitrate them. |
| `MANUAL` | Authorized local maintenance commands individual outputs through the same safety/output layers; time-limited. |

Rules:

- A reboot must never restore a previous manual ON command.
- Manual mode must have a configurable timeout and visibly display the remaining time.
- Manual compressor starts must obey the compressor protection/permissive logic.
- An emergency/safety trip overrides OFF/AUTO/MANUAL output requests as specified by the hardwired safety design.
- Cloud commands may update permitted setpoints/configuration only. They cannot directly energize outputs or place the controller in MANUAL mode.
- Operator access to PID parameters and manual controls should be password/PIN protected if required by the deployment's operating model.

---

## 9. Safety and reliability architecture

### 9.1 Hardwired protections

The firmware is supervisory control, not the sole safety layer. Design a hardwired safety chain appropriate to the equipment. At minimum, the electrical design must evaluate:

- Emergency stop / master isolation as appropriate.
- Compressor overload protection.
- Compressor high-pressure and low-pressure protection where required by the refrigeration system.
- Independent compressor thermal protection.
- Phase loss/phase sequence protection where applicable to three-phase motors.
- Motor branch short-circuit and overcurrent protection.
- Electrical leakage protection and protective earthing as required.
- Independent high-temperature cutout where the risk assessment requires one.
- Appropriate fan/airflow permissives for compressor operation.

A qualified electrical/refrigeration professional must determine the actual devices, ratings and wiring. The firmware must read safety status where feedback is provided, but hardwired protection must still interrupt hazardous energy independently of ESP32 operation.

### 9.2 Feedback inputs

Add an isolated digital-input module or equivalent hardwired inputs. Candidate feedback points:

| Input | Signal |
|---|---|
| DI1 | Overall safety-chain healthy |
| DI2 | Compressor 1 overload/trip |
| DI3 | Compressor 1 contactor auxiliary feedback |
| DI4 | Compressor 2 overload/trip |
| DI5 | Compressor 2 contactor auxiliary feedback |
| DI6 | Fan/airflow proof (define whether per fan or common) |
| DI7 | Humidifier fault/ready feedback, if supported |
| DI8 | Independent high-temperature trip/status |

This is a functional proposal, not a final wiring allocation. Confirm input voltage, polarity, isolation, normal/fault state, cable supervision and module type before implementation. For fail-safe signals, design the electrical logic so a broken wire or lost module supply is detectable as a fault where practicable.

### 9.3 Sensor strategy

One sensor is sufficient for initial bring-up; two geographically representative sensors are recommended for production. The second sensor can provide plausibility comparison and redundancy, but the system must define whether it controls on an average, a selected reference, a worst-case value, or a designated primary/secondary arrangement. Do not implement an average automatically without understanding the physical distribution and crop zones.

Sensor requirements:

- Freshness timestamp and timeout.
- Modbus CRC and exception validation.
- Range and finite-value checks.
- Plausibility/rate-of-change checks.
- Sensor disagreement threshold when multiple sensors exist.
- Calibration/offset parameters with audit trail.
- Clear stale/failed/degraded status.

Mount sensors at representative crop-canopy height and protect them from direct sunlight, direct humidifier discharge, water droplets, hot equipment surfaces and stagnant pockets.

### 9.4 Fault policy

Define output response per fault. Do not use one blanket policy without considering plant function. For example, all outputs OFF is suitable for startup and some sensor/logic faults, but the correct fan response during high temperature or compressor safety trips depends on whether fans are exhaust, circulation, condenser or cooling-pad devices.

At minimum define the following before field operation:

| Fault | Required behavior |
|---|---|
| Boot/reset | All relay outputs are explicitly set to verified OFF before services start |
| Temperature sensor invalid | Inhibit temperature automatic control and compressors; apply the approved fan safe-state policy; alarm |
| Humidity sensor invalid | Humidifier OFF; alarm |
| All environmental sensors invalid | Enter configured degraded/fault state; do not run compressors from stale values |
| High RH cutoff | Humidifier OFF; alarm |
| Compressor overload/pressure trip | Remove that compressor request immediately and latch/report trip as appropriate |
| Safety-chain open | Apply hardwired shutdown and report fault |
| Contactor feedback mismatch | Alarm and inhibit affected output; determine safe response |
| HMI disconnected | Local AUTO may continue with last validated settings; alarm/log HMI loss |
| Wi-Fi/cloud disconnected | Local control continues; queue telemetry where storage is available |
| SD-card unavailable | Local control continues; raise storage alarm |
| Energy meter unavailable | Local environmental control continues; raise meter communication alarm |
| Invalid NVS/configuration | Do not enable AUTO until a validated safe configuration is restored |

Fault reset policy must distinguish auto-clearing transient communication faults from manually acknowledged/latching safety trips.

---

## 10. HMI requirements

The DWIN HMI is a local operator interface. Its pages should include:

### Page 1 — Main dashboard

- Measured temperature and RH.
- Temperature and RH setpoints.
- Operating mode.
- Cooling demand percentage and humidity demand percentage.
- Individual requested and feedback states for all six outputs.
- Sensor health/freshness.
- Safety-chain status.
- Wi-Fi/cloud/SD/energy meter status.
- Active alarm summary.

### Page 2 — Setpoints

- Temperature setpoint.
- RH setpoint.
- Validated editable range and unit.
- Save/apply confirmation.
- Display of accepted active values after ESP32 acknowledgement.

### Page 3 — PID and staging

- Temperature Kp/Ki/Kd.
- Humidity Kp/Ki.
- Output demand.
- Stage ON/OFF thresholds.
- Compressor delay and lockout settings.
- Access control for advanced parameters.

### Page 4 — Diagnostics and alarms

- Sensor raw/engineering values and age.
- Modbus request success/error counters.
- Energy meter readings/status.
- Relay command state versus feedback state.
- Active and historical alarms.
- Fault timestamps and acknowledgement state.

### Page 5 — Manual/maintenance

- Individual actuator requests.
- Manual-mode timeout.
- Compressor lockout countdown and permissive status.
- Clear indication that manual commands remain subject to safety logic.
- No bypass of overload, pressure, emergency or safety-chain protections.

All HMI values are requests to the ESP32. The ESP32 validates and acknowledges or rejects each request. The HMI must redraw the accepted authoritative value, not assume that the user's tap succeeded.

---

## 11. Local logging and cloud supervision

### 11.1 SD-card logging

Log environmental and process data locally even when internet is unavailable. Suggested interval: 5 seconds for the initial prototype, adjustable during commissioning. Log events immediately.

Suggested record fields:

- UTC timestamp and monotonic uptime.
- Temperature and RH measurements for each sensor.
- Active temperature and RH setpoints.
- Temperature PID and humidity PI demand.
- Six output commands and available physical feedback states.
- Mode and system state.
- Energy meter voltage/current/power/energy values (when available).
- Sensor freshness/health flags.
- Active alarms and event code.
- Firmware version and configuration revision.

Use append-only or recoverable files, buffered writes and a bounded queue. SD-card errors must not block the control loop. Provide a defined behavior for missing RTC time and time synchronization after Wi-Fi returns.

### 11.2 Firebase and web dashboard

Firebase is a supervisory data service. A proposed initial data structure is:

```text
devices/
  polyhouse_001/
    metadata/
      device_id
      firmware_version
      configuration_revision
    status/
      online
      operating_mode
      system_state
      last_seen_utc
    telemetry/
      latest/
        timestamp_utc
        temperature_c
        humidity_rh_percent
        temperature_setpoint_c
        humidity_setpoint_rh_percent
        temperature_demand_percent
        humidity_demand_percent
        output_commands
        output_feedback
        energy
        sensor_health
    history/
      <time-bucket-or-record-id>/...
    commands/
      pending/
        <command_id>/...
    command_ack/
      <command_id>/...
    alarms/
      <event_id>/...
```

Cloud feature scope:

- Telemetry upload.
- Historical viewing on web dashboard.
- Online/offline/device health display.
- Approved remote setpoint updates only when remote setpoint control is enabled locally.
- Command expiry, unique command ID, configuration revision and acknowledgement.
- Device-specific authentication and restrictive database rules.

Security rules:

- Never embed a Firebase service-account private key or administrator credential in firmware.
- Use a device-specific authentication approach appropriate to the selected Firebase project.
- Reject expired, duplicated, malformed, unauthorized or stale-version commands.
- Cloud must never send direct relay ON/OFF commands.
- Cloud must not silently switch the system into MANUAL mode.
- Loss of Firebase must not affect local AUTO operation.

The database type, Firebase region, auth method, security rules, retention strategy and cloud function/API boundary must be finalized before cloud implementation.

---

## 12. Operating and performance requirements

The project must verify, rather than assume, the following:

- The controller survives repeated power cycles without unintended relay energization.
- The local temperature and humidity loops continue when Wi-Fi, router and cloud are unavailable.
- Modbus timeouts, invalid CRCs and sensor disconnects are detected and bounded.
- Sensor and HMI traffic never block control execution.
- SD writes and cloud requests never block control execution.
- Compressor protection timers use monotonic time and survive task scheduling jitter.
- The controller reports commanded output separately from physical feedback.
- Every configuration change is validated, revisioned and logged.
- Reboot never restores a prior Manual output state.
- Fault actions and alarm transitions are testable and documented.

Suggested development test: 72-hour bench soak, followed by a monitored field trial of duration agreed with the commissioning owner. The 72-hour test is an engineering acceptance step, not proof of long-term product certification.

---

## 13. Implementation phases

| Phase | Scope | Exit condition |
|---|---|---|
| 0 | Hardware/interface freeze | Final wiring, device models, addressing, safety inputs and electrical drawings approved |
| 1 | ESP-IDF base and relay safe-state | Reboots and resets cause no unintended output activation |
| 2 | RS485/MD02 and sensor validation | Valid readings match reference; timeout/CRC faults detected |
| 3 | Hardware-independent controllers and staging | Unit tests pass with simulated sensor profiles |
| 4 | Output manager, compressor state machines and safety inputs | All defined fault/action tests pass |
| 5 | DWIN HMI | Local monitoring/configuration works; HMI loss does not stop AUTO |
| 6 | RTC, SD and energy meter | Logging works; meter failure does not affect control |
| 7 | Wi-Fi, Firebase and dashboard protocol | Cloud outage does not affect local control; commands authenticated/validated |
| 8 | Commissioning, tuning and soak testing | Signed test/commissioning record and approved operating parameters |

---

## 14. Decisions required before production

These are explicit open items. Firmware must not silently invent answers.

1. **Compressor arrangement:** Are CH4 and CH5 two independent compressor units, or two control stages/contactors belonging to one unit?
2. **Fan function:** Are the three fans exhaust fans, circulation fans, condenser fans, cooling-pad/evaporative fans, or a combination? Which fans must run before/during/after each compressor?
3. **Load data:** What are the voltage, phase, rated current, starting/inrush current, duty and protection requirements for each motor/compressor/humidifier?
4. **Safety chain:** Which pressure switches, thermal overloads, emergency stop, phase protection and airflow proofs are installed? What are their normal/fault states?
5. **Environmental requirements:** What crop, polyhouse volume, target temperature/RH range, allowable variation and high/low limits apply?
6. **Sensor count/placement:** Is a second sensor accepted? Where will both sensors be located, and which value is authoritative for control?
7. **Humidifier behavior:** Is its supply input allowed to be power-cycled? What are its minimum ON/OFF times and maximum switching frequency?
8. **Energy meter:** What is the exact model and its Modbus manual/register map?
9. **HMI serial setup:** Confirm UART2 mode, baud rate, cable pinout, electrical levels and DGUS variable map.
10. **SD/RTC hardware:** Confirm exact modules and available ESP32 pins without conflicts with the board/peripherals.
11. **Cloud design:** Confirm Firebase product, database rules, authentication, retention and dashboard stack.
12. **Enclosure/site installation:** Confirm cabinet location, IP rating, condensation/thermal management, cable routing and earthing.

Until the critical actuator, safety and sensor decisions are closed, firmware may be developed against simulated devices but must not be used to operate the production plant.

---

## 15. Reference documents

- User-provided `iot-polyhouse-architecture-sketch.drawio.pdf` — two-page initial hardware architecture and selected device references.
- Waveshare ESP32-S3-Relay-6CH documentation: <https://docs.waveshare.com/ESP32-S3-Relay-6CH>
- Waveshare ESP32-S3-Relay-6CH schematic: <https://files.waveshare.com/wiki/ESP32-S3-Relay-6CH/ESP32-S3-Relay-6CH-Sch.pdf>
- DWIN DMG80480T050_A5WTR datasheet: <https://dwin.shop/upload/iblock/cca/btyakngh7ndchhwnu4u63s5r68w1v6na/DMG80480T050_A5WTR.pdf>
- Espressif ESP-IDF watchdog documentation: <https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/system/wdts.html>
- Firebase Realtime Database REST documentation: <https://firebase.google.com/docs/database/rest/start>

> **Engineering note:** This file specifies intended system behavior and an architecture baseline. It is not an electrical installation design, a refrigeration design, a functional-safety certificate or an authorization to connect mains/motor loads. Final electrical protections and operating limits must be selected from actual equipment data and applicable standards by qualified personnel.
