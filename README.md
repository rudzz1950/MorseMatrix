# MorseMatrix — End-to-End Encrypted Morse Code over ESP32 BLE Mesh

[![ESP32](https://img.shields.io/badge/ESP32-WROOM--32E-E7352C?style=flat&logo=espressif&logoColor=white)](https://www.espressif.com/)
[![BLE Mesh](https://img.shields.io/badge/Bluetooth-BLE%205.0%20Mesh-0082FC?style=flat&logo=bluetooth&logoColor=white)](https://www.bluetooth.com/)
[![Encryption](https://img.shields.io/badge/E2EE-Noise__XX__25519__ChaChaPoly__SHA256-16A34A?style=flat)](https://noiseprotocol.org/)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

**MorseMatrix** is a complete, end-to-end hardware and firmware project by **Anirudh Bharadwaj** enabling two pocket-sized **ESP32** handheld devices (**Node A — `ALPHA`** and **Node B — `BRAVO`**) to discover each other automatically over Bluetooth Low Energy and exchange **end-to-end encrypted Morse code**.

Users tap out Morse messages directly on **two tactile front-panel buttons (`DOT` and `DASH`)** and press both buttons together to encrypt and transmit. All traffic is protected with **Noise_XX_25519_ChaChaPoly_SHA256** mutual authentication, forward secrecy, Poly1305 tamper rejection, 1024-packet replay protection, and **256-byte PKCS#7 bucket padding** so passive Bluetooth sniffers see neither the Morse symbols nor message length.

---

## Key Features

- **Two-Button Front-Panel Morse Keyer**:
  - **Left Button (`SW1`, `GPIO32`)**: Tap for **Dot (`.`)** | Hold `1.1 s` for **Backspace**
  - **Right Button (`SW2`, `GPIO33`)**: Tap for **Dash (`-`)** | Hold `1.4 s` for **Silent / Haptic-Only Mode**
  - **Chord (`DOT + DASH` together)**: Encrypt via Noise XX & transmit over BLE
  - Automatic letter commit (`0.7 s` pause) and word separator `/` (`1.7 s` pause) with live decoded preview on the 0.96" OLED
- **Multi-Hop Controlled-Flood BLE Mesh (Scales to N Nodes, up to 7 Hops / 32+ Peers)**:
  - Dual-role NimBLE Central + Peripheral supporting up to 4 outbound links + concurrent inbound peers (`CONFIG_BT_NIMBLE_MAX_CONNECTIONS = 6`) and a 32-peer Noise XX session table (`/peers` and `/peer <NAME>` switching)
  - Blind intermediate relaying (`ALPHA ↔ R1 ↔ {R2,R3} ↔ R4 ↔ BRAVO`): forwards opaque `256`-byte ciphertext with `TTL - 1` decrement (up to 7 hops), randomized relay jitter, split-horizon exclusion, and a 256-entry LRU packet deduplication cache that suppresses cycles/loops without ever decrypting Morse traffic
- **End-to-End Encryption (`Noise_XX_25519_ChaChaPoly_SHA256`)**:
  - Ephemeral + static Curve25519 Diffie-Hellman mutual authentication & forward secrecy
  - ChaCha20-Poly1305 AEAD ciphertext with 1024-packet sliding-window replay defense
  - 6-digit Short Authentication String (SAS) displayed on both OLED screens
  - Every Noise handshake and Morse message frame padded to a fixed `256`-byte stride
- **Complete Custom Hardware for Both Devices (Node A & Node B)**:
  - Custom 2-layer KiCad 8 schematics & routed PCBs (`76.0 × 46.0 × 1.6 mm`) with ESP32-WROOM-32E, RF antenna keep-out zone, USB-C + CP2102N auto-programmer, TP4056 LiPo charger, AP2112K-3.3 LDO, ESD/debounce front buttons, piezo buzzer + coin vibration motor drivers, and WS2812B RGB status LED
  - JLCPCB-ready BOMs (`bom_node_*.csv`), Pick-and-Place CPLs (`cpl_node_*.csv`), and SPICE verification netlists (`circuit_node_*.cir`)
  - Parametric 3D-printable OpenSCAD & STL pocket enclosures (`81.2 × 51.2 × 20.0 mm`) with blind-usable tactile DOT/DASH keycaps

---

## Hardware Visuals

### System Schematic (Node A — ALPHA)
![MorseMatrix Node A Schematic](hardware/node_a/renders/schematic_node_a.png)

### 2-Layer PCB Layout (Node A — Crimson & Node B — Cobalt)
![MorseMatrix Node A PCB](hardware/node_a/renders/pcb_layout_node_a.png)
![MorseMatrix Node B PCB](hardware/node_b/renders/pcb_layout_node_b.png)

### 3D Pocket Enclosures, Exploded Stack & Internal Cutaway
![MorseMatrix 3D Enclosure Showcase](hardware/enclosure/renders/morsematrix_3d_enclosure_showcase.png)

---

## Repository Structure

```text
MorseMatrix/
├── LICENSE                                  # MIT License (Copyright (c) 2023 Anirudh Bharadwaj)
├── README.md                                # Project overview & quickstart
├── PROJECT_ARCHITECTURE.md                  # Detailed protocol, electrical & mechanical guide
├── firmware/                                # ESP32 PlatformIO/Arduino E2EE BLE Mesh firmware
│   ├── platformio.ini                       # Targets: [env:node_a_alpha] & [env:node_b_bravo]
│   ├── include/                             # board_config.h, morse_codec.h, mesh_packet.h, noise_xx.h, ble_mesh.h
│   └── src/                                 # main.cpp + protocol, crypto & NimBLE implementations
├── hardware/
│   ├── node_a/                              # Device 1 (ALPHA): KiCad 8 sch/pcb/pro, BOM, CPL, SPICE, renders
│   ├── node_b/                              # Device 2 (BRAVO): KiCad 8 sch/pcb/pro, BOM, CPL, SPICE, renders
│   ├── enclosure/                           # Parametric OpenSCAD + 6x 3D-printable STL shells & keycaps
│   └── scripts/                             # Reproducible hardware & 3D enclosure generators
└── tests/
    └── test_e2ee_morse_protocol.py          # End-to-end cryptographic, protocol & hardware audit suite
```

---

## Quickstart: Flash & Verify

### 1. Flash Both ESP32 Devices (PlatformIO)
```bash
cd firmware
# Device 1 (Node A — ALPHA, 780 Hz sidetone)
pio run -e node_a_alpha -t upload

# Device 2 (Node B — BRAVO, 660 Hz sidetone)
pio run -e node_b_bravo -t upload

# Optional Device 3 (Node C — Blind Multi-Hop Mesh Repeater)
pio run -e node_c_relay -t upload
```

### 2. Run the End-to-End Verification Suite
```bash
python tests/test_e2ee_morse_protocol.py
```

### 3. Manufacture PCBs & 3D-Print Enclosures
- Open `hardware/node_a/MorseMatrix_NODEA.kicad_pcb` and `hardware/node_b/MorseMatrix_NODEB.kicad_pcb` in KiCad 8, export Gerbers, and submit with `bom_node_*.csv` and `cpl_node_*.csv`.
- Print `hardware/enclosure/node_{a,b}_{bottom,top,keycaps}.stl` at `0.2 mm` layer height (PLA/PETG) and install 4× M2.5×4 mm heat-set brass inserts + 4× M2.5×12 mm screws per unit.

For full GPIO pinouts, electrical verification margins, and protocol frame diagrams, see [PROJECT_ARCHITECTURE.md](PROJECT_ARCHITECTURE.md).

---

## License

This project is licensed under the **MIT License** — see the [LICENSE](LICENSE) file for full details.

**Author:** Anirudh Bharadwaj (`anirudh21india@gmail.com`)
