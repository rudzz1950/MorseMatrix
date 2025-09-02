#include <LiquidCrystal.h>

// Pin definitions
const int speakerPin = 6;  // Speaker pin for sound output
const int dotLength = 200; // Duration of a dot in milliseconds
const int dashLength = dotLength * 3; // Dash is 3 times longer than dot
const int elementPause = dotLength; // Pause between elements of a character
const int charPause = dotLength * 3; // Pause between characters
const int wordPause = dotLength * 7; // Pause between words

// Morse code lookup tables
const char* morseLetters[] = {
  ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", 
  ".---", "-.-", ".-..", "--", "-.", "---", ".--.", "--.-", ".-.", 
  "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--.."
};

const char* morseNumbers[] = {
  "-----", ".----", "..---", "...--", "....-", ".....", 
  "-....", "--...", "---..", "----.", "-----"
};

// Special characters (space, period, comma, question mark, slash, @, :, ;, (, ), &, =, +, -, _, ", ', !)
const char* specialChars = " .,?/@:;()&=+_\"'!";
const char* morseSpecial[] = {
  "/", ".-.-.-", "--..--", "..--..", "-..-.", ".--.-.", "---...", 
  "-.-.-.", "-.--.", "-.--.-", ".-...", "-...-", ".-.-.", "-....-", "..--.-", 
  ".-..-.", ".----.", "-.-.--"
};

// Variables
String inputText = "";
String rot13Text = "";
String morseText = "";
String decodedText = "";
int displayPos = 0;
unsigned long lastScrollTime = 0;
const int scrollDelay = 500; // Time between scrolls in milliseconds

// LCD setup
const int rs = 12, en = 11, d4 = 2, d5 = 3, d6 = 4, d7 = 5;
LiquidCrystal lcd(rs, en, d4, d5, d6, d7);

// Function prototypes
String textToMorse(String text);
String morseToText(String morse);
String rot13(String input);
void playMorse(String morse);
void playTone(int duration);
void displayText(String line1, String line2);
const int rs = 12, en = 11, d4 = 2, d5 = 3, d6 = 4, d7 = 5;
LiquidCrystal lcd(rs, en, d4, d5, d6, d7);
void setup() {
  Serial.begin(9600);
  lcd.begin(16, 2);
  pinMode(speakerPin, OUTPUT);
  lcd.clear();
  lcd.print("Morse Encoder");
  lcd.setCursor(0, 1);
  lcd.print("Ready...");
  delay(1000);
  lcd.clear();
}

void loop() {
  // Read from serial
  if (Serial.available() > 0) {
    inputText = Serial.readStringUntil('\n');
    inputText.trim();
    
    if (inputText.length() > 0) {
      // Process the input
      rot13Text = rot13(inputText);
      morseText = textToMorse(inputText);
      decodedText = morseToText(morseText);
      
      // Display results
      displayText(morseText, rot13Text);
      
      // Play Morse code sound
      playMorse(morseText);
      
      // Print to serial monitor
      Serial.println("Input:    " + inputText);
      Serial.println("ROT-13:   " + rot13Text);
      Serial.println("Morse:    " + morseText);
      Serial.println("Decoded:  " + decodedText);
      Serial.println();
      
      // Reset display position
      displayPos = 0;
      lastScrollTime = millis();
    }
  }
  
  // Auto-scroll the display if text is too long
  if (millis() - lastScrollTime > scrollDelay) {
    if (morseText.length() > 16 || rot13Text.length() > 16) {
      displayPos++;
      displayText(morseText, rot13Text);
      lastScrollTime = millis();
    }
  }
}

// Function implementations
String textToMorse(String text) {
  String morse = "";
  for (int i = 0; i < text.length(); i++) {
    char c = text[i];
    if (c >= 'A' && c <= 'Z') {
      morse += morseLetters[c - 'A'];
      morse += " ";
    } else if (c >= 'a' && c <= 'z') {
      morse += morseLetters[c - 'a'];
      morse += " ";
    } else if (c >= '0' && c <= '9') {
      morse += morseNumbers[c - '0'];
      morse += " ";
    } else if (specialChars.indexOf(c) != -1) {
      morse += morseSpecial[specialChars.indexOf(c)];
      morse += " ";
    } else if (c == ' ') {
      morse += "/ ";
    }
  }
  return morse;
}

String morseToText(String morse) {
  String text = "";
  String element = "";
  for (int i = 0; i < morse.length(); i++) {
    char c = morse[i];
    if (c == ' ') {
      if (element.length() > 0) {
        if (element[0] == '/') {
          text += " ";
        } else {
          for (int j = 0; j < 26; j++) {
            if (morseLetters[j] == element) {
              text += (char)('A' + j);
              break;
            }
          }
          for (int j = 0; j < 10; j++) {
            if (morseNumbers[j] == element) {
              text += (char)('0' + j);
              break;
            }
          }
          for (int j = 0; j < specialChars.length(); j++) {
            if (morseSpecial[j] == element) {
              text += specialChars[j];
              break;
            }
          }
        }
        element = "";
      }
    } else {
      element += c;
    }
  }
  return text;
}

String rot13(String input) {
  String output = "";
  for (int i = 0; i < input.length(); i++) {
    char c = input[i];
    if (c >= 'A' && c <= 'Z') {
      c = (c - 'A' + 13) % 26 + 'A';
    } else if (c >= 'a' && c <= 'z') {
      c = (c - 'a' + 13) % 26 + 'a';
    }
    output += c;
  }
  return output;
}

void playMorse(String morse) {
  for (int i = 0; i < morse.length(); i++) {
    char c = morse[i];
    if (c == '.') {
      playTone(dotLength);
      delay(elementPause);
    } else if (c == '-') {
      playTone(dashLength);
      delay(elementPause);
    } else if (c == ' ') {
      delay(charPause);
    } else if (c == '/') {
      delay(wordPause);
    }
  }
}

void playTone(int duration) {
  tone(speakerPin, 1000, duration);
}

void displayText(String line1, String line2) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(line1.substring(displayPos, displayPos + 16));
  lcd.setCursor(0, 1);
  lcd.print(line2.substring(displayPos, displayPos + 16));
}
