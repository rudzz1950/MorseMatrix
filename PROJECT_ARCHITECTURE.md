# MorseMatrix — End-to-End System Architecture & Hardware Guide

> **License:** MIT License — Copyright (c) 2023 Anirudh Bharadwaj (see [LICENSE](LICENSE))

**MorseMatrix** connects two pocket-sized **ESP32-WROOM-32E** handheld transceivers (**Node A — `ALPHA`** and **Node B — `BRAVO`**) over Bluetooth Low Energy using a custom dual-role BLE mesh transport and **Noise_XX_25519_ChaChaPoly_SHA256** end-to-end encryption for Morse code communication.

---

## 1. End-to-End Encrypted Protocol Architecture

```text
+-----------------------------+                         +-----------------------------+
|     NODE-A ("ALPHA")        |                         |     NODE-B ("BRAVO")        |
|  ESP32-WROOM-32E + OLED     |                         |  ESP32-WROOM-32E + OLED     |
|  [DOT .] [DASH -] Front Keys|                         |  [DOT .] [DASH -] Front Keys|
+-------------+---------------+                         +---------------+-------------+
              | 1. Tap DOT/DASH -> Chord (BOTH) to send                 ^
              v                                                         | 6. OLED + Buzzer/Haptic
+-----------------------------+                                         |    Morse Playback
| MorseMatrix TLV (Type 0x30) |                                         |
|  msgID | Morse | Text | WPM |                                         |
+-------------+---------------+                                         |
              | 2. Noise_XX_25519_ChaChaPoly_SHA256                     |
              |    + 4B BE Nonce + 16B Poly1305 Tag                     |
              v                                                         |
+-----------------------------+      BLE 5.0 GATT       +---------------+-------------+
| Binary Mesh Frame v1        |  Service: 6E400001-...  | Binary Mesh Frame v1        |
| + PKCS#7 256B Bucket Pad    +========================>+ Unpad -> 1024-Win Replay    |
| (Opaque 256B Ciphertext)    |  Char:    6E400002-...  | -> ChaChaPoly Decrypt       |
+-----------------------------+                         +-----------------------------+
```

### Security Properties
1. **Mutual Authentication & Forward Secrecy (`Noise_XX_25519_ChaChaPoly_SHA256`)**: Every link runs a 3-flight Curve25519 ephemeral + static Diffie-Hellman handshake (`-> e`, `<- e, ee, s, es`, `-> s, se`). Past sessions stay unreadable even if long-term static keys are later exposed.
2. **Encrypted Type Tagging (`0x30` Morse / `0x31` Ack)**: Payload type bytes sit *inside* the authenticated ciphertext, hiding payload semantics from passive radio observers.
3. **256-Byte Traffic-Analysis Padding**: Noise handshake and encrypted Morse packets are PKCS#7-padded to a 256-byte stride so short and long Morse messages produce identical on-air packet lengths.
4. **Tamper & Replay Defense**: 16-byte Poly1305 AEAD tags reject any flipped bit, and a 1024-packet sliding-window bitmap drops replayed frames while supporting out-of-order delivery.
5. **Scalable Multi-Hop Blind Relaying (N-Node Mesh, up to 7 Hops / 32 Peers)**: Every ESP32 node runs dual-role NimBLE Central + Peripheral (`MAX_OUTBOUND_LINKS = 4`, `CONFIG_BT_NIMBLE_MAX_CONNECTIONS = 6`) with a 256-entry LRU seen-packet cache (TTL-excluded SHA-256 digest), `TTL - 1` decrement (`origin TTL = 7`), `15–65 ms` collision-avoidance jitter, and split-horizon link exclusion. Supports arbitrary N-node chains and looping diamond topologies (`ALPHA ↔ R1 ↔ {R2,R3} ↔ R4 ↔ BRAVO`) with zero broadcast storms and zero plaintext exposure to relays.

---

## 2. Two-Button Front-Panel Controls

| Action | Front Panel Input | Behavior |
|---|---|---|
| **Dot (`.`)** | Tap **Left Button** (`SW1`, `GPIO32`) | Appends `.` + short sidetone/haptic pulse |
| **Dash (`-`)** | Tap **Right Button** (`SW2`, `GPIO33`) | Appends `-` + 3× sidetone/haptic pulse |
| **Next Letter** | Pause `0.7 s` | Auto-commits letter & updates OLED decoded preview |
| **Word Space** | Pause `1.7 s` | Inserts `/` word separator |
| **Encrypt & Send** | **Press BOTH (`DOT + DASH`) together** | Encrypts via Noise XX, sends 256B BLE packet, waits for encrypted ACK |
| **Backspace** | Hold **Left (`DOT`)** `1.1 s` | Deletes last symbol or letter |
| **Silent / Haptic Mode** | Hold **Right (`DASH`)** `1.4 s` | Mutes piezo speaker (coin vibration motor only) |

---

## 3. ESP32 GPIO Pinout & Analog Verification

| Signal | ESP32 Pin | Circuit Details |
|---|---|---|
| `BTN_DOT` | `GPIO 32` | Active-LOW tactile switch, 10kΩ pull-up, 100nF RC debounce ($\tau = 1\text{ ms}$), TVS ESD |
| `BTN_DASH` | `GPIO 33` | Active-LOW tactile switch, 10kΩ pull-up, 100nF RC debounce ($\tau = 1\text{ ms}$), TVS ESD |
| `I2C_SDA` / `I2C_SCL` | `GPIO 21` / `GPIO 22` | 0.96" SSD1306 OLED (`0x3C`), 4.7kΩ pull-ups ($t_r \approx 159.3\text{ ns} < 300\text{ ns}$ 400 kHz limit) |
| `BUZZER_PWM` | `GPIO 25` | 1kΩ → `MMBT2222A` NPN low-side driver → MLT-8530 piezo buzzer + `1N4148W` clamp |
| `HAPTIC_DRV` | `GPIO 26` | 1kΩ → `MMBT2222A` NPN low-side driver → 10mm coin motor + `1N5819WS` Schottky flyback |
| `LED_DIN` | `GPIO 27` | 330Ω series resistor → `WS2812B-2020` RGB status LED |
| `VBAT_ADC` | `GPIO 34` | `ADC1_CH6` (BLE-safe) via 100kΩ/100kΩ divider + 100nF cap (`1.65–2.10 V`) |

### Electrical Verification Summary (`hardware/hardware_verification_report.json`)
- **3.3 V LDO (`AP2112K-3.3`, 600 mA)**: `2.86×` current margin over 210 mA BLE TX bursts; `34.0 °C` peak temperature rise.
- **NPN Drivers (`MMBT2222A`)**: `2.6 mA` base drive → `104 mA` forced-saturation sink capability (comfortably drives 75 mA haptic motor and 40 mA buzzer).
- **Battery Runtime**: `~18.2 hours` active operation on a 3.7 V `1000 mAh` 1S LiPo (`TP4056` 500 mA USB-C charging).
- **Unit Cost**: `~$16.01` per complete device (`$10.71` BOM + `$1.80` 2-layer PCB + `$3.50` LiPo cell).
