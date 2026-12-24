# Reliable IoT Polyhouse Firmware — Architecture and Delivery Plan

**Status:** Proposed architecture; hardware and release gates are not yet closed  
**Planning baseline:** 2026-12-20  
**Target:** Waveshare ESP32-S3-Relay-6CH (exact board revision and flash size to verify)  
**Purpose:** Agree the toolchain, runtime model, safety boundaries, OTA design, and implementation sequence before production firmware work begins.

## Current local firmware increment

The current local firmware is divided into state/configuration, sensor transport/protocol, climate control, HMI, and diagnostics modules. UART0 at 115200 baud accepts `T 35 H 60` to update validated, NVS-persisted setpoints, and emits a five-second sensor/control/energy/SD status snapshot. An SPI SD logger uses GPIO10 (CS), GPIO11 (MOSI), GPIO12 (SCK), and GPIO13 (MISO), mounts without formatting, and appends CSV snapshots every ten seconds. These SD pins are an explicit wiring profile for the external SPI module and must match the installed wiring.

The current MD02 profile uses the requested sensor address 2, FC 0x04, registers 0x0001/0x0002, scale 0.1, and 9600 8N1; confirm the actual sensor's configured address before relying on readings. For the supplied meter SKU, a debug-only candidate profile uses requested ID 5, 9600 8N1, FC 0x04 and the old prototype's 32-bit big-endian register blocks. The manufacturer register map/default ID were not found, so all meter output is explicitly marked `UNVERIFIED`, kept out of control/HMI state, and must not be treated as authoritative. Reactive energy has no address in that candidate map. The Waveshare board documentation identifies the RS485 UART pins, but transceiver direction behavior still needs bench confirmation. Controller gains are commissioning placeholders.

Relay outputs remain inhibited: relay polarity, actuator roles, compressor protections, and fault-response policy are not verified. The supplied DWIN VP map has a separate frame encoder, but its physical transport is not active. The DWIN configuration's RS485/115200 setting conflicts with the system plan's UART2/RS232 default, and the board's onboard RS485 UART is reserved for the MD02 bus. Confirm a separate UART, electrical interface, baud/mode, and HMI project before enabling it. The browser HMI remains the active local interface. Firebase integration is intentionally out of scope for this increment.

Wi-Fi starts a password-protected `EPH-<MAC>` provisioning AP (SSID/password printed to the serial console) at `http://192.168.4.1/`; router credentials can be entered in the local HMI. AP access remains available while station connectivity is attempted. HTTPS OTA uses the existing version/image URLs, the ESP certificate bundle, rollback, and checks both project identity and image version. Publish a native ESP-IDF `polyhouse_firmware` image and keep its project version aligned with `var.txt`; the legacy Arduino image is intentionally rejected. The boot ACK preserves the reference sketch's RTDB path and payload; with the current empty auth token it succeeds only if database rules permit the unauthenticated write, and only HTTP 2xx is logged as accepted. This does not add Firebase telemetry or cloud control.

## 1. Executive decisions

| Area | Recommended baseline | Reason / constraint |
|---|---|---|
| Framework | Native ESP-IDF with C++ application code | Direct support for ESP32-S3, its FreeRTOS port, NVS, diagnostics, OTA, and rollback |
| ESP-IDF version | ESP-IDF v6.1.1 as the initial pinned baseline (stable documentation consulted for this plan) | Confirm chip-revision and dependency compatibility during Phase 0; record the exact IDF tag, tool versions, and component lock; never build against a floating `stable` or `master` |
| Build and flashing | PlatformIO Core with the official `espressif32` platform v9.0.0, `framework = espidf`, and board `waveshare_esp32_s3_relay_6ch` | This platform release supplies ESP-IDF v6.1.1 and includes the exact Waveshare board profile; no ESP-IDF VS Code extension is needed |
| Language | C++ for domain logic and drivers; ESP-IDF C APIs where appropriate | Keep control logic testable while using the native SDK |
| RTOS | ESP-IDF FreeRTOS dual-core SMP | Use queues, task notifications, event groups, and bounded critical sections where they fit; do not assume Vanilla FreeRTOS scheduling details |
| CPU affinity | Start with unpinned tasks unless a measured timing or peripheral constraint requires pinning | Core 0 is commonly used by protocol tasks, but neither core is a hard real-time island; measure jitter and load before pinning |
| Control boundary | Local control remains functional without Wi-Fi, cloud, SD, HMI, or energy-meter service | Cloud and user interfaces submit validated requests; none may write relay GPIOs |
| OTA | ESP-IDF HTTPS OTA to the inactive app slot, with image validation, pending-verify boot, self-test, and rollback | Avoid custom flash-update code and the legacy updater's disabled TLS validation |
| Initial actuator policy | Outputs start in the physically verified safe state; automatic operation is inhibited until commissioning and required permissives are valid | Software cannot substitute for hardwired motor and personnel safety protections |

**Framework migration decision:** Keep PlatformIO as the build/IDE workflow, but use its native ESP-IDF framework integration. Replace the current pioarduino/Arduino platform and generic DevKit board profile with the pinned official PlatformIO Espressif32 platform and Waveshare board profile above. PlatformIO is the project/build wrapper; the firmware itself uses ESP-IDF APIs and ESP-IDF FreeRTOS. Do not copy the unfinished sketches wholesale or combine Arduino and native ESP-IDF application frameworks.

## 2. Workspace findings and lessons to carry forward

The following items were found in the repository and the separate `project` directory. They are evidence about prior experiments, not validated production behavior.

| Reference | What it provides | What must not be assumed |
|---|---|---|
| `platformio.ini` | A PlatformIO / Arduino ESP32-S3 build configuration and a declared 16 MB flash setting | The generic board profile and declared flash size do not prove the actual Waveshare revision, flash, pins, or relay polarity |
| `../project/main.cpp` | A FreeRTOS task sketch, NVS setpoint persistence, and attempted core placement | Several control, logging, and cloud task bodies are placeholders; tasks are not checked for creation failure; the HMI object is initialized with `Serial1` despite a separate `SerialDWIN` instance; it is not a complete firmware |
| `../project/config.h.ino` | Candidate relay GPIOs, RS485 pins, UART/SD pin guesses, task periods, and Modbus IDs | Values conflict with other documents and are not a reviewed board profile; notably sensor/meter addresses, control periods, HMI UART use, and SD pins must be verified |
| `../project/modbus_manager.cpp` | MD02 register conversion and an attempt at a single-bus polling state machine | `ModbusMaster` transactions are synchronous; a frequent `update()` call does not make the transaction non-blocking. The energy-meter map and float word order need its exact manual and bench verification |
| `../project/control_loop.cpp` | Candidate PID, staging, compressor lockout, and humidifier logic | It includes an assumed Fan 1 sensor-fault action, direct relay writes, and humidity-driven cooling behavior that depend on the real plant. Do not copy these as safety policy or production tuning |
| `../project/cloud_firebase.cpp` and `cloud_firebase.h` | An initial Firebase telemetry and setpoint-stream experiment | It has a separate, incompatible state model and compile-time credential placeholders. No credentials belong in source; remote commands need a reviewed identity, validation, expiry, and authorization design |
| `reference intial ota.cpp`, `src/OtaService.cpp`, `src/OtaService.h` | An earlier Wi-Fi provisioning / version-check / HTTP firmware download experiment | `WiFiClientSecure::setInsecure()` disables server certificate verification; the mutable integer marker and fixed branch URL do not authenticate or describe a release; the updater has no documented candidate self-test/rollback contract. Do not port this OTA implementation |
| `POLYHOUSE_SYSTEM_PLAN.md` and `POLYHOUSE_FIRMWARE_IMPLEMENTATION.md` | Prior system and module requirements that informed this revision | Reconcile their assumptions with this plan before implementation; this document is the proposed firmware delivery baseline, not confirmation that the physical system matches it |

### 2.1 Consolidated legacy conflicts

Resolve these conflicts from hardware evidence rather than choosing whichever document has the newest-looking value:

- The plan and sketch assign different Modbus slave addresses and polling periods.
- The sketch assumes active-high relays and writes LOW at boot, while the actual relay-board polarity and reset behavior have not been demonstrated.
- The DWIN model's electrical interface, UART instance, GPIO allocation, baud rate, DGUS variable addresses, and actual cable are not frozen. UART numbers in Arduino code are not proof of the board's available pin routing.
- SD, RTC, and safety-input pins are guessed or not assigned. The board's onboard functions and boot/strapping/USB constraints must be considered before allocating GPIOs.
- Fan purposes, compressor topology, field feedback, independent hardwired protections, and the plant-specific safe action on sensor loss are unresolved.
- Cloud authentication, firmware hosting, release approval, and device provisioning are not decided.

## 3. Product boundary and non-negotiable invariants

### 3.1 Intended initial capability

The proposed plant has one or more temperature/RH sensors, three fan outputs, two compressor outputs, one humidifier output, a local HMI, optional SD logging, optional energy monitoring, Wi-Fi, and a supervisory cloud service. The current actuator set supports cooling and humidification only:

| Condition | Present capability |
|---|---|
| Temperature above target | Cooling, subject to verified fan/compressor arrangement and capacity |
| Temperature below target | No active heating |
| Humidity below target | Humidification |
| Humidity above target | Stop humidifier and alarm; no dedicated dehumidification is defined |

Do not promise active heating or dehumidification without corresponding hardware and a revised control/safety design. Fan ventilation is not a guaranteed humidity-reduction method.

### 3.2 Invariants

1. Local control and hardwired protective circuits remain independent of cloud/network availability.
2. No network, filesystem, HMI, or Modbus operation occurs in the control calculation path.
3. One application component owns physical relay writes. Every other component requests logical output states through it.
4. Invalid, stale, out-of-range, or implausible measurements are explicitly invalid; never substitute zero or a prior value without an age/validity flag.
5. HMI and cloud inputs are requests. They are range-checked, authorized, persisted safely, acknowledged, and still subject to local interlocks.
6. No remote command can directly energize a relay, bypass an interlock, or enter maintenance/manual mode.
7. Runtime output states are never restored as ON after reset. A reset begins in the verified safe output state.
8. Compressor timing values and control tuning come from the equipment requirements and commissioning measurements, not generic constants.
9. All elapsed-time decisions use a monotonic clock. UTC is for records and display only.
10. The ESP32 firmware is not a safety-certified controller. Required emergency stops, pressure/thermal trips, overloads, and other protective chains are hardwired.

## 4. Phase 0: freeze facts before selecting pins or energizing loads

Create a reviewed hardware/interface register and close the blocking items below before hardware-specific implementation. Record source manual, revision, observed value, reviewer, and test evidence for each item.

### 4.1 Board and electrical facts

- Exact Waveshare board product/revision, ESP32-S3 module/chip revision, flash size, PSRAM presence, schematic, connector pinout, and power input.
- Relay GPIO map and actual active level; contact form; relay behavior while reset, bootstrapping, watchdog reset, and loss of controller power.
- Whether a passive hardware bias or external circuit guarantees the desired relay state before firmware configures GPIO.
- Actual function of each fan; whether CH4 and CH5 control two independent compressor units; humidifier type and permitted switching rate.
- Motor nameplate/start current and duty; contactors, overloads, phase protection, pressure switches, independent emergency stop, coil suppression, branch protection, earthing, enclosure, and installation environment.
- Required isolated feedback inputs and the module/interface used to read them.

**Important:** GPIO initialization to OFF is not a guarantee of safe physical behavior before application startup. Verify boot/reset behavior with disconnected loads and add hardware bias/interlocks as required.

### 4.2 Field interfaces

- Exact MD02 model/firmware, default and commissioned address, framing, function code, register map, scaling, signedness, timeout, and response time. Confirm addresses with every device physically present.
- Production sensor count, placement, disagreement threshold, stale timeout, and degraded-mode action.
- Full energy-meter model/manual/register map/word order; do not implement it until available.
- Exact DWIN model/revision, UART mode and electrical levels, transceiver, pinout, baud, HMI project, VP/page map, packet captures, and command acknowledgement behavior.
- Selected SD and RTC hardware, pin allocation, filesystem/format, endurance expectations, and offline clock behavior.

### 4.3 Control and operations

- Crop/operating envelope and operator-authorized setpoint limits.
- Plant-validated action for each fault: sensor failure, disagreement, safety-chain trip, loss of a fan, compressor feedback mismatch, and high temperature. Do not assume “all outputs off” or “Fan 1 on” is safe for every failure.
- Compressor manufacturer limits: minimum ON/OFF times, maximum starts/hour, restart delay, lead/lag policy, and permitted response to hardwired trips.
- Which local mode is supported after reboot, who can enter MANUAL, and how manual mode expires.
- Cloud/database choice, device identity and provisioning, authentication, authorization, command schema, telemetry retention, firmware host, release approval, and operator OTA enablement.
- Recovery method for a failed or interrupted update, signing-key custody, and whether Secure Boot / flash encryption are production requirements.

**Phase 0 exit:** Reviewed wiring/interface register, safe-state truth table, control/fault policy, board/flash confirmation, and approved cloud/OTA threat model. No unresolved item may be silently filled with a code default.

## 5. Toolchain and repository layout

### 5.1 Build baseline

- Use PlatformIO Core (CLI or its PlatformIO IDE integration) on Windows; the separate Espressif ESP-IDF VS Code extension is not required.
- Pin the official platform package, not a floating branch or `stable` URL: `platform = espressif32 @ 9.0.0`, `framework = espidf`, and `board = waveshare_esp32_s3_relay_6ch`. PlatformIO's v9.0.0 release notes list ESP-IDF v6.1.1 and this Waveshare board profile.
- Treat the PlatformIO platform as the SDK/toolchain distributor. Verify the resolved ESP-IDF version in the first reproducible build; do not independently override the IDF/toolchain packages unless a tested compatibility reason requires it.
- Start with a minimal C++ application and native ESP-IDF components. Use the ESP-IDF component manager for external components and commit its dependency lock where supported by the selected PlatformIO/IDF setup.
- Check in `platformio.ini`, `sdkconfig.defaults`, the project CMake files, a reviewed partition CSV, and reproducible build/test instructions. Keep secrets and local machine paths out of these files.
- Use `pio run`, `pio run -t menuconfig`, `pio run -t upload`, and `pio device monitor` as the standard developer flow. Capture the board, platform version, resolved ESP-IDF/compiler versions, partition table, and image hash for every release.
- Keep any Arduino sketches isolated as references. Do not add the Arduino framework to the production application.

### 5.2 Proposed source organization

Introduce files only as their phase begins; this is a destination, not a request to create empty placeholders.

```text
polyhouse-controller/
├── CMakeLists.txt
├── sdkconfig.defaults
├── partitions.csv
├── main/
│   ├── CMakeLists.txt
│   ├── app/                 # startup, state machine, task wiring
│   ├── board/               # verified board profile and pin map
│   ├── domain/              # typed state, config, alarms, snapshots
│   ├── drivers/             # relay, RS485/Modbus, HMI, SD/RTC
│   ├── control/             # controllers, staging, compressor state
│   ├── safety/              # input status, permissives, fault actions
│   ├── services/            # config, storage, Wi-Fi/cloud, OTA
│   └── include/
├── components/              # only reviewed reusable components
├── test/                    # host and ESP-IDF Unity tests
├── hardware/                # board profile, wiring, manuals/register maps
└── docs/                    # control specification and commissioning evidence
```

Keep the domain/control engine independent of ESP-IDF and hardware where practical so it can be host-tested. Hardware-specific pins belong in one verified board profile; do not scatter GPIO numbers or assign an unverified pin in an early phase.

## 6. Runtime and FreeRTOS design

### 6.1 Ownership and task boundaries

Use the fewest tasks needed to give blocking I/O a bounded home. The following is an initial design, not a final priority/timing prescription:

| Owner/task | Responsibilities | Must not do |
|---|---|---|
| Startup/system supervisor | Initialize safe outputs first; load/validate config; create services; drive boot/commissioning/fault states; report reset reason | Enable AUTO before required sensors, config, and safety permissives are valid |
| Safety input monitor | Read cached or fast isolated inputs, detect trips/feedback mismatch, publish timestamped status and fault events | Replace hardwired protection or perform slow network/filesystem I/O |
| Control task | At a fixed, measured cadence calculate temperature/RH demand and logical requests from immutable snapshots | Call GPIO, Modbus, HMI, SD, Wi-Fi, cloud, or blocking locks |
| Output manager | Sole logical authority for arbitration, permissions, sequencing, and relay transition requests | Accept raw relay commands from HMI/cloud |
| Relay driver | Initialize and write only the six verified relay GPIOs; report errors | Be called directly by unrelated services |
| RS485/Modbus owner | Serialize all bus transactions; poll control sensors ahead of optional meter data; bound transaction timeouts; publish fresh/invalid snapshots | Allow concurrent access to UART or bus |
| HMI service | Parse bounded frames, validate user requests, publish results/acknowledgements | Mutate controller internals or write relays |
| Storage service | Consume bounded log/event queues and perform SD/RTC work | Block control or hold shared state locks during I/O |
| Connectivity/cloud service | Wi-Fi events, authenticated telemetry, validated configuration requests, reconnect/backoff | Affect local control when disconnected |
| OTA service | Check release policy, download and validate candidate in a maintenance-safe state, record progress/result | Run as an uncontrolled timer callback or update while unsafe |

Start with a control period of approximately one second for slow environmental control, and a separate safety-input sampling period chosen from the safety hardware's response requirements. Measure the actual Modbus timing and control jitter before fixing periods. These are engineering starting points, not safety guarantees.

### 6.2 Core placement and scheduling

- Use ESP-IDF FreeRTOS SMP; do not copy the sketch's unconditional “all real-time work on Core 1, all I/O on Core 0” layout.
- Begin with `tskNO_AFFINITY` where supported and use bounded tasks, sensible priorities, and blocking/yielding waits. The SDK's protocol tasks commonly use Core 0, but that is not a promise of isolation or determinism.
- Instrument control-period jitter, execution time, CPU load, queue high-water marks, and task stack high-water marks under simultaneous Wi-Fi, Modbus, HMI, and SD activity.
- Pin a task only when a measured requirement or SDK/peripheral constraint justifies it. If control is pinned to Core 1, document the reason and verify that Core 0 protocol load, inter-core communication, and worst-case control latency remain acceptable.
- Enable and configure task/interrupt watchdogs for the selected ESP-IDF release. Each monitored task feeds its own health only after completing its work; never feed a watchdog from an unrelated central loop.
- Avoid busy loops, long critical sections, blocking sleeps in time-critical work, and uncontrolled dynamic allocation after startup.

### 6.3 Data exchange

- Use single-writer ownership per peripheral and immutable value snapshots for measurements/configuration/output feedback.
- Use fixed-capacity FreeRTOS queues or task notifications for commands/events; define full-queue policy and counters. Coalesce replaceable telemetry snapshots; never silently drop safety/fault events.
- Keep synchronization short and bounded. The control task must not wait on a mutex held by network, SD, or HMI code.
- Give each measurement a value, validity, monotonic receive time, sequence/error counters, and quality status.
- Carry commands as typed, validated requests with origin, authorization, expiry, and configuration revision.

## 7. Control, outputs, and fault behavior

### 7.1 State and modes

Define explicit states such as `BOOT_SAFE`, `INITIALIZING`, `WAIT_PERMISSIVES`, `AUTO`, `MANUAL`, `DEGRADED`, `OTA_PENDING_VERIFY`, and `FAULT`. Define the allowed transitions and outputs for each state before implementation. At reset, return to a safe state; never restore a previous manual ON request.

Support only the modes approved in Phase 0. If MANUAL is required, make it local, authorized, time-limited, visible, and subordinate to all safety interlocks. Cloud may request approved setpoint/configuration updates only.

### 7.2 Controller and stage design

- Temperature controller: cooling demand only, normalized to 0–100%; fixed measured sample interval; derivative on measurement if PID is retained; output clamp; anti-windup; explicit reset/bumpless transition behavior.
- Humidity controller: humidification demand only, normalized to 0–100%; independent maximum-RH cutoff; validated sensor required; slow relay time-proportioning only if the humidifier manufacturer permits the switching rate.
- Output staging: configurable thresholds with separate ON/OFF hysteresis and minimum dwell where appropriate. Stage values are commissioning parameters, not defaults to energize production hardware.
- Compressor manager: independent state per physical compressor only if the hardware is two independent units; manufacturer-defined minimum ON/OFF, start limits, restart lockout, sequencing, and feedback handling.
- Humidity must not implicitly start a compressor for dehumidification unless the plant has validated that capability and the system plan is revised.
- Distinguish commanded output from actual feedback. A commanded/actual mismatch is an explicit fault/event.
- Sensor-fault and high-temperature responses are a signed-off plant safety decision. Keep emergency protection hardwired; do not encode an unreviewed “fan on/off” rule.

### 7.3 Configuration

Use typed, versioned configuration in NVS with range validation, integrity/error handling, migration tests, and safe defaults that inhibit automatic operation pending commissioning. Persist settings transactionally where possible. Do not persist live relay states. Keep firmware rollback compatibility in mind: a candidate app must not irreversibly migrate shared NVS before it is confirmed valid.

## 8. OTA and release architecture

### 8.1 Device update mechanism

Use ESP-IDF's `esp_https_ota` / native OTA APIs, not `Update.writeStream()` custom code. Confirm the physical flash capacity and worst-case signed application size before freezing the table. Reserve two OTA app slots (`ota_0`, `ota_1`) plus the required `otadata` partition; include NVS and any required calibration/keys partitions. Add a factory/recovery image only if its recovery value justifies the measured flash cost. SD card logging does not need to consume OTA app space.

The first production-capable partition table must be selected before feature development and tested on the actual board. Changing the table after deployment can require a recovery/reflash plan.

### 8.2 Release manifest and artifact validation

Publish immutable, versioned release artifacts; do not fetch a mutable branch path or trust a plain integer file as the release definition. A manifest should identify at least:

- product/device family and hardware revision;
- semantic firmware version, build/commit ID, and minimum compatible boot/config schema;
- exact binary URL, byte length, digest, and release channel;
- image-signature information and release metadata authenticity;
- publication time and any expiry/rollout constraints.

Require HTTPS with server certificate validation using an approved CA bundle or maintained trust anchor. Never use `setInsecure()`. Require cryptographic image-signature verification against an approved public key and authenticate release metadata; verify the image using ESP-IDF image validation. A checksum is for corruption detection, not a substitute for authenticity. Reject wrong-target, incompatible, undersized/oversized, malformed, expired, unsigned, or unauthorized releases before selecting them for boot.

### 8.3 Safe install and rollback

1. OTA checks are rate-limited and policy-controlled; no update is required for autonomous control.
2. Start installation only in an explicitly approved maintenance-safe condition: required outputs and safety chain meet the signed-off OTA policy, and loss of the running application during reboot will not create an unsafe plant condition.
3. Download to the inactive OTA slot. Network interruption, invalid TLS, bad signature, low space, or flash-write error leaves the currently running image bootable.
4. Reboot into the candidate with ESP-IDF app rollback enabled. On first boot, run a bounded self-test for image/config compatibility, boot-critical initialization, watchdog, and required local interfaces without energizing process outputs.
5. Call `esp_ota_mark_app_valid_cancel_rollback()` only after the candidate passes the defined self-test. On failure, call the invalid-and-rollback path or allow the bootloader's pending-verify reset handling to roll back.
6. Report update result, running version, rollback cause, and reset reason when connectivity is available; local operation must not wait for acknowledgement.
7. Test power loss at every update stage and verify recovery on physical hardware.

Use backward-compatible or transactional NVS schema migrations because app-slot rollback does not roll back application data/configuration changes. Keep configuration intact across successful and failed app updates.

### 8.4 Product security and OTA gates

- Define release signing-key custody, separation of development/production keys, authorized release workflow, revocation/recovery, and device identity before field deployment.
- Decide Secure Boot v2, flash encryption, anti-rollback security version, and encrypted credential storage as a product security review. These settings and eFuse operations can be irreversible or complicate recovery; do not burn eFuses on prototypes or production units until signed release and recovery procedures have been rehearsed.
- Never embed Wi-Fi passwords, Firebase administrator/service-account credentials, private signing keys, or fleet-wide device secrets in source or public firmware metadata.
- OTA transport is not authorization: require device/release policy, signed image validation, audit trail, and staged rollout.
- Start with bench-only OTA on a controlled test device; then a small canary group; only then approve wider deployment.

## 9. Communications, storage, and cloud

### 9.1 Modbus/RS485

- One owner for the physical bus; one outstanding request at a time; CRC, exception, response-length, timeout, retry, and per-device offline tracking.
- Prioritize environmental sensor freshness over energy data. Meter outage must not delay or fault climate control.
- Use the exact vendor register manual. Validate values against a trusted instrument and test address collisions, wrong framing, bad CRC, unplugged devices, delayed responses, and bus recovery.
- Do not issue speculative reads/writes or reset a healthy bus because an unrelated device is offline.

### 9.2 HMI

- Treat the ESP32 as source of truth. HMI edits become typed requests; show accepted/rejected result and synchronize accepted settings back to the display.
- Use a bounded parser with known frame format, length checks, timeout/resynchronization, command range checks, and captured-frame tests.
- No HMI response or disconnection may stall local control. Do not invent VP addresses or use RS232-level signals directly on ESP32 GPIO.

### 9.3 Logs and telemetry

- Log time-stamped sensor quality, setpoints, demand, requested/commanded/feedback outputs, modes, faults, reset reason, firmware version, and energy data only when valid.
- Use a bounded queue and a separate storage task. Define queue-overflow behavior, SD removal/recovery, file integrity, and event priority.
- Prefer monotonic uptime plus UTC-quality status when RTC/NTP time is unavailable; never label uptime-derived time as UTC.
- Store offline telemetry within a fixed storage budget; bound retry/backoff and upload batches.

### 9.4 Cloud service

Finalize Firebase/database choice and auth model before the cloud phase. Cloud is supervisory: telemetry, alarms, approved setpoint/configuration requests, acknowledgements, and OTA campaign metadata. Validate command identity, authorization, ID uniqueness, issue/expiry time, revision, and allowed fields; reject stale/replayed/invalid input. Never accept direct actuator commands or remote manual mode. Wi-Fi/cloud loss must not alter local AUTO behavior.

## 10. Verification strategy and acceptance criteria

### 10.1 Layers of testing

1. **Host tests:** controller sign/saturation/reset behavior, stage hysteresis, compressor timer state machine, sensor validation, command/config validation, alarm transitions, and OTA policy decisions.
2. **ESP-IDF component tests:** Modbus framing/CRC/timeout, HMI parser, NVS migration, queue overflow, and serialization using ESP-IDF Unity where target facilities are needed.
3. **Hardware-in-loop:** relay polarity and boot/reset states with safe test loads; RS485 sensors/meters; HMI transceiver and known frames; SD/RTC; Wi-Fi loss/recovery; watchdog/reset; OTA and rollback.
4. **System/soak:** simultaneous I/O and network load, power interruption, EMI during contactor operation, heap/stack/queue trends, alarm behavior, and supervised field operation.

### 10.2 Minimum release gates

- Repeated power-on, brownout, watchdog, and software reset never produce an unintended relay transition.
- Each relay's physical ON/OFF state and reset state are verified on the actual board before loads are connected.
- Sensor invalidity/staleness is detected within the approved timeout; the exact documented fault action occurs.
- Modbus CRC, timeout, collision, delayed response, and meter outage do not corrupt control or starve sensor polling.
- Control timing remains within the measured engineering budget during simultaneous HMI, storage, Wi-Fi, and cloud activity.
- Compressor starts and stops obey manufacturer limits; safety trips override ordinary control timing as specified by the hardwired design.
- HMI, SD, meter, Wi-Fi, Firebase, and internet can each be disconnected without violating local-control invariants.
- OTA rejects invalid server certificates, wrong target/version, corrupt/unsigned images, incompatible schema, and insufficient slot capacity.
- Interrupted download/flash and failed candidate self-test leave the previous known-good firmware bootable; configuration remains readable.
- A production soak test (minimum duration agreed in commissioning; proposed 72 hours on bench) has no unexplained reset, task-watchdog event, data corruption, uncontrolled output transition, or unbounded memory/queue growth.
- All unresolved assumptions are either closed with evidence or listed as explicit operating limitations in the release record.

## 11. Implementation sequence

Each phase is a separate change set with a build/test report and an explicit exit review. Do not ask a code generator to create the whole firmware in one pass.

| Phase | Deliverable | Exit condition |
|---|---|---|
| 0. Facts and safety freeze | Hardware/interface register, safe-state truth table, control/fault policy, OTA/security decisions, exact board/flash evidence | Blocking assumptions in Section 4 are resolved or explicitly excluded from the first release |
| 1. Native project and safe boot | Pinned IDF project, target/profile, logging/reset diagnostics, relay driver and safe initialization with no process logic | Build/flash is repeatable; physical reset/boot output behavior is verified with safe test loads |
| 2. Partition and OTA foundation | Final measured two-slot partition table, HTTPS validation, signed release checks, pending-verify self-test and rollback on a minimal image | Power-cut, invalid-image, failed-first-boot, and recovery tests pass before adding plant control |
| 3. Sensor transport | RS485 owner, MD02 driver/scheduler, validation/freshness model, simulated and bench tests | Exact physical readings and fault cases match the approved sensor specification |
| 4. Pure control logic | PID/PI (if retained), staging, humidifier timing, compressor state machine, host tests | Simulation and property/edge tests pass; no production tuning is claimed |
| 5. Safety/output arbitration | Safety input monitor, fault/state transitions, OutputManager, relay integration and feedback | Every fault maps to the signed-off truth table; no bypass path to GPIO exists |
| 6. Local interface and persistence | Versioned NVS config, DWIN protocol/VP map, local mode/alarms and acknowledgements | HMI loss does not affect AUTO; corrupt/old config fails safely |
| 7. Storage and optional meter | RTC/SD queue and recovery; meter driver only with exact manual | SD/meter failure is isolated from control and logged accurately |
| 8. Wi-Fi/cloud | Provisioning, authenticated telemetry, offline buffering, validated remote config, command acknowledgements | Cloud loss/reconnect and invalid/replayed commands pass tests |
| 9. Release and commissioning | Signing/release pipeline, staged OTA rollout, requirements-to-test traceability, wiring and commissioning records | All acceptance gates pass on production-intent hardware; operator recovery procedure is rehearsed |

**Do not begin Phase 1 hardware output work until Phase 0's relay polarity/reset and physical safe-state evidence is available. Do not deploy Phase 2 OTA outside a bench fleet until signing, authorization, and recovery policy are approved.**

## 12. Decisions to bring back before implementation

1. Confirm exact board revision, ESP32-S3 chip/flash/PSRAM, relay polarity, contact type, and reset behavior.
2. Confirm fan functions, compressor topology, load/control circuits, hardwired safety devices, feedback inputs, and sensor-fault safe actions.
3. Confirm MD02 count/model and final Modbus addresses/framing; provide exact energy-meter manual if it is in the first release.
4. Confirm DWIN serial mode/electrical interface and provide the HMI project/VP map.
5. Confirm SD/RTC/input hardware and reserve actual pins from the board schematic.
6. Confirm whether the initial release includes Firebase, which identity/auth model and hosting service to use, and the allowed remote configuration fields.
7. Approve OTA release hosting, manifest/signature model, maintenance-safe eligibility, canary process, recovery path, and production Secure Boot/flash-encryption policy.
8. Confirm crop range, setpoint limits, compressor manufacturer limits, and commissioning owner.

## 13. Reference documentation

- ESP-IDF version policy and stable-release selection: <https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/versions.html>
- ESP-IDF FreeRTOS dual-core SMP and task affinity: <https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/freertos_idf.html>
- ESP-IDF OTA slots, pending verification, and rollback: <https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/ota.html>
- ESP HTTPS OTA and TLS server verification: <https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/esp_https_ota.html>
- ESP-IDF partition tables: <https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/partition-tables.html>
- ESP-IDF downloadable toolchain: <https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/tools/idf-tools.html>
- PlatformIO ESP-IDF framework configuration: <https://docs.platformio.org/en/latest/frameworks/espidf.html>
- PlatformIO Espressif32 v9.0.0 release (ESP-IDF v6.1.1 and Waveshare board support): <https://github.com/platformio/platform-espressif32/releases/tag/v9.0.0>
- Waveshare ESP32-S3-Relay-6CH documentation: <https://docs.waveshare.com/ESP32-S3-Relay-6CH>
- Firebase Realtime Database REST API (only if Firebase is approved): <https://firebase.google.com/docs/database/rest/start>
