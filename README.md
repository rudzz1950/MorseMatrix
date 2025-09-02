# Morse Code Encoder/Decoder with LCD Display

[![Arduino](https://img.shields.io/badge/Arduino-Compatible-00979D?style=flat&logo=arduino&logoColor=white)](https://www.arduino.cc/)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](https://opensource.org/licenses/MIT)

A versatile Arduino project that converts text to Morse code and vice versa, featuring an LCD display and audio output. This project supports letters, numbers, and special characters, with additional features like ROT-13 encoding and interactive modes.

## Table of Contents
- [Features](#features)
- [Hardware Requirements](#hardware-requirements)
- [Circuit Diagram](#circuit-diagram)
- [Installation](#installation)
- [Usage](#usage)
- [Troubleshooting](#troubleshooting)
- [License](#license)

## Features

- **Text to Morse Code Conversion**: Converts any text input to Morse code
- **Morse to Text Decoding**: Decodes Morse code back to text
- **Audio Output**: Plays Morse code through a speaker
- **ROT-13 Encoding**: Includes ROT-13 text transformation
- **LCD Display**: Shows both Morse code and ROT-13 output
- **Serial Monitor Interface**: For easy input/output
- **Auto-scrolling**: For messages longer than the display width
- **Special Character Support**: Handles common punctuation and symbols

## Hardware Requirements

- Arduino board (Uno, Nano, or similar)
- 16x2 LCD display (with or without I2C)
- Speaker or buzzer (8Ω, 0.5W)
- Jumper wires
- Breadboard
- 10KΩ potentiometer (for LCD contrast adjustment)
- 220Ω resistor (for speaker)

## Circuit Diagram

![Morse Code Circuit Diagram](circuit_diagram.png)

### Connections

#### LCD Display (16x2)
| LCD Pin | Arduino Pin |
|---------|-------------|
| VSS     | GND         |
| VDD     | 5V          |
| V0      | Potentiometer center pin |
| RS      | 12          |
| RW      | GND         |
| EN      | 11          |
| D4      | 2           |
| D5      | 3           |
| D6      | 4           |
| D7      | 5           |
| A       | 5V          |
| K       | GND         |

#### Speaker
- Positive terminal → 220Ω resistor → Digital Pin 6
- Negative terminal → GND

#### Potentiometer
- Left pin → 5V
- Right pin → GND
- Center pin → LCD V0

## Installation

1. Connect all components as per the wiring diagram
2. Open the `Morse.ino` file in Arduino IDE
3. Select the correct board and port from the Tools menu
4. Upload the sketch to your Arduino

## Usage

1. Open the Serial Monitor (Ctrl+Shift+M or Tools > Serial Monitor)
2. Ensure the baud rate is set to 9600
3. Type your message and press Enter
4. The message will be:
   - Displayed in Morse code on the top line of the LCD
   - Shown in ROT-13 on the bottom line
   - Played as audio through the speaker
   - Printed to the Serial Monitor with input and decoded output

## Morse Code Timing

- Dot: 1 unit (200ms by default)
- Dash: 3 units
- Space between elements: 1 unit
- Space between characters: 3 units
- Space between words: 7 units

## Supported Characters

- **Letters**: A-Z (case insensitive)
- **Numbers**: 0-9
- **Special Characters**: Space, ., , ? / @ : ; ( ) & = + _ " ' !

## Customization

You can adjust the following constants in the code:

- `dotLength`: Duration of a dot in milliseconds (default: 200ms)
- `speakerPin`: Pin connected to the speaker (default: 6)
- `scrollDelay`: Time between display scrolls (default: 500ms)

## Troubleshooting

- **No Display**: Check contrast adjustment and connections
- **No Sound**: Verify speaker connections and try a different pin
- **Garbled Text**: Ensure baud rate is set to 9600 in Serial Monitor

## Future Enhancements

- Menu system for different operations
- Practice mode with random words
- Adjustable speed control
- Message storage using EEPROM
- Battery level indicator
- LCD brightness control

## License

This project is open source and available under the MIT License.

## Author

Anirudh Bharadwaj
anirudh21india@gmail.com
