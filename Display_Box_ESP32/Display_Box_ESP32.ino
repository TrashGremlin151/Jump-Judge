/*
 * ============================================================================
 *  JUMP JUDGE - WIRELESS DISPLAY BOX  (ESP32)
 * ============================================================================
 *
 *  WHAT IT DOES
 *    It isn't wired to the seats. Instead it connects over Bluetooth to the
 *    Quiz Box (Main_Controller_ESP32.ino), taking the tablet's place, and
 *    shows the jump order on two 8-digit LED displays, the way J432 did
 *    (J432 = the original wired Jump Judge box, J432_Arduino.ino):
 *
 *      FRONT display (screen 1): digit 1 (right-most) = chair 1
 *      BACK display  (screen 2): the same jump order, with the seat positions
 *                                mirrored so it lines up from the other side
 *
 *    It also has:
 *      - a start-up seat check ("ALL UP", then "ALL OFF") that works out which
 *        seats are in use and which way their switches work
 *      - a 20-second answer stopwatch on the button. It shows on ONE screen
 *        only (STOPWATCH_SCREEN below); the other keeps showing the jump order
 *      - a beep on the first jump, and on the practice "go!"
 *      - practice mode: a random "go!" beep, then it shows reaction times
 *      - table-quizzing (latch) mode: the order stays up until the button
 *        is pressed
 *      - a settings menu (hold the button while switching on)
 *
 *  CONNECTING TO THE QUIZ BOX
 *    It looks for the Quiz Box by name (QUIZBOX_NAME), first over BLE
 *    (Bluetooth Low Energy, where the Quiz Box works like the HC-10 module in
 *    the old Arduino box), then over Bluetooth Classic. So it works with this
 *    Quiz Box, with the earlier Classic-only Quiz Box, and with any HC-10
 *    style box that speaks the tablet's messages. If the connection drops, it
 *    reconnects by itself and sends the seat setup again.
 *
 *  BOARD
 *    An ESP32 DevKit with the ORIGINAL ESP32 chip (ESP32-WROOM-32).
 *    Arduino IDE:
 *      Tools -> Board -> "ESP32 Dev Module"
 *      Tools -> Partition Scheme -> "Huge APP (3MB No OTA/1MB SPIFFS)"
 *    (With board package 3.x, BLE and Classic together are too big for the
 *    default partition. With 4.x it just fits, but Huge APP leaves room.)
 *
 *  DISPLAYS
 *    Two "0.56 inch 8-digit 7-segment LED display module, 74HC595" boards.
 *    These can only light ONE digit at a time, so the ESP32 lights each digit
 *    in turn, fast enough that they all look lit. A hardware timer does this
 *    2000 times a second (250 full passes a second, evenly spaced), so
 *    nothing else the sketch does can make the digits flicker.
 *
 *  WIRING
 *      Both displays share DIO and SCK; each has its own RCK (latch) pin.
 *        DIO (data)  ....... D32  -> DIO on both displays
 *        SCK (clock) ....... D33  -> SCK/SCLK on both displays
 *        RCK front display . D25  -> RCK/RCLK on the front display
 *        RCK back display .. D26  -> RCK/RCLK on the back display
 *        Button ............ D27  -> GND   (stopwatch / restart / settings)
 *        Piezo buzzer ...... D18  -> GND   (set BUZZER_PIN = -1 if none)
 *
 *      Pins that can't be used: GPIO 6-11 (wired to the flash memory).
 *      GPIO 34-39 are input only with no pull-up, so they can't drive a
 *      display, and the button needs its own pull-up resistor on one of them.
 *
 *      Tip: if digits flicker or show garbage, the displays may be powered
 *      from 5 V while the ESP32 sends 3.3 V signals. Power them from 3.3 V.
 *
 *  HOW TO USE
 *    1. Switch on the Quiz Box, then this box.
 *    2. All segments light up (a test), then the version screen
 *       ("J432 C" + mode + max jumpers) stays up while it finds the Quiz Box.
 *       "bt Conn" means it is still looking.
 *    3. Seat check: on "ALL UP" everyone stands; on "ALL OFF" everyone sits.
 *       Seats that changed become active ("-"). Press the button to skip.
 *    4. Quiz! The front display shows each chair's rank where that chair is.
 *       A decimal point means that seat is up right now.
 *    Button:
 *      - tap while someone is standing ... start the 20-second stopwatch
 *      - tap while the stopwatch runs .... stop it
 *      - tap with everyone seated (latch mode only) ... clear the order
 *      - hold 1.75 s ..................... redo the seat check
 *      - hold while switching on ......... settings menu
 *
 *  STILL TO DO
 *    Search this file for "TODO". The full list is in README.md.
 * ============================================================================
 */


// ============================================================================
//  SETTINGS - the things you're most likely to want to change
// ============================================================================

// Which ways to connect to the Quiz Box (1 = on, 0 = off). It tries BLE first.
#define ENABLE_BLE      1   // BLE (the Quiz Box works like an HC-10 module)
#define ENABLE_CLASSIC  1   // Bluetooth Classic, as in the previous version

const char *QUIZBOX_NAME = "QuizBox5";     // the Quiz Box to connect to (its BLUETOOTH_NAME)
const char *MY_NAME      = "JJ-Display";   // this box's own Bluetooth name

// Pins (see WIRING above)
const int dataPin    = 32;   // DIO, shared by both displays
const int clockPin   = 33;   // SCK, shared by both displays
const int latchPin1  = 25;   // RCK of display 1 (front)
const int latchPin2  = 26;   // RCK of display 2 (back)
const int BUTTON_PIN = 27;   // stopwatch / restart / settings button, to GND
const int BUZZER_PIN = 18;   // piezo to GND, or -1 if there's no buzzer

// Which screen shows the 20-second stopwatch: 1 = front (latchPin1), 2 = back (latchPin2).
// The other screen keeps showing the jump order. (J432 used the front, 1,
// which faces the quizzers, so this box uses the back.)
const int STOPWATCH_SCREEN = 2;

// Display refresh
const unsigned long DIGIT_TIME_US = 500;   // each digit stays lit this long: 8 digits = 4 ms = 250 passes a second
const int SHIFT_PAUSE = 30;                // a short wait (about 0.5 us) between clock pulses, so long display
                                           //   wires still work. Raise it if digits show garbage.

// Sounds (the same pitches as J432)
const int BEEP_TONE_HZ = 2750;    // first jump, stopwatch, test pattern
const int BUZZ_TONE_HZ = 1050;    // countdown ticks, settings menu, practice "go!"
const unsigned long BEEP_MS = 100;

// Timing
const unsigned long RESTART_HOLD_MS   = 1750;  // hold the button this long to redo the seat check
const int           STOPWATCH_SECONDS = 20;
const unsigned long LINK_TIMEOUT_MS   = 2000;  // no message from the Quiz Box for this long = connection lost
const unsigned long VERSION_SHOW_MS   = 800;   // the version screen stays up at least this long (as in J432)
const int           BLE_SCAN_SECONDS  = 3;     // how long to look for the Quiz Box over BLE each try


// ============================================================================
//  LIBRARIES
//
//  Works with the "esp32" board package 3.x and 4.x. Version 4 replaced the
//  BLE library with a new one, so the BLE code further down comes in two
//  versions. The right one is picked automatically.
// ============================================================================

#include <Preferences.h>
#include "soc/gpio_reg.h"
#if __has_include("esp_arduino_version.h")
  #include "esp_arduino_version.h"
#endif
#ifndef ESP_ARDUINO_VERSION_MAJOR
  #define ESP_ARDUINO_VERSION_MAJOR 2   // very old board packages don't say their version
#endif
#define NEW_BLE_LIBRARY (ESP_ARDUINO_VERSION_MAJOR >= 4)   // true = use the 4.x BLE code

#if ENABLE_CLASSIC
  #include "BluetoothSerial.h"
  #if !defined(CONFIG_BT_ENABLED) || !defined(CONFIG_BLUEDROID_ENABLED)
    #error "Bluetooth is not enabled. Choose an original-ESP32 board such as 'ESP32 Dev Module'."
  #endif
  #if !defined(CONFIG_BT_SPP_ENABLED)
    #error "Bluetooth Classic (SPP) is only available on the original ESP32 chip. Set ENABLE_CLASSIC to 0."
  #endif
#endif

#if ENABLE_BLE
  #if NEW_BLE_LIBRARY
    #include <BLE.h>
  #else
    #include <BLEDevice.h>
  #endif
#endif

// A display pin, ready for fast writes (see DISPLAY DRIVER below).
// It's defined up here because the Arduino IDE adds its own declarations of
// every function above the first one, and those need to know this type.
struct FastPin {
  volatile uint32_t *setReg;
  volatile uint32_t *clearReg;
  uint32_t mask;
};


// ============================================================================
//  MESSAGE PROTOCOL  (must match Main_Controller_ESP32.ino)
//
//  The tablet's message set. A message is a few bytes; the first byte says
//  what kind it is. Every message starts and ends with the byte 0xC0 (SLIP
//  framing), so each side can tell where one message ends and the next begins.
// ============================================================================

const byte JJ_SETSTYLE = 81;  // display -> box : bit N = chair N+1's switch is inverted
const byte JJ_SETMASK  = 82;  // display -> box : bit N = chair N+1 is in use
const byte JJ_SETLATCH = 83;  // display -> box : LATCH_* value
const byte JJ_GETTIMER = 85;  // display -> box : please send reaction times
const byte JJ_SETORDER = 87;  // box -> display : status of all 8 chairs
const byte JJ_SETTIMER = 88;  // box -> display : reaction times, 2 bytes per chair
const byte JJ_PRACTICE = 90;  // display -> box : start a practice round
                              // box -> display : "go!" just sounded (newer Quiz Box only)

const byte LATCH_OFF    = 0;  // order clears when everyone sits
const byte LATCH_FREEZE = 1;  // nothing changes (used during the seat check)
const byte LATCH_HOLD   = 2;  // new jumps counted, order kept until released

// SLIP framing bytes. A real 0xC0 or 0xDB inside a message is sent as two
// bytes (0xDB then 0xDC or 0xDD), so it can't be mistaken for a message end.
const byte SLIP_END     = 0xC0;  // marks the start/end of a message
const byte SLIP_ESC     = 0xDB;  // "the next byte is special"
const byte SLIP_ESC_END = 0xDC;  // ESC + this = a real 0xC0 inside the message
const byte SLIP_ESC_ESC = 0xDD;  // ESC + this = a real 0xDB inside the message
const int  SLIP_MAX     = 100;   // longest message we accept

const unsigned int NO_TIME = 0xFFFF;   // "no reaction time for this chair"

// BLE: the IDs the HC-10 module used, and its packet size
const uint16_t HC10_SERVICE_UUID = 0xFFE0;
const uint16_t HC10_CHAR_UUID    = 0xFFE1;
const int      BLE_CHUNK         = 20;   // send at most 20 bytes per packet, like the HC-10


// ============================================================================
//  7-SEGMENT FONT  (which segments light up for each character)
//
//        -- a --          bit 0 = a    bit 4 = e
//       |       |         bit 1 = b    bit 5 = f
//       f       b         bit 2 = c    bit 6 = g
//       |       |         bit 3 = d    bit 7 = decimal point
//        -- g --
//       |       |
//       e       c
//       |       |
//        -- d --   .dp
// ============================================================================

#define digitA 0b01110111
#define digitL 0b00111000
#define digitU 0b00111110
#define digitP 0b01110011
#define digit_ 0b00000000   // blank
#define digitS 0b01101101
#define digitI 0b00010001
#define digitT 0b00110001
#define digitD 0b01011110
#define digitN 0b01010100   // n
#define digitJ 0b00011110
#define digitM 0b00110111
#define digitG 0b01101111
#define digitE 0b01111001
#define digitF 0b01110001
#define digitC 0b00111001
#define digit0 0b00111111
#define digit1 0b00000110
#define digit2 0b01011011
#define digit3 0b01001111
#define digit4 0b01100110
#define digit5 0b01101101
#define digit6 0b01111101
#define digit7 0b00000111
#define digit8 0b01111111
#define digit9 0b01100111
#define digitX 0b01000000   // dash "-"
#define digitR 0b01010000   // r
#define digitB 0b01111100   // b   (for "bt Conn")
#define digitO 0b01011100   // o
#define digitt 0b01111000   // t
#define decpnt 0b10000000

const byte number[10] = {digit0, digit1, digit2, digit3, digit4, digit5, digit6, digit7, digit8, digit9};
const byte jjversion[4] = {digitJ, digit4, digit3, digit2};   // shown on the version screen


// ============================================================================
//  STATE  (everything the box remembers while it runs)
// ============================================================================

Preferences prefs;                 // settings saved in flash memory

// --- What the Quiz Box last told us about each chair ---
struct Seat {
  byte rank;       // 0 = hasn't jumped, 1 = first...
  bool up;         // seat is up (jumped) right now
  bool inUse;
  bool inverted;   // the switch works the other way round (open = jumped)
};
Seat seat[8];
unsigned int seatTimeMs[8];        // reaction times (practice mode), NO_TIME if unknown
bool haveStatus = false;           // a status message has arrived since we connected
unsigned long lastMessageAt = 0;   // when the last message from the Quiz Box arrived

// --- Bluetooth link ---
enum { LINK_NONE, LINK_BLE, LINK_CLASSIC };
int linkType = LINK_NONE;          // how we're connected right now
byte rxMessage[SLIP_MAX];          // the message being received...
int  rxLength = 0;                 // ...how many bytes of it so far
bool rxEscape = false;             // the last byte was SLIP_ESC

#if ENABLE_CLASSIC
BluetoothSerial SerialBT;
#endif

#if ENABLE_BLE
#if NEW_BLE_LIBRARY
BLEClient bleClient;                               // empty until connectBle() makes one
BLERemoteCharacteristic bleRemoteChar;
BTAddress foundBoxAddress;                         // filled in by the scan...
volatile bool foundBox = false;                    // ...and this says it's there
#else
BLEClient *bleClient = nullptr;
BLERemoteCharacteristic *bleRemoteChar = nullptr;
BLEAdvertisedDevice *volatile foundBox = nullptr;   // filled in by the scan
#endif
QueueHandle_t bleRxQueue;                          // bytes from the Quiz Box, waiting for loop()
volatile bool bleLinkUp = false;
#endif

// --- Settings (saved in flash, changed in the settings menu) ---
int MaxJumpers = 4;                // show ranks 1..4 or 1..8
unsigned int QuizMode = 0;         // 0 = regular jump quiz, 1 = practice jump, 2 = latch (table quizzing)

// --- Seat setup found by the start-up seat check ---
bool seatsConfigured = false;
byte styleBits = 0;                // sent with JJ_SETSTYLE
byte maskBits = 0;                 // sent with JJ_SETMASK

// --- Round / display state ---
bool roundActive = false;          // somebody has a rank
int PaintIdx = 0;                  // practice mode: which jumper is being shown
int PaintMode = 0;                 // practice mode: blink step
unsigned long PaintTime = 0;       // practice mode: next paint step
unsigned long nextTimerRequestAt = 0;  // practice mode: when to ask for reaction times again

unsigned int StopWatchVal = 0;     // seconds left on the stopwatch, 0 = not running
unsigned long StopWatchTime = 0;   // when the stopwatch last ticked (or the button was last pressed)
unsigned long ReStartTime = 0;     // holding the button until this time redoes the seat check
int StopRef = HIGH;                // button reading last time round
unsigned long BuzzerTime = 0;      // switch the buzzer off at this time

// --- Start-up seat check working data ---
byte ceremonyText[8];
bool ceremonyUpIsHigh[8];
bool ceremonyUsed[8];


// ============================================================================
//  BUZZER
// ============================================================================

bool buzzerOn = false;

// Start a tone on the buzzer (it keeps going until toneOFF()).
void toneON(int hz) {
  if (BUZZER_PIN >= 0) tone(BUZZER_PIN, hz);
  buzzerOn = true;
}

// Stop the buzzer. (Only when it's actually on: on the ESP32 every noTone()
// call gives a background task some work, so don't call it all the time.)
void toneOFF() {
  if (buzzerOn && BUZZER_PIN >= 0) noTone(BUZZER_PIN);
  buzzerOn = false;
}

// Start a beep that loop() switches off after `ms`.
void beepFor(int hz, unsigned long ms) {
  toneON(hz);
  BuzzerTime = millis() + ms;
}


// ============================================================================
//  DISPLAY DRIVER  (74HC595 modules)
//
//  Every DIGIT_TIME_US a hardware timer interrupts whatever the sketch is
//  doing and lights the next digit on both displays. Because it's a hardware
//  timer, every digit gets exactly the same time, whatever Bluetooth or the
//  rest of the sketch is busy with. (The previous version did this from a
//  background task, about half as often and unevenly: that made the flicker.)
//
//  The rest of the sketch never touches the displays directly. It only writes
//  characters into two small memory buffers (one per screen) with
//  displayDATA() and display2DATA(), and the timer shows whatever is there.
//
//  Digit positions: position 1 = right-most digit, position 8 = left-most.
//
//  Details: the interrupt sets the pins by writing straight to the ESP32's
//  GPIO registers, which is much quicker than digitalWrite(). Everything it
//  uses is kept in RAM (nothing "const"), so it keeps working even while the
//  flash memory is busy.
// ============================================================================

// Which 74HC595 output selects each digit (this is how the display boards are wired)
byte hwMap[8] = {4, 5, 6, 7, 0, 1, 2, 3};

// What each screen shows: one character per digit position
volatile byte dispBuffer1[8] = {0, 0, 0, 0, 0, 0, 0, 0};   // front
volatile byte dispBuffer2[8] = {0, 0, 0, 0, 0, 0, 0, 0};   // back
volatile byte refreshDigit = 0;                            // the digit the timer lights next

// The display pins, ready for fast register writes (FastPin is defined near the top)
FastPin fastData, fastClock, fastLatch1, fastLatch2;
hw_timer_t *refreshTimer = nullptr;

// Work out which register and bit control a pin (pins 32 and up use a second register).
FastPin makeFastPin(int pin) {
  FastPin p;
  if (pin < 32) {
    p.setReg   = (volatile uint32_t *)GPIO_OUT_W1TS_REG;
    p.clearReg = (volatile uint32_t *)GPIO_OUT_W1TC_REG;
    p.mask     = 1UL << pin;
  } else {
    p.setReg   = (volatile uint32_t *)GPIO_OUT1_W1TS_REG;
    p.clearReg = (volatile uint32_t *)GPIO_OUT1_W1TC_REG;
    p.mask     = 1UL << (pin - 32);
  }
  return p;
}

// Set a display pin HIGH / LOW, and wait a moment between clock pulses
static inline __attribute__((always_inline)) void pinHigh(const FastPin &p) { *p.setReg = p.mask; }
static inline __attribute__((always_inline)) void pinLow(const FastPin &p)  { *p.clearReg = p.mask; }
static inline __attribute__((always_inline)) void shiftPause() {
  for (int i = 0; i < SHIFT_PAUSE; i++) __asm__ __volatile__("nop");
}

// Send one byte to the display boards, highest bit first. Does the same as
// Arduino's shiftOut(dataPin, clockPin, MSBFIRST, value), but fast and safe
// to use inside the timer interrupt.
static void IRAM_ATTR shiftOutFast(byte value) {
  for (int bit = 7; bit >= 0; bit--) {
    if (value & (1 << bit)) pinHigh(fastData); else pinLow(fastData);
    shiftPause();
    pinHigh(fastClock);
    shiftPause();
    pinLow(fastClock);
  }
}

// Timer interrupt: light the next digit on both displays. For each display:
// send the segments (inverted: 0 = segment on), then which digit to light,
// then pulse that display's RCK pin to show it.
void IRAM_ATTR refreshNextDigit() {
  byte i = refreshDigit;
  byte bufferIndex = 7 - i;            // digit i of the hardware shows buffer position 8 - i
  byte select = 1 << hwMap[i];

  // --- DISPLAY 1 (Front) ---
  pinLow(fastLatch1);
  shiftOutFast((byte)~dispBuffer1[bufferIndex]);
  shiftOutFast(select);
  shiftPause();
  pinHigh(fastLatch1);

  // --- DISPLAY 2 (Back) ---
  pinLow(fastLatch2);
  shiftOutFast((byte)~dispBuffer2[bufferIndex]);
  shiftOutFast(select);
  shiftPause();
  pinHigh(fastLatch2);

  refreshDigit = (i + 1) & 7;
}

// Put a character at position 1-8 of the front display
void displayDATA(byte AdrCode, byte RegData) {
  if (AdrCode >= 1 && AdrCode <= 8) dispBuffer1[AdrCode - 1] = RegData;
}

// Put a character at position 1-8 of the back display
void display2DATA(byte AdrCode, byte RegData) {
  if (AdrCode >= 1 && AdrCode <= 8) dispBuffer2[AdrCode - 1] = RegData;
}

// Put a character on screen 1 (front) or 2 (back)
void writeScreen(int screen, byte AdrCode, byte RegData) {
  if (screen == 1) displayDATA(AdrCode, RegData);
  else             display2DATA(AdrCode, RegData);
}

// Blank both screens, set up the display pins and start the refresh timer.
void initdisplay() {
  for (int i = 0; i < 8; i++) {
    dispBuffer1[i] = digit_;
    dispBuffer2[i] = digit_;
  }
  pinMode(dataPin, OUTPUT);
  pinMode(clockPin, OUTPUT);
  pinMode(latchPin1, OUTPUT);
  pinMode(latchPin2, OUTPUT);
  fastData   = makeFastPin(dataPin);
  fastClock  = makeFastPin(clockPin);
  fastLatch1 = makeFastPin(latchPin1);
  fastLatch2 = makeFastPin(latchPin2);
  for (int i = 0; i < 8; i++) refreshNextDigit();   // blank both displays straight away

  // Start the refresh timer: count in microseconds, interrupt every DIGIT_TIME_US
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  refreshTimer = timerBegin(1000000);
  timerAttachInterrupt(refreshTimer, &refreshNextDigit);
  timerAlarm(refreshTimer, DIGIT_TIME_US, true, 0);
#else
  refreshTimer = timerBegin(0, 80, true);
  timerAttachInterrupt(refreshTimer, &refreshNextDigit, true);
  timerAlarmWrite(refreshTimer, DIGIT_TIME_US, true);
  timerAlarmEnable(refreshTimer);
#endif
}


// ============================================================================
//  SCREENS  (what goes into the display buffers)
// ============================================================================

// Is the stopwatch using this screen (1 = front, 2 = back) right now?
bool stopwatchShowingOn(int screen) {
  return StopWatchVal > 0 && screen == STOPWATCH_SCREEN;
}

// Show the same 8 characters on both displays. text[0] = right-most.
void showText(const byte *text) {
  for (int i = 0; i < 8; i++) {
    displayDATA(i + 1, text[i]);
    display2DATA(i + 1, text[i]);
  }
}

// Blank both screens.
void displayclear() {
  for (int i = 0; i < 8; i++) {
    displayDATA(i + 1, digit_);
    display2DATA(i + 1, digit_);
  }
}

// All segments on, and 4 beeps: a quick check for dead LEDs and the buzzer.
void displaytestpattern() {
  for (int i = 0; i < 8; i++) {
    displayDATA(i + 1, digit8 | decpnt);
    display2DATA(i + 1, digit8 | decpnt);
  }
  for (int i = 0; i < 4; i++) {
    toneON(BEEP_TONE_HZ);
    delay(50);
    toneOFF();
    delay(50);
  }
  delay(200);
  displayclear();
}

// The version screen, "J432 C<mode><max jumpers>", on both displays, as J432
// showed it at power-on. J432 cleared it after 0.8 s; here it stays up until
// something else is drawn, so it's still showing while the box finds the Quiz Box.
void displayversion(byte mode, byte view) {
  byte text[8] = {view, mode, digitC, digit_, jjversion[3], jjversion[2], jjversion[1], jjversion[0]};
  showText(text);
  delay(VERSION_SHOW_MS);
}

// "bt Conn" while looking for the Quiz Box.
void displayconnecting() {
  byte text[8] = {digit_, digitN, digitN, digitO, digitC, digit_, digitt, digitB};
  showText(text);
}

// Practice mode: a reaction time as "S.mmm" (seconds.thousandths) on both
// displays, except on a screen the stopwatch is using.
void displaymillis(unsigned long timer) {
  byte text[8];
  if (timer > 9999) timer = 9999;
  text[0] = digit_;
  text[1] = digit_;
  text[2] = number[timer % 10];  timer /= 10;   // thousandths
  text[3] = number[timer % 10];  timer /= 10;   // hundredths
  text[4] = number[timer % 10];                 // tenths
  text[5] = number[timer / 10] | decpnt;        // seconds
  text[6] = digit_;
  text[7] = digit_;
  for (int i = 0; i < 8; i++) {
    if (!stopwatchShowingOn(1)) displayDATA(i + 1, text[i]);
    if (!stopwatchShowingOn(2)) display2DATA(i + 1, text[i]);
  }
}

// What chair `chair` shows: "-" until it has a rank, then the rank number,
// plus a decimal point while the seat is up. Unused seats are blank.
byte chairGlyph(int chair) {
  if (!seat[chair].inUse) return digit_;
  byte g = digitX;
  if (seat[chair].rank >= 1 && seat[chair].rank <= MaxJumpers) g = number[seat[chair].rank];
  if (seat[chair].up) g |= decpnt;
  return g;
}

// Draw the jump order. Front: chair N at position N. Back: mirrored.
// blankChair >= 0 leaves that chair dark (used for blinking in practice mode).
// The screen the stopwatch is using is left alone while it runs.
void drawJumpOrder(int blankChair) {
  for (int chair = 0; chair < 8; chair++) {
    byte g = (chair == blankChair) ? digit_ : chairGlyph(chair);
    if (!stopwatchShowingOn(1)) displayDATA(chair + 1, g);
    if (!stopwatchShowingOn(2)) display2DATA(8 - chair, g);
  }
}

// The stopwatch on STOPWATCH_SCREEN: the seconds left in positions 5 and 4,
// plus a decimal point for every seat that's up (at that screen's seat positions).
void drawStopwatch() {
  for (int pos = 1; pos <= 8; pos++) {
    byte g = digit_;
    if (pos == 5 && StopWatchVal >= 10) g = number[StopWatchVal / 10];
    if (pos == 4) g = number[StopWatchVal % 10];
    int chair = (STOPWATCH_SCREEN == 1) ? pos - 1 : 8 - pos;   // the chair shown at this position
    if (seat[chair].inUse && seat[chair].up) g |= decpnt;
    writeScreen(STOPWATCH_SCREEN, pos, g);
  }
}

// Blank the stopwatch's two digits.
void blankStopwatchDigits() {
  writeScreen(STOPWATCH_SCREEN, 4, digit_);
  writeScreen(STOPWATCH_SCREEN, 5, digit_);
}


// ============================================================================
//  BLUETOOTH LINK TO THE QUIZ BOX
//
//  BLE: the Quiz Box offers one "characteristic" (FFE1) inside one "service"
//  (FFE0), like the HC-10 module. This box writes to FFE1 to send, and turns
//  on "notifications" on FFE1 to receive.
//  Classic: a wireless serial port, as in the previous version.
// ============================================================================

#if ENABLE_BLE
// Bytes the Quiz Box sent over BLE are passed to loop() through a queue,
// because this runs in the Bluetooth background task, not in loop().
void bleReceived(const uint8_t *data, size_t length) {
  for (size_t i = 0; i < length; i++) xQueueSend(bleRxQueue, &data[i], 0);
}

// Is this scanned device the Quiz Box? (matched by its Bluetooth name)
bool isQuizBox(bool hasName, const char *name) {
  return hasName && strcmp(name, QUIZBOX_NAME) == 0;
}

#if !NEW_BLE_LIBRARY
// ---- "esp32" board package 2.x / 3.x (original BLE library) ----
// The library calls these when data arrives, when the connection drops, and
// for each device the scan finds. (With 4.x the same jobs are done by small
// functions handed to the library in startBluetooth() and connectBle().)
void onBleNotify(BLERemoteCharacteristic *characteristic, uint8_t *data, size_t length, bool isNotify) {
  bleReceived(data, length);
}

class QuizBoxClientCallbacks : public BLEClientCallbacks {
  void onConnect(BLEClient *client) override { }
  void onDisconnect(BLEClient *client) override { bleLinkUp = false; }
};

// Looks at every BLE device the scan finds and stops at the Quiz Box.
class FindQuizBox : public BLEAdvertisedDeviceCallbacks {
  void onResult(BLEAdvertisedDevice device) override {
    if (foundBox != nullptr) return;
    if (isQuizBox(device.haveName(), device.getName().c_str())) {
      foundBox = new BLEAdvertisedDevice(device);
      BLEDevice::getScan()->stop();
    }
  }
};
#endif  // !NEW_BLE_LIBRARY
#endif  // ENABLE_BLE

// Send bytes to the Quiz Box over whichever connection is up
// (BLE: at most 20 bytes per packet, like the HC-10).
void linkWrite(const byte *bytes, int n) {
#if ENABLE_CLASSIC
  if (linkType == LINK_CLASSIC) SerialBT.write(bytes, n);
#endif
#if ENABLE_BLE && NEW_BLE_LIBRARY
  if (linkType == LINK_BLE && bleLinkUp && bleRemoteChar) {
    bool needsResponse = !bleRemoteChar.canWriteNoResponse();
    for (int offset = 0; offset < n; offset += BLE_CHUNK) {
      bleRemoteChar.writeValue(bytes + offset, min(BLE_CHUNK, n - offset), needsResponse);
    }
  }
#elif ENABLE_BLE
  if (linkType == LINK_BLE && bleLinkUp && bleRemoteChar != nullptr) {
    bool needsResponse = !bleRemoteChar->canWriteNoResponse();
    for (int offset = 0; offset < n; offset += BLE_CHUNK) {
      bleRemoteChar->writeValue((uint8_t *)bytes + offset, min(BLE_CHUNK, n - offset), needsResponse);
    }
  }
#endif
}

// Send one message, wrapped in SLIP framing (see MESSAGE PROTOCOL).
void writeSLIP(const byte *data, int length) {
  byte frame[2 + 2 * SLIP_MAX];
  int n = 0;
  frame[n++] = SLIP_END;
  for (int i = 0; i < length && i < SLIP_MAX; i++) {
    if (data[i] == SLIP_END) {
      frame[n++] = SLIP_ESC;
      frame[n++] = SLIP_ESC_END;
    } else if (data[i] == SLIP_ESC) {
      frame[n++] = SLIP_ESC;
      frame[n++] = SLIP_ESC_ESC;
    } else {
      frame[n++] = data[i];
    }
  }
  frame[n++] = SLIP_END;
  linkWrite(frame, n);
}

// Send a one-byte or two-byte message to the Quiz Box.
void sendCommand(byte command) {
  writeSLIP(&command, 1);
}

void sendCommand(byte command, byte value) {
  byte msg[2] = {command, value};
  writeSLIP(msg, 2);
}

// Act on one complete message from the Quiz Box.
void handleMessage(const byte *msg, int length) {
  lastMessageAt = millis();
  if (msg[0] == JJ_SETORDER && length >= 9) {
    for (int chair = 0; chair < 8; chair++) {
      byte b = msg[1 + chair];
      seat[chair].rank     = b & 0x0F;
      seat[chair].up       = b & 0x10;
      seat[chair].inUse    = b & 0x20;
      seat[chair].inverted = b & 0x40;
    }
    haveStatus = true;
  } else if (msg[0] == JJ_SETTIMER && length >= 17) {
    for (int chair = 0; chair < 8; chair++) {
      seatTimeMs[chair] = (msg[1 + 2 * chair] << 8) | msg[2 + 2 * chair];
    }
  } else if (msg[0] == JJ_PRACTICE) {
    // The Quiz Box just sounded "go!": beep here too, as J432 did
    if (QuizMode == 1) beepFor(BUZZ_TONE_HZ, BEEP_MS);
  }
}

// Feed one received byte through the SLIP unwrapping; a complete message
// goes to handleMessage().
void receiveByte(byte c) {
  if (c == SLIP_END) {
    if (rxLength > 0) handleMessage(rxMessage, rxLength);
    rxLength = 0;
    rxEscape = false;
    return;
  }
  if (c == SLIP_ESC) {
    rxEscape = true;
    return;
  }
  if (rxEscape && c == SLIP_ESC_END) c = SLIP_END;
  if (rxEscape && c == SLIP_ESC_ESC) c = SLIP_ESC;
  rxEscape = false;
  if (rxLength < SLIP_MAX) rxMessage[rxLength++] = c;
  else rxLength = 0;
}

// Read whatever has arrived and unwrap the SLIP framing.
void serviceLink() {
#if ENABLE_CLASSIC
  if (linkType == LINK_CLASSIC) {
    while (SerialBT.available()) receiveByte(SerialBT.read());
  }
#endif
#if ENABLE_BLE
  byte c;
  while (xQueueReceive(bleRxQueue, &c, 0) == pdTRUE) {
    if (linkType == LINK_BLE) receiveByte(c);
  }
#endif
}

// The switch level as the Quiz Box reads it (HIGH = switch open). Used by
// the seat check. The box reports "up" = switch closed, flipped if the seat
// is inverted, so this works the switch level back out.
bool seatPinIsHigh(int chair) {
  bool pinLow = seat[chair].up != seat[chair].inverted;
  return !pinLow;
}

// After connecting: wait up to 2 s for the first status message. No message
// means it isn't a Quiz Box we can talk to.
bool waitForFirstStatus() {
  haveStatus = false;
  rxLength = 0;
  rxEscape = false;
  unsigned long start = millis();
  while (!haveStatus && millis() - start < LINK_TIMEOUT_MS) {
    serviceLink();
    delay(5);
  }
  return haveStatus;
}

#if ENABLE_BLE && NEW_BLE_LIBRARY
// Scan for the Quiz Box over BLE, connect to its FFE0 service and listen on
// FFE1. (4.x version.) True = connected and the Quiz Box is talking.
bool connectBle() {
  foundBox = false;
  BLEScan scan = BLE.getScan();
  scan.clearResults();
  scan.start(BLE_SCAN_SECONDS * 1000);   // the scan's onResult (startBluetooth) stops it early when it finds the box
  unsigned long scanStart = millis();
  while (!foundBox && millis() - scanStart < BLE_SCAN_SECONDS * 1000UL + 250) delay(10);
  if (scan.isScanning()) scan.stop();
  scan.clearResults();
  if (!foundBox) return false;

  // A fresh client for every connection, so nothing is left over from the last one.
  bleRemoteChar = BLERemoteCharacteristic();
  bleClient = BLE.createClient();
  if (!bleClient) return false;
  bleClient.onDisconnect([](BLEClient &client, const BLEConnInfo &conn, uint8_t reason) { bleLinkUp = false; });
  if (!bleClient.connect(foundBoxAddress)) return false;

  BLERemoteService service;
  if (bleClient.discoverServices()) service = bleClient.getService(BLEUUID(HC10_SERVICE_UUID));
  if (service) bleRemoteChar = service.getCharacteristic(BLEUUID(HC10_CHAR_UUID));
  bool subscribed = bleRemoteChar && bleRemoteChar.canNotify() &&
      bleRemoteChar.subscribe(BLESubscription::Notify,
          [](BLERemoteCharacteristic &chr, const uint8_t *data, size_t length, BLESubscription kind) {
            bleReceived(data, length);
          });
  if (!subscribed) {
    bleClient.disconnect();
    bleRemoteChar = BLERemoteCharacteristic();
    return false;
  }
  bleLinkUp = true;
  linkType = LINK_BLE;
  if (waitForFirstStatus()) return true;

  bleClient.disconnect();
  bleLinkUp = false;
  bleRemoteChar = BLERemoteCharacteristic();
  linkType = LINK_NONE;
  return false;
}

#elif ENABLE_BLE
// Scan for the Quiz Box over BLE, connect to its FFE0 service and listen on
// FFE1. (2.x / 3.x version.) True = connected and the Quiz Box is talking.
bool connectBle() {
  BLEAdvertisedDevice *old = foundBox;
  foundBox = nullptr;
  delete old;

  BLEScan *scan = BLEDevice::getScan();
  scan->start(BLE_SCAN_SECONDS, false);
  scan->clearResults();
  if (foundBox == nullptr) return false;

  // A fresh client for every connection, so nothing is left over from the last one.
  if (bleClient != nullptr && !bleClient->isConnected()) {
    delete bleClient;
    bleClient = nullptr;
  }
  if (bleClient == nullptr) {
    bleClient = BLEDevice::createClient();
    bleClient->setClientCallbacks(new QuizBoxClientCallbacks());
  }
  if (!bleClient->connect(foundBox)) return false;

  BLERemoteService *service = bleClient->getService(BLEUUID(HC10_SERVICE_UUID));
  bleRemoteChar = (service != nullptr) ? service->getCharacteristic(BLEUUID(HC10_CHAR_UUID)) : nullptr;
  if (bleRemoteChar == nullptr || !bleRemoteChar->canNotify()) {
    bleClient->disconnect();
    bleRemoteChar = nullptr;
    return false;
  }
  bleRemoteChar->registerForNotify(onBleNotify);
  bleLinkUp = true;
  linkType = LINK_BLE;
  if (waitForFirstStatus()) return true;

  bleClient->disconnect();
  bleLinkUp = false;
  bleRemoteChar = nullptr;
  linkType = LINK_NONE;
  return false;
}
#endif

#if ENABLE_CLASSIC
// Connect to the Quiz Box's Classic serial port by name, as the previous
// version did. True = connected and the Quiz Box is talking.
// TODO: connecting by name takes several seconds. To speed it up, connect
//       by the Quiz Box's Bluetooth address instead (printed in its serial
//       monitor), using SerialBT.connect(address).
bool connectClassic() {
  linkType = LINK_CLASSIC;
  if (SerialBT.connect(String(QUIZBOX_NAME)) && waitForFirstStatus()) return true;
  SerialBT.disconnect();
  linkType = LINK_NONE;
  return false;
}
#endif

// Drop the connection, whichever kind it is.
void disconnectLink() {
#if ENABLE_BLE && NEW_BLE_LIBRARY
  if (linkType == LINK_BLE && bleClient && bleClient.isConnected()) bleClient.disconnect();
  bleLinkUp = false;
  bleRemoteChar = BLERemoteCharacteristic();
#elif ENABLE_BLE
  if (linkType == LINK_BLE && bleClient != nullptr && bleClient->isConnected()) bleClient->disconnect();
  bleLinkUp = false;
  bleRemoteChar = nullptr;
#endif
#if ENABLE_CLASSIC
  if (linkType == LINK_CLASSIC) SerialBT.disconnect();
#endif
  linkType = LINK_NONE;
}

// Has anyone got a rank (jumped) in this round?
bool anyRankNow() {
  for (int chair = 0; chair < 8; chair++) {
    if (seat[chair].rank > 0) return true;
  }
  return false;
}

// Keep trying until we're connected and the Quiz Box is talking to us:
// BLE first, then Classic, then wait a second and try again. With keepScreen,
// whatever is on the screen (the version) stays up during the first try;
// "bt Conn" shows after that.
void connectToQuizBox(bool keepScreen) {
  for (int attempt = 0; ; attempt++) {
    if (attempt > 0 || !keepScreen) displayconnecting();
#if ENABLE_BLE
    Serial.print("Looking for ");
    Serial.print(QUIZBOX_NAME);
    Serial.println(" over BLE...");
    if (connectBle()) break;
#endif
#if ENABLE_CLASSIC
    Serial.print("Looking for ");
    Serial.print(QUIZBOX_NAME);
    Serial.println(" over Classic Bluetooth...");
    if (connectClassic()) break;
#endif
    Serial.println("...not found, retrying");
    delay(1000);
  }
  Serial.println(linkType == LINK_BLE ? "Connected to the Quiz Box (BLE)" : "Connected to the Quiz Box (Classic)");
  lastMessageAt = millis();
  roundActive = anyRankNow();   // so joining mid-round doesn't beep
  displayclear();
}

// Is the connection still alive? (No message for 2 s = lost. The Quiz Box
// sends its status every 100 ms.)
bool linkIsUp() {
  if (millis() - lastMessageAt >= LINK_TIMEOUT_MS) return false;
#if ENABLE_BLE && NEW_BLE_LIBRARY
  if (linkType == LINK_BLE) return bleLinkUp && bleClient && bleClient.isConnected();
#elif ENABLE_BLE
  if (linkType == LINK_BLE) return bleLinkUp && bleClient != nullptr && bleClient->isConnected();
#endif
#if ENABLE_CLASSIC
  if (linkType == LINK_CLASSIC) return SerialBT.connected();
#endif
  return false;
}

// Tell the Quiz Box which seats are in use and which way their switches work.
void sendSeatSetup() {
  sendCommand(JJ_SETSTYLE, styleBits);
  sendCommand(JJ_SETMASK, maskBits);
}

// Switch on Bluetooth (BLE and/or Classic) and set up the BLE scan.
void startBluetooth() {
#if ENABLE_BLE && NEW_BLE_LIBRARY
  bleRxQueue = xQueueCreate(512, sizeof(byte));
  BLE.begin(MY_NAME);
  BLEScan scan = BLE.getScan();
  scan.setActiveScan(true);   // ask for the scan response too: that's where the name may be
  scan.setInterval(100);
  scan.setWindow(99);
  // Looks at every BLE device the scan finds and stops at the Quiz Box.
  scan.onResult([](const BLEAdvertisedDevice &device) {
    if (foundBox) return;
    if (isQuizBox(device.haveName(), device.getName().c_str())) {
      foundBoxAddress = device.getAddress();
      foundBox = true;
      BLE.getScan().stop();
    }
  });
#elif ENABLE_BLE
  bleRxQueue = xQueueCreate(512, sizeof(byte));
  BLEDevice::init(MY_NAME);
  BLEScan *scan = BLEDevice::getScan();
  scan->setAdvertisedDeviceCallbacks(new FindQuizBox());
  scan->setActiveScan(true);   // ask for the scan response too: that's where the name may be
  scan->setInterval(100);
  scan->setWindow(99);
#endif
#if ENABLE_CLASSIC
  SerialBT.begin(MY_NAME, true);   // true = we start the connection
#endif
}


// ============================================================================
//  ROUNDS
// ============================================================================

// Get ready for the next question. (Practice mode: also ask the Quiz Box for
// a new practice round.)
void newRound() {
  if (StopWatchVal > 0) {           // a round ended with the stopwatch running: stop it
    StopWatchVal = 0;
    beepFor(BEEP_TONE_HZ, BEEP_MS);
  }
  displayclear();
  PaintIdx = 0;
  PaintMode = 0;
  PaintTime = 0;
  for (int chair = 0; chair < 8; chair++) seatTimeMs[chair] = NO_TIME;

  if (QuizMode == 1) sendCommand(JJ_PRACTICE);   // box beeps "go!" in 2-6 s
}

// Tell the Quiz Box how to behave for the current mode, then start a round.
void startQuizzing() {
  sendCommand(JJ_SETLATCH, QuizMode == 2 ? LATCH_HOLD : LATCH_OFF);
  newRound();
}

// Watch the ranks coming from the Quiz Box for the start of a round (beep)
// and the end of it (the Quiz Box cleared the order).
void trackRound() {
  bool anyRank = anyRankNow();
  if (anyRank && !roundActive) {            // first jump of the round
    beepFor(BEEP_TONE_HZ, BEEP_MS);         // J432 beeped on the first jump
    PaintTime = millis() + 2000;            // practice mode: start showing times in 2 s
    PaintIdx = 0;
    PaintMode = 0;
  }
  if (!anyRank && roundActive) {            // the Quiz Box cleared the round
    newRound();
  }
  roundActive = anyRank;
}

// Latch mode: clear the held order. Releasing the latch makes the Quiz Box
// clear it; then the latch goes straight back on.
void clearHeldRound() {
  sendCommand(JJ_SETLATCH, LATCH_OFF);
  sendCommand(JJ_SETLATCH, LATCH_HOLD);
}

// Is everyone in a seat that's in use sitting down?
bool allSeatsDown() {
  for (int chair = 0; chair < 8; chair++) {
    if (seat[chair].inUse && seat[chair].up) return false;
  }
  return true;
}


// ============================================================================
//  START-UP SEAT CHECK
//
//  Step 1 "ALL UP":  everyone stands. Each seat's switch reading is noted
//                    as that seat's "up" level.
//  Step 2 "ALL OFF": everyone sits. Any seat whose reading changes is in use.
//  If no seat changed, it uses 6 classic seats (chairs 1-3 and 6-8).
//  The Quiz Box is "frozen" meanwhile, so it doesn't beep or hand out ranks.
//  This works the same way as J432's start-up seat check.
// ============================================================================

// A 3-2-1-0 countdown, one tick a second. Calls eachPass(value) over and
// over until it's done, so the screen keeps up with the seats. The button skips it.
void runCountdown(void (*eachPass)(int)) {
  int value = 4;
  unsigned long nextTickAt = millis();
  unsigned long beepOffAt = 0;
  bool beepOn = false;
  while (value > 0) {
    serviceLink();
    if ((long)(millis() - nextTickAt) >= 0) {
      value--;
      nextTickAt = millis() + 1000;
      toneON(BUZZ_TONE_HZ);
      beepOn = true;
      beepOffAt = millis() + 10;
    }
    eachPass(value);
    if (beepOn && (long)(millis() - beepOffAt) >= 0) {
      toneOFF();
      beepOn = false;
    }
    if (!beepOn && digitalRead(BUTTON_PIN) == LOW) value = 0;   // skip
    delay(2);
  }
  toneOFF();
}

// "ALL UP" screen: note each seat's switch level. A dot = that seat reads HIGH.
void ceremonyAllUpPass(int value) {
  ceremonyText[0] = number[value];
  for (int chair = 0; chair < 8; chair++) {
    ceremonyUpIsHigh[chair] = seatPinIsHigh(chair);
    byte dp = ceremonyUpIsHigh[chair] ? decpnt : 0;
    displayDATA(chair + 1, ceremonyText[chair] | dp);
    display2DATA(8 - chair, ceremonyText[7 - chair] | dp);
  }
}

// "ALL OFF" screen: a seat whose switch level changed is in use (shows "8").
void ceremonyAllOffPass(int value) {
  ceremonyText[0] = number[value];
  for (int chair = 0; chair < 8; chair++) {
    if (seatPinIsHigh(chair) != ceremonyUpIsHigh[chair]) ceremonyUsed[chair] = true;
    displayDATA(chair + 1, ceremonyUsed[chair] ? digit8 : ceremonyText[chair]);
    display2DATA(8 - chair, ceremonyUsed[chair] ? digit8 : ceremonyText[7 - chair]);
  }
}

// The whole seat check, start to finish.
void startupceremony() {
  sendCommand(JJ_SETLATCH, LATCH_FREEZE);   // no beeps or ranks from the Quiz Box during the check

  // Step 1: "ALL UP"
  byte allUp[8] = {digit0, digit_, digitP, digitU, digit_, digitL, digitL, digitA};
  memcpy(ceremonyText, allUp, 8);
  runCountdown(ceremonyAllUpPass);

  // Step 2: "ALL OFF"
  displaytestpattern();
  byte allOff[8] = {digit0, digitF, digitF, digit0, digit_, digitL, digitL, digitA};
  memcpy(ceremonyText, allOff, 8);
  for (int chair = 0; chair < 8; chair++) ceremonyUsed[chair] = false;
  runCountdown(ceremonyAllOffPass);

  // Step 3: work out the seat setup and send it to the Quiz Box
  styleBits = 0;
  maskBits = 0;
  int used = 0;
  for (int chair = 0; chair < 8; chair++) {
    if (ceremonyUsed[chair]) {
      maskBits |= (1 << chair);
      used++;
      // The box counts "up" as (pin LOW) unless inverted, so a seat whose
      // "up" level is HIGH needs inverting.
      if (ceremonyUpIsHigh[chair]) styleBits |= (1 << chair);
    }
  }
  if (used == 0) {
    maskBits = 0b11100111;   // default: chairs 1-3 and 6-8, classic seats (up = LOW)
    styleBits = 0;
  }
  seatsConfigured = true;
  sendSeatSetup();
  Serial.print("Seat check done. mask=");
  Serial.print(maskBits, 16);
  Serial.print(" style=");
  Serial.println(styleBits, 16);

  // Show "-" on the seats in use for a moment
  for (int chair = 0; chair < 8; chair++) {
    byte g = (maskBits & (1 << chair)) ? digitX : digit_;
    displayDATA(chair + 1, g);
    display2DATA(8 - chair, g);
  }
  delay(500);
  ReStartTime = millis() + RESTART_HOLD_MS;
}


// ============================================================================
//  SETTINGS MENU  (saved in flash)
//
//  Hold the button while switching on to get here. It shows "CFG<n>  <value>":
//    CFG1 = most jumpers shown (4 or 8)
//    CFG2 = mode (J = jump quiz, P = practice, L = latch / table quizzing)
//  Tap to step through the values, hold about 1.75 s to choose (it beeps).
// ============================================================================

// Is the button really being held at power-on? It must read pressed for
// 50 ms in a row, so a stray blip doesn't drop into the menu by accident.
bool buttonHeldAtPowerOn() {
  for (int i = 0; i < 10; i++) {
    if (digitalRead(BUTTON_PIN) != LOW) return false;
    delay(5);
  }
  return true;
}

// One setting: returns which of the `maxopts` options was chosen.
int ConfigureParameter(int numparm, int maxopts, const byte *options) {
  byte text[8] = {digit_, digit_, digit_, digit_, number[numparm + 1], digitG, digitF, digitC};
  int optidx = 0;
  while (true) {
    text[0] = options[optidx];
    showText(text);
    int held = 0;
    while (digitalRead(BUTTON_PIN) == HIGH) delay(5);                // wait for a press
    while (digitalRead(BUTTON_PIN) == LOW && held < 7) {             // how long is it held?
      delay(250);
      held++;
    }
    if (held > 6) {                                                  // long press: choose this one
      toneON(BUZZ_TONE_HZ);
      delay(250);
      toneOFF();
      delay(1000);                                                   // time to let go
      break;
    }
    optidx = (optidx + 1) % maxopts;                                 // short press: next value
  }
  return optidx;
}


// ============================================================================
//  STOPWATCH BUTTON
//
//  Tap with someone standing: start the 20-second stopwatch. Tap again: stop
//  it. Tap with everyone seated in latch mode: clear the order. Hold 1.75 s:
//  redo the seat check. Works the same way as J432's button.
// ============================================================================

void handleButton() {
  int StopState = digitalRead(BUTTON_PIN);
  unsigned long now = millis();

  if (StopState != StopRef && StopState == LOW) {             // just pressed
    if (StopWatchVal == 0 && now > StopWatchTime + 250) {
      if (!allSeatsDown()) {                                  // someone is up: start the stopwatch
        StopWatchVal = STOPWATCH_SECONDS;
        StopWatchTime = now;
      } else if (QuizMode == 2) {                             // latch mode, all seated: clear the order
        for (int i = 0; i < 8; i++) {
          displayDATA(i + 1, digit8 | decpnt);
          display2DATA(i + 1, digit8 | decpnt);
        }
        delay(50);
        displayclear();
        clearHeldRound();
      }
    } else if (now > StopWatchTime + 250) {                   // stopwatch running: stop it
      StopWatchTime = now;
      StopWatchVal = 0;
      blankStopwatchDigits();
    }
    ReStartTime = now + RESTART_HOLD_MS;
  }

  if (StopState == HIGH) {
    ReStartTime = 0;
  } else if (ReStartTime != 0 && now > ReStartTime) {        // held 1.75 s: redo the seat check
    displaytestpattern();
    startupceremony();
    startQuizzing();
    ReStartTime = millis() + RESTART_HOLD_MS;
  }
  StopRef = StopState;

  // Count the stopwatch down once a second
  if (StopWatchVal > 0 && millis() > StopWatchTime + 1000) {
    StopWatchTime = millis();
    if (--StopWatchVal == 0) {                                // time's up
      blankStopwatchDigits();
      beepFor(BEEP_TONE_HZ, BEEP_MS);
    }
  }
}


// ============================================================================
//  PRACTICE MODE DISPLAY
//
//  2 s after the first jump, for each of the first 3 jumpers: blink their
//  chair for 1 s, then show their reaction time for 2 s. Then show the order
//  for 2 s and repeat, until the round is cleared.
// ============================================================================

// Which chair got this rank? -1 if none.
int chairWithRank(int rank) {
  for (int chair = 0; chair < 8; chair++) {
    if (seat[chair].rank == rank) return chair;
  }
  return -1;
}

// How many people have jumped (the highest rank so far)?
int jumpCount() {
  int n = 0;
  for (int chair = 0; chair < 8; chair++) {
    if (seat[chair].rank > n) n = seat[chair].rank;
  }
  return n;
}

// That chair's reaction time, or NO_TIME.
unsigned int timeForChair(int chair) {
  return chair < 0 ? NO_TIME : seatTimeMs[chair];
}

// Practice mode: called from loop(); steps through the display sequence above.
void runPracticeDisplay() {
  if (QuizMode != 1 || !roundActive) return;

  // Keep the reaction times fresh while the round is on.
  if ((long)(millis() - nextTimerRequestAt) >= 0) {
    sendCommand(JJ_GETTIMER);
    nextTimerRequestAt = millis() + 250;
  }

  if (millis() < PaintTime) return;
  int jumpers = jumpCount();

  if (PaintIdx < 3 && PaintIdx < jumpers) {
    if (PaintMode < 10) {                                     // blink this jumper's chair
      PaintMode++;
      int chair = chairWithRank(PaintIdx + 1);
      if (timeForChair(chair) <= 5000) {                      // skip jumpers slower than 5 s
        drawJumpOrder((PaintMode & 1) ? chair : -1);
        PaintTime = millis() + 100;
      }
    } else {                                                  // then show their time
      PaintIdx++;
      PaintMode = 0;
      int chair = chairWithRank(PaintIdx);
      if (timeForChair(chair) <= 5000) {
        displaymillis(timeForChair(chair));
        PaintTime = millis() + 2000;
      }
    }
  } else {                                                    // start the cycle again
    PaintIdx = 0;
    PaintMode = 0;
    displayclear();
    PaintTime = millis() + 2000;
  }
}


// ============================================================================
//  SETUP AND MAIN LOOP
// ============================================================================

void setup() {
  initdisplay();                     // first thing: blank both displays and start the refresh
  Serial.begin(115200);
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  if (BUZZER_PIN >= 0) pinMode(BUZZER_PIN, OUTPUT);
  for (int chair = 0; chair < 8; chair++) seatTimeMs[chair] = NO_TIME;

  displaytestpattern();

  // Settings: hold the button at power-on to change them
  const byte opt1[] = {digit4, digit8};                 // most jumpers shown: 4 or 8
  const byte opt2[] = {digitJ, digitP, digitL};         // J = jump quiz, P = practice, L = latch
  prefs.begin("jumpjudge", false);
  unsigned int jumpers;
  if (buttonHeldAtPowerOn()) {
    jumpers  = ConfigureParameter(0, 2, opt1);
    QuizMode = ConfigureParameter(1, 3, opt2);
    prefs.putUChar("jumpers", jumpers);
    prefs.putUChar("mode", QuizMode);
  } else {
    jumpers  = prefs.getUChar("jumpers", 0);
    QuizMode = prefs.getUChar("mode", 0);
  }
  if (jumpers > 1) jumpers = 0;
  if (QuizMode > 2) QuizMode = 0;
  MaxJumpers = (jumpers + 1) * 4;

  // Version screen, as J432 showed it. It stays up while Bluetooth starts
  // and during the first try at finding the Quiz Box.
  Serial.print("Jump Judge Display Box J432, mode ");
  Serial.print("JPL"[QuizMode]);
  Serial.print(", max jumpers ");
  Serial.println(MaxJumpers);
  displayversion(opt2[QuizMode], opt1[jumpers]);

  // Connect to the Quiz Box, check the seats, and go
  startBluetooth();
  connectToQuizBox(true);
  startupceremony();
  startQuizzing();
  StopRef = digitalRead(BUTTON_PIN);
}

void loop() {
  // Lost the Quiz Box? Reconnect and send it our seat setup again
  // (it forgets everything if it was switched off).
  if (!linkIsUp()) {
    Serial.println("Lost the Quiz Box, reconnecting");
    disconnectLink();
    connectToQuizBox(false);
    if (seatsConfigured) sendSeatSetup();
    else startupceremony();
    startQuizzing();
  }

  serviceLink();
  trackRound();
  handleButton();
  runPracticeDisplay();

  // Normal jump-order display (skipped while practice mode is showing times)
  if (PaintIdx == 0 && PaintMode == 0) drawJumpOrder(-1);
  if (StopWatchVal > 0) drawStopwatch();

  if (millis() > BuzzerTime) toneOFF();
  delay(1);
}
