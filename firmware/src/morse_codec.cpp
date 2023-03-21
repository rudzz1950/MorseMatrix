// SPDX-License-Identifier: MIT
// Copyright (c) 2023 Anirudh Bharadwaj — MorseMatrix

#include "morse_codec.h"
#include "board_config.h"

namespace MorseMatrix {

static const MorseEntry MORSE_TABLE[] = {
    {'A', ".-"},     {'B', "-..."},   {'C', "-.-."},   {'D', "-.."},
    {'E', "."},      {'F', "..-."},   {'G', "--."},    {'H', "...."},
    {'I', ".."},     {'J', ".---"},   {'K', "-.-"},    {'L', ".-.."},
    {'M', "--"},     {'N', "-."},     {'O', "---"},    {'P', ".--."},
    {'Q', "--.-"},   {'R', ".-."},    {'S', "..."},    {'T', "-"},
    {'U', "..-"},    {'V', "...-"},   {'W', ".--"},    {'X', "-..-"},
    {'Y', "-.--"},   {'Z', "--.."},
    {'0', "-----"},  {'1', ".----"},  {'2', "..---"},  {'3', "...--"},
    {'4', "....-"},  {'5', "....."},  {'6', "-...."},  {'7', "--..."},
    {'8', "---.."},  {'9', "----."},
    {'.', ".-.-.-"}, {',', "--..--"}, {'?', "..--.."}, {'\'', ".----."},
    {'!', "-.-.--"}, {'/', "-..-."},  {'(', "-.--."},  {')', "-.--.-"},
    {'&', ".-..."},  {':', "---..."}, {';', "-.-.-."}, {'=', "-...-"},
    {'+', ".-.-."},  {'-', "-....-"}, {'_', "..--.-"}, {'"', ".-..-."},
    {'@', ".--.-."}
};

static constexpr size_t MORSE_TABLE_LEN = sizeof(MORSE_TABLE) / sizeof(MORSE_TABLE[0]);

static const char* lookupMorse(char c) {
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    for (size_t i = 0; i < MORSE_TABLE_LEN; ++i) {
        if (MORSE_TABLE[i].character == c) return MORSE_TABLE[i].code;
    }
    return nullptr;
}

char decodeSymbol(const String& symbol) {
    if (symbol == "/") return ' ';
    for (size_t i = 0; i < MORSE_TABLE_LEN; ++i) {
        if (symbol == MORSE_TABLE[i].code) return MORSE_TABLE[i].character;
    }
    return '?';
}

String textToMorse(const String& text) {
    String out;
    bool prevSpace = true;
    for (size_t i = 0; i < text.length(); ++i) {
        char c = text[i];
        if (c == ' ') {
            if (!prevSpace && out.length() > 0) {
                out += " / ";
                prevSpace = true;
            }
            continue;
        }
        const char* code = lookupMorse(c);
        if (code != nullptr) {
            if (!prevSpace && out.length() > 0) out += ' ';
            out += code;
            prevSpace = false;
        }
    }
    out.trim();
    return out;
}

String morseToText(const String& morse) {
    String out;
    String token;
    for (size_t i = 0; i <= morse.length(); ++i) {
        char c = (i < morse.length()) ? morse[i] : ' ';
        if (c == ' ' || c == '\t' || c == '\n') {
            if (token.length() > 0) {
                out += decodeSymbol(token);
                token = "";
            }
        } else {
            token += c;
        }
    }
    return out;
}

void TwoButtonMorseInput::begin(uint8_t pinDot, uint8_t pinDash) {
    _pinDot = pinDot;
    _pinDash = pinDash;
    pinMode(_pinDot, INPUT_PULLUP);
    pinMode(_pinDash, INPUT_PULLUP);
}

void TwoButtonMorseInput::commitCurrentSymbol() {
    if (_currentSymbol.length() == 0) return;
    if (_morseBuffer.length() > 0 && !_morseBuffer.endsWith(" ")) {
        _morseBuffer += ' ';
    }
    _morseBuffer += _currentSymbol;
    _currentSymbol = "";
    _wordSpaceInserted = false;
}

void TwoButtonMorseInput::handleBackspace() {
    if (_currentSymbol.length() > 0) {
        _currentSymbol.remove(_currentSymbol.length() - 1);
        return;
    }
    _morseBuffer.trim();
    if (_morseBuffer.length() == 0) return;
    int lastSpace = _morseBuffer.lastIndexOf(' ');
    if (lastSpace < 0) {
        _morseBuffer = "";
    } else {
        _morseBuffer.remove(lastSpace);
        _morseBuffer.trim();
    }
}

String TwoButtonMorseInput::previewDecodedText() const {
    String combined = _morseBuffer;
    if (_currentSymbol.length() > 0) {
        if (combined.length() > 0 && !combined.endsWith(" ")) combined += ' ';
        combined += _currentSymbol;
    }
    return morseToText(combined);
}

String TwoButtonMorseInput::consumeMessage() {
    commitCurrentSymbol();
    String msg = _morseBuffer;
    msg.trim();
    while (msg.endsWith("/")) {
        msg.remove(msg.length() - 1);
        msg.trim();
    }
    clear();
    return msg;
}

void TwoButtonMorseInput::clear() {
    _currentSymbol = "";
    _morseBuffer = "";
    _wordSpaceInserted = false;
}

KeyEvent TwoButtonMorseInput::update(uint32_t nowMs) {
    bool dotRaw  = (digitalRead(_pinDot) == LOW);
    bool dashRaw = (digitalRead(_pinDash) == LOW);

    if (dotRaw != _dotLastRaw) {
        _dotDebounceMs = nowMs;
        _dotLastRaw = dotRaw;
    }
    if (dashRaw != _dashLastRaw) {
        _dashDebounceMs = nowMs;
        _dashLastRaw = dashRaw;
    }

    bool prevDot = _dotStable;
    bool prevDash = _dashStable;
    if ((nowMs - _dotDebounceMs) >= BTN_DEBOUNCE_MS) _dotStable = dotRaw;
    if ((nowMs - _dashDebounceMs) >= BTN_DEBOUNCE_MS) _dashStable = dashRaw;

    if (_dotStable && !prevDot) {
        _dotPressStartMs = nowMs;
        _dotLongHandled = false;
    }
    if (_dashStable && !prevDash) {
        _dashPressStartMs = nowMs;
        _dashLongHandled = false;
    }

    // Simultaneous DOT + DASH chord triggers Encrypt & Send
    if (_dotStable && _dashStable) {
        if (!_chordConsumed &&
            (nowMs - _dotPressStartMs) <= CHORD_WINDOW_MS + 200 &&
            (nowMs - _dashPressStartMs) <= CHORD_WINDOW_MS + 200) {
            _chordConsumed = true;
            _dotLongHandled = true;
            _dashLongHandled = true;
            if (hasPendingMessage()) {
                return KeyEvent::SendTriggered;
            }
        }
        return KeyEvent::None;
    }

    if (!_dotStable && !_dashStable) {
        _chordConsumed = false;
    }

    if (_dotStable && !_dashStable && !_dotLongHandled && (nowMs - _dotPressStartMs) >= LONG_PRESS_BKSP_MS) {
        _dotLongHandled = true;
        handleBackspace();
        _lastActivityMs = nowMs;
        return KeyEvent::Backspace;
    }
    if (_dashStable && !_dotStable && !_dashLongHandled && (nowMs - _dashPressStartMs) >= LONG_PRESS_MUTE_MS) {
        _dashLongHandled = true;
        return KeyEvent::ToggleSilentMode;
    }

    if (!(_dotStable) && prevDot && !_dotLongHandled && !_chordConsumed) {
        if (_currentSymbol.length() < 8) _currentSymbol += '.';
        _lastActivityMs = nowMs;
        _wordSpaceInserted = false;
        return KeyEvent::DotAdded;
    }
    if (!(_dashStable) && prevDash && !_dashLongHandled && !_chordConsumed) {
        if (_currentSymbol.length() < 8) _currentSymbol += '-';
        _lastActivityMs = nowMs;
        _wordSpaceInserted = false;
        return KeyEvent::DashAdded;
    }

    if (!_dotStable && !_dashStable && _lastActivityMs > 0) {
        uint32_t idle = nowMs - _lastActivityMs;
        if (_currentSymbol.length() > 0 && idle >= CHAR_COMMIT_GAP_MS) {
            commitCurrentSymbol();
            return KeyEvent::LetterCommitted;
        }
        if (_currentSymbol.length() == 0 && _morseBuffer.length() > 0 && !_wordSpaceInserted && idle >= WORD_SPACE_GAP_MS) {
            if (!_morseBuffer.endsWith("/")) {
                _morseBuffer += " / ";
            }
            _wordSpaceInserted = true;
            return KeyEvent::WordSpaceAdded;
        }
    }

    return KeyEvent::None;
}

} // namespace MorseMatrix
