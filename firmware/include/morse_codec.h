// SPDX-License-Identifier: MIT
// Copyright (c) 2023 Anirudh Bharadwaj — MorseMatrix

#pragma once

#include <Arduino.h>
#include <stdint.h>

namespace MorseMatrix {

struct MorseEntry {
    char character;
    const char* code;
};

/// Encode uppercase/lowercase ASCII text to International Morse (" " between letters, " / " between words).
String textToMorse(const String& text);

/// Decode International Morse string back to uppercase ASCII text.
String morseToText(const String& morse);

/// Decode a single Morse character token (e.g. ".-" -> 'A', returns '?' if unknown).
char decodeSymbol(const String& symbol);

/// Events emitted by the 2-button front-panel Morse input state machine.
enum class KeyEvent : uint8_t {
    None = 0,
    DotAdded,
    DashAdded,
    LetterCommitted,
    WordSpaceAdded,
    Backspace,
    ToggleSilentMode,
    SendTriggered
};

/// Two-button debounced Morse composer (Front-left = DOT, Front-right = DASH, Chord = SEND).
class TwoButtonMorseInput {
public:
    void begin(uint8_t pinDot, uint8_t pinDash);
    KeyEvent update(uint32_t nowMs);

    const String& currentLetterMorse() const { return _currentSymbol; }
    const String& fullMorseBuffer() const { return _morseBuffer; }
    String previewDecodedText() const;

    bool hasPendingMessage() const { return _morseBuffer.length() > 0 || _currentSymbol.length() > 0; }

    /// Flushes any in-progress letter and returns the complete Morse string, then clears buffers.
    String consumeMessage();
    void clear();

private:
    uint8_t _pinDot = 32;
    uint8_t _pinDash = 33;

    bool _dotStable = false;
    bool _dashStable = false;
    bool _dotLastRaw = false;
    bool _dashLastRaw = false;
    uint32_t _dotDebounceMs = 0;
    uint32_t _dashDebounceMs = 0;

    uint32_t _dotPressStartMs = 0;
    uint32_t _dashPressStartMs = 0;
    bool _dotLongHandled = false;
    bool _dashLongHandled = false;
    bool _chordConsumed = false;

    uint32_t _lastActivityMs = 0;
    bool _wordSpaceInserted = false;

    String _currentSymbol;
    String _morseBuffer;

    void commitCurrentSymbol();
    void handleBackspace();
};

} // namespace MorseMatrix
