# DWIN T5L (DGUS II) Read-Only Display Protocol (ESP32-S3 -> DWIN)

## Hardware & Architecture Overview
- **Display Model:** DWIN T5L DGUS II (800×480)
- **Protocol map:** Output-only VP writes; numeric values are whole-number `uint16_t` values
- **Physical link:** Not verified; the transport settings below are not approved for firmware use
- **Mode:** Output-only telemetry (no touch inputs active in this phase). The ESP32-S3 pushes live Humidity, Temperature, and Status Text to DWIN Variable Pointers (VPs) using command `0x82`.
- **Serial Frame Header:** `0x5A 0xA5` (Big-Endian byte order for all 16-bit addresses and values).

The system plan identifies this DWIN model's UART2 as RS232 by default and UART5 as RS485 only after HMI OS configuration. The Waveshare board's onboard RS485 UART is reserved for the MD02 sensor bus. Do not connect the HMI to that shared bus or enable a physical DWIN UART until a separate UART/pin assignment, transceiver/electrical levels, baud rate, and HMI configuration are confirmed.

---

## Output Display Fields (ESP32-S3 -> DWIN)

| Field Name | DGUS Widget Type | VP Address (Hex) | Data Type / Length | TX Frame Format (Hex) | Example TX Frame & Result |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Humidity** | Data Variable Display (`Font ID = 0`) | `0x2000` | `uint16_t` (2 bytes, Big-Endian) | `5A A5 05 82 20 00 [VAL_H] [VAL_L]` | `5A A5 05 82 20 00 00 37` -> Displays `55` |
| **Temperature** | Data Variable Display (`Font ID = 0`) | `0x2002` | `uint16_t` (2 bytes, Big-Endian) | `5A A5 05 82 20 02 [VAL_H] [VAL_L]` | `5A A5 05 82 20 02 00 1A` -> Displays `26` |
| **Status / Test Text** | Text Display (`Font0 ID = 0`, `Encoding = 0x02`) | `0x3000` | ASCII String (max 16 bytes + `0xFF 0xFF` terminator) | `5A A5 [LEN] 82 30 00 [ASCII...] FF FF` | `5A A5 09 82 30 00 54 45 53 54 FF FF` -> Displays `"TEST"` |

---

## Code Generation Rules
1. **Numeric TX Packet (`0x2000`, `0x2002` — 8 Bytes Fixed):**
   - `byte[0] = 0x5A` (Header high)
   - `byte[1] = 0xA5` (Header low)
   - `byte[2] = 0x05` (Payload length: 1 cmd byte + 2 VP bytes + 2 value bytes)
   - `byte[3] = 0x82` (Write VP command)
   - `byte[4] = (vp >> 8) & 0xFF`
   - `byte[5] = vp & 0xFF`
   - `byte[6] = (value >> 8) & 0xFF`
   - `byte[7] = value & 0xFF`
2. **Text TX Packet (`0x3000` — Variable Length):**
   - Append `0xFF, 0xFF` immediately after the ASCII string bytes to clear trailing characters from any previous longer string.
   - `byte[2]` (`LEN`) = `3 + stringLength + 2` (1 cmd byte + 2 VP bytes + ASCII bytes + 2 terminator bytes).
3. **RS485 Direction Control:**
   - If manual `DE/RE` GPIO control is used, set `DE/RE` HIGH before writing, call `Serial.flush()` to wait for transmission completion, then pull `DE/RE` LOW.
