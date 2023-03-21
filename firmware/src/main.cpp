// SPDX-License-Identifier: MIT
// Copyright (c) 2023 Anirudh Bharadwaj — MorseMatrix
//
// MorseMatrix ESP32 Handheld Transceiver — Node A ("ALPHA") & Node B ("BRAVO")
// End-to-End Encrypted Morse Code over BLE Mesh (Noise_XX_25519_ChaChaPoly_SHA256)
//
// Front Panel UX:
//   - Button 1 (Left,  GPIO 32): DOT  (.) | Hold 1.1s = Backspace
//   - Button 2 (Right, GPIO 33): DASH (-) | Hold 1.4s = Silent/Haptic Mode
//   - Press BOTH Buttons (DOT + DASH): Encrypt via Noise XX & Send over BLE!

#include <Arduino.h>
#include <Wire.h>
#include <Preferences.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_NeoPixel.h>

#include "board_config.h"
#include "morse_codec.h"
#include "noise_xx.h"
#include "mesh_packet.h"
#include "ble_mesh.h"

using namespace MorseMatrix;

#ifndef MORSEMATRIX_RELAY_ONLY
#define MORSEMATRIX_RELAY_ONLY 0
#endif

static Adafruit_SSD1306 display(OLED_WIDTH, OLED_HEIGHT, &Wire, -1);
static Adafruit_NeoPixel statusLed(1, PIN_NEOPIXEL, NEO_GRB + NEO_KHZ800);
static TwoButtonMorseInput morseInput;
static BleMeshNode bleNode;
static Preferences prefs;

static bool     g_silentMode = false;
static String   g_lastRxSender = "";
static String   g_lastRxText = "Waiting for peer...";
static String   g_lastRxMorse = "";
static bool     g_lastTxAcked = false;
static uint8_t  g_pendingMsgId[8] = {0};
static uint32_t g_lastUiDrawMs = 0;

static String   g_playQueue = "";
static size_t   g_playIndex = 0;
static bool     g_playToneOn = false;
static uint32_t g_playNextMs = 0;
static uint32_t g_playUnitMs = DOT_UNIT_MS;

static void setStatusColor(uint8_t r, uint8_t g, uint8_t b) {
    statusLed.setPixelColor(0, statusLed.Color(r, g, b));
    statusLed.show();
}

static void pulseFeedback(uint32_t ms, uint16_t freqHz = MORSEMATRIX_SIDETONE_HZ) {
    digitalWrite(PIN_HAPTIC, HIGH);
    if (!g_silentMode) tone(PIN_BUZZER, freqHz, ms);
    delay(ms);
    digitalWrite(PIN_HAPTIC, LOW);
}

static void startMorsePlayback(const String& morse, uint8_t wpm) {
    g_playQueue = morse;
    g_playIndex = 0;
    g_playToneOn = false;
    g_playUnitMs = 1200 / max<uint8_t>(5, min<uint8_t>(40, wpm));
    g_playNextMs = millis();
}

static void updateMorsePlayback(uint32_t now) {
    if (g_playIndex >= g_playQueue.length() || now < g_playNextMs) return;

    if (g_playToneOn) {
        noTone(PIN_BUZZER);
        digitalWrite(PIN_HAPTIC, LOW);
        g_playToneOn = false;
        g_playNextMs = now + g_playUnitMs;
        g_playIndex++;
        return;
    }

    char c = g_playQueue[g_playIndex];
    if (c == '.') {
        if (!g_silentMode) tone(PIN_BUZZER, MORSEMATRIX_SIDETONE_HZ);
        digitalWrite(PIN_HAPTIC, HIGH);
        g_playToneOn = true;
        g_playNextMs = now + g_playUnitMs;
    } else if (c == '-') {
        if (!g_silentMode) tone(PIN_BUZZER, MORSEMATRIX_SIDETONE_HZ);
        digitalWrite(PIN_HAPTIC, HIGH);
        g_playToneOn = true;
        g_playNextMs = now + g_playUnitMs * 3;
    } else if (c == '/') {
        g_playNextMs = now + g_playUnitMs * 5;
        g_playIndex++;
    } else {
        g_playNextMs = now + g_playUnitMs * 2;
        g_playIndex++;
    }
}

static uint8_t readBatteryPercent() {
    uint32_t mv = analogReadMilliVolts(PIN_VBAT_ADC) * 2;
    if (mv <= 3300) return 0;
    if (mv >= 4200) return 100;
    return static_cast<uint8_t>((mv - 3300) * 100 / 900);
}

static void loadOrCreateStaticKey(X25519KeyPair& kp) {
    prefs.begin("morsematrix", false);
    if (prefs.getBytesLength("s_priv") == 32 && prefs.getBytesLength("s_pub") == 32) {
        prefs.getBytes("s_priv", kp.priv, 32);
        prefs.getBytes("s_pub", kp.pub, 32);
    } else {
        generateX25519KeyPair(kp);
        prefs.putBytes("s_priv", kp.priv, 32);
        prefs.putBytes("s_pub", kp.pub, 32);
    }
    prefs.end();
}

static void updateLedForStatus() {
    switch (bleNode.status()) {
        case LinkStatus::Scanning:        setStatusColor(0, 0, 28);   break;
        case LinkStatus::ConnectedRaw:    setStatusColor(24, 16, 0);  break;
        case LinkStatus::Handshaking:     setStatusColor(36, 20, 0);  break;
        case LinkStatus::EncryptedLocked: setStatusColor(0, 28, 8);   break;
        case LinkStatus::AuthError:       setStatusColor(40, 0, 0);   break;
    }
}

static void renderOLED() {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);

    display.setCursor(0, 0);
    display.print(MORSEMATRIX_NODE_NAME);
    display.print(" ");
    switch (bleNode.status()) {
        case LinkStatus::Scanning:        display.print("[SCAN]"); break;
        case LinkStatus::ConnectedRaw:    display.print("[LINK]"); break;
        case LinkStatus::Handshaking:     display.print("[NOISE]"); break;
        case LinkStatus::EncryptedLocked: display.print("[E2EE]"); break;
        case LinkStatus::AuthError:       display.print("[ERR!]"); break;
    }
    display.setCursor(98, 0);
    display.printf("%3u%%", readBatteryPercent());
    display.drawFastHLine(0, 10, 128, SSD1306_WHITE);

    if (morseInput.hasPendingMessage()) {
        display.setCursor(0, 14);
        display.print("TX: ");
        display.println(morseInput.previewDecodedText());
        display.setCursor(0, 28);
        String raw = morseInput.fullMorseBuffer();
        if (morseInput.currentLetterMorse().length() > 0) {
            if (raw.length() > 0) raw += " ";
            raw += "[" + morseInput.currentLetterMorse() + "]";
        }
        if (raw.length() > 21) raw = raw.substring(raw.length() - 21);
        display.println(raw);
    } else {
        display.setCursor(0, 14);
        if (g_lastRxSender.length() > 0) {
            display.printf("RX %s: ", g_lastRxSender.c_str());
        } else if (bleNode.status() == LinkStatus::EncryptedLocked) {
            display.printf("SAS %06lu ", static_cast<unsigned long>(bleNode.sessionSAS()));
        }
        display.println(g_lastRxText);
        if (g_lastRxMorse.length() > 0) {
            display.setCursor(0, 32);
            display.println(g_lastRxMorse.substring(0, 21));
        }
    }

    // Bottom button legend bar (includes mesh hop / relay counters)
    display.drawFastHLine(0, 52, 128, SSD1306_WHITE);
    display.setCursor(0, 55);
#if MORSEMATRIX_RELAY_ONLY
    display.printf("L:%u P:%u RLY:%lu",
                   static_cast<unsigned>(bleNode.connectedLinkCount()),
                   static_cast<unsigned>(bleNode.knownPeerCount()),
                   static_cast<unsigned long>(bleNode.relayedPacketCount()));
#else
    display.printf("%s H:%u ACK:%s",
                   g_silentMode ? "MUTE" : "TONE",
                   static_cast<unsigned>(bleNode.activePeerHops()),
                   g_lastTxAcked ? "OK" : "--");
#endif
    display.display();
}

static void handleSerialInput() {
    if (!Serial.available()) return;
    String line = Serial.readStringUntil('\n');
    line.trim();
    if (line.length() == 0) return;

    if (line.equalsIgnoreCase("/peers")) {
        bleNode.listPeersToSerial();
        return;
    }
    if (line.startsWith("/peer ")) {
        String target = line.substring(6);
        target.trim();
        if (!bleNode.selectPeerByName(target)) {
            Serial.printf("[WARN] Peer '%s' not found in mesh table\n", target.c_str());
        }
        renderOLED();
        return;
    }

    String morse = textToMorse(line);
    uint8_t flags = MORSE_FLAG_HAPTIC | (g_silentMode ? MORSE_FLAG_SILENT : 0);
    if (bleNode.sendEncryptedMorse(morse, DEFAULT_WPM, flags, g_pendingMsgId)) {
        g_lastTxAcked = false;
        setStatusColor(0, 28, 36);
        pulseFeedback(45, 980);
    } else {
        Serial.println("[WARN] Waiting for Noise XX E2EE lock with peer");
    }
}

void setup() {
    Serial.begin(115200);
    delay(200);

    pinMode(PIN_BUZZER, OUTPUT);
    pinMode(PIN_HAPTIC, OUTPUT);
    digitalWrite(PIN_HAPTIC, LOW);
    analogReadResolution(12);

    Wire.begin(PIN_OLED_SDA, PIN_OLED_SCL);
    display.begin(SSD1306_SWITCHCAPVCC, OLED_I2C_ADDR);
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(8, 18);
    display.println("MORSEMATRIX E2EE");
    display.setCursor(8, 32);
    display.printf("NODE: %s (NoiseXX)", MORSEMATRIX_NODE_NAME);
    display.display();

    statusLed.begin();
    statusLed.setBrightness(48);
    setStatusColor(0, 0, 32);

    morseInput.begin(PIN_BTN_DOT, PIN_BTN_DASH);

    X25519KeyPair staticKey;
    loadOrCreateStaticKey(staticKey);

    bleNode.onMorseReceived([](const String& peerName, const MorseMessageData& msg) {
        g_lastRxSender = peerName;
        g_lastRxText   = msg.decodedText;
        g_lastRxMorse  = msg.morseSymbols;
        setStatusColor(36, 0, 36);
        Serial.printf("[RX-E2EE] From %s | Text='%s' | Morse='%s'\n",
                      peerName.c_str(), msg.decodedText.c_str(), msg.morseSymbols.c_str());
        startMorsePlayback(msg.morseSymbols, msg.wpm);
        renderOLED();
    });

    bleNode.onAckReceived([](const uint8_t ackId[8]) {
        if (memcmp(ackId, g_pendingMsgId, 8) == 0) {
            g_lastTxAcked = true;
            Serial.println("[ACK-E2EE] Peer decrypted & confirmed Morse message!");
            pulseFeedback(30, 1200);
            renderOLED();
        }
    });

    bleNode.begin(MORSEMATRIX_NODE_NAME, staticKey, MORSEMATRIX_RELAY_ONLY != 0);
    delay(600);
    renderOLED();
}

void loop() {
    uint32_t now = millis();
    bleNode.loop();
    updateMorsePlayback(now);
    handleSerialInput();

    KeyEvent ev = morseInput.update(now);
    switch (ev) {
        case KeyEvent::DotAdded:
            pulseFeedback(55, MORSEMATRIX_SIDETONE_HZ);
            renderOLED();
            break;
        case KeyEvent::DashAdded:
            pulseFeedback(155, MORSEMATRIX_SIDETONE_HZ);
            renderOLED();
            break;
        case KeyEvent::LetterCommitted:
        case KeyEvent::WordSpaceAdded:
        case KeyEvent::Backspace:
            renderOLED();
            break;
        case KeyEvent::ToggleSilentMode:
            g_silentMode = !g_silentMode;
            pulseFeedback(70, 500);
            renderOLED();
            break;
        case KeyEvent::SendTriggered: {
            String morse = morseInput.consumeMessage();
            if (morse.length() > 0) {
                uint8_t flags = MORSE_FLAG_HAPTIC | (g_silentMode ? MORSE_FLAG_SILENT : 0);
                if (morse == "... --- ...") flags |= MORSE_FLAG_SOS;
                if (bleNode.sendEncryptedMorse(morse, DEFAULT_WPM, flags, g_pendingMsgId)) {
                    g_lastTxAcked = false;
                    setStatusColor(0, 32, 32);
                    pulseFeedback(40, 1050);
                    delay(40);
                    pulseFeedback(40, 1320);
                } else {
                    pulseFeedback(180, 260);
                }
            }
            renderOLED();
            break;
        }
        case KeyEvent::None:
            break;
    }

    if (now - g_lastUiDrawMs >= 500) {
        updateLedForStatus();
        renderOLED();
        g_lastUiDrawMs = now;
    }
}
