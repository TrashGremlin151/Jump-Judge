/*
 * ============================================================================
 *  JUMP JUDGE - QUIZ BOX  (ESP32)
 * ============================================================================
 *
 *  WHAT IT DOES
 *    Reads up to 8 seat switches, works out who jumped first, second, third
 *    and so on, beeps on the first jump, and sends the result to whatever is
 *    connected:
 *      - the Android JumpJudge tablet app
 *      - the wireless Display Box (Display_Box_ESP32.ino), which can take the
 *        tablet's place
 *      - the JumpJudge PC program on the USB cable, the way J432 did
 *        (J432 = the original wired Jump Judge box, J432_Arduino.ino)
 *
 *  CONNECTIONS  (all three can be used at the same time)
 *    BLE (Bluetooth Low Energy)
 *        Works like the HC-10 Bluetooth module in the old Arduino box:
 *        name "QuizBox5", service FFE0, characteristic FFE1. Messages pass
 *        straight through, 20 bytes at a time. One device at a time; when it
 *        disconnects, the box makes itself findable again for the next one.
 *    Bluetooth Classic
 *        A wireless serial port (SPP) named "QuizBox5", as in the previous
 *        version. One device at a time.
 *    USB cable
 *        The old J432 PC protocol. At power-on the box says "hello" the way
 *        J432 did. Until the PC program answers, the USB port prints debug
 *        text for the Arduino serial monitor.
 *
 *    Every connection understands both message sets: the tablet's (codes
 *    80-90) and the old J432 one (codes 0-10). The box answers each device in
 *    the set that device used. See "MESSAGE PROTOCOL" below.
 *
 *  BOARD
 *    An ESP32 DevKit with the ORIGINAL ESP32 chip (ESP32-WROOM-32).
 *    (The ESP32-S2, S3, C3 and C6 have no Bluetooth Classic. On those, set
 *    ENABLE_CLASSIC to 0 below. BLE works on all of them.)
 *    Arduino IDE:
 *      Boards Manager -> install "esp32 by Espressif Systems"
 *      Tools -> Board -> "ESP32 Dev Module"
 *      Tools -> Partition Scheme -> "Huge APP (3MB No OTA/1MB SPIFFS)"
 *    (With board package 3.x, BLE and Classic together are too big for the
 *    default partition. With 4.x it just fits, but Huge APP leaves room.)
 *
 *  WIRING
 *    Each seat switch goes between its pin and GND. No resistors needed:
 *    the ESP32's built-in pull-up resistors are used.
 *
 *      Chair 1 .... D13            Chair 5 .... D26
 *      Chair 2 .... D12  (*)       Chair 6 .... D25
 *      Chair 3 .... D14            Chair 7 .... D33
 *      Chair 4 .... D27            Chair 8 .... D32
 *
 *      Reset button ... D15 -> GND   clears the jump order by hand
 *      Piezo buzzer ... D18 -> GND   beeps on the first jump (BUZZER_PIN = -1 if none)
 *      Status LED ..... D2           the built-in LED on most DevKits
 *
 *    (*) D12 affects how the board starts up. A switch to GND is fine, but
 *        never add an outside pull-UP resistor to D12 or the board won't boot.
 *
 *    Pins that can't be used for seats: GPIO 6-11 (wired to the flash memory)
 *    and GPIO 34-39 (input only, with no pull-up, so a switch to GND won't work).
 *
 *  HOW A ROUND WORKS
 *    1. Everyone sits. All seats read "down".
 *    2. The first seat to come up gets rank 1 and the buzzer beeps.
 *       The next gets rank 2, and so on, up to 8.
 *    3. When everyone is seated again, and at least 0.5 s has passed since
 *       the first jump, the order clears by itself. A "latch" from the tablet,
 *       Display Box or PC can stop that (see LATCH_* below).
 *
 *  STILL TO DO
 *    Search this file for "TODO". The full list is in README.md.
 * ============================================================================
 */


// ============================================================================
//  SETTINGS - the things you're most likely to want to change
// ============================================================================

// Which connections to switch on (1 = on, 0 = off)
#define ENABLE_BLE      1   // BLE, working like the HC-10 module in the old box
#define ENABLE_CLASSIC  1   // Bluetooth Classic serial port, as in the previous version
#define ENABLE_USB_PC   1   // the J432 PC program on the USB cable

// The name the tablet and the Display Box look for (used for BLE and Classic).
// Give each Quiz Box its own name if you have more than one.
const char *BLUETOOTH_NAME = "QuizBox5";

// Pins (see WIRING above)
const int NUM_CHAIRS = 8;
const int CHAIR_PINS[NUM_CHAIRS] = {13, 12, 14, 27, 26, 25, 33, 32};  // chair 1 ... chair 8
const int RESET_BUTTON_PIN = 15;
const int BUZZER_PIN       = 18;     // -1 if this box has no buzzer
const int LED_PIN          = 2;      // lights while the buzzer beeps

// Sounds
const int JUMP_BEEP_HZ     = 2750;   // first-jump beep (the same pitch as J432)
const int PRACTICE_BEEP_HZ = 1050;   // practice-mode "go!" beep (the same pitch as J432)
const unsigned long BEEP_LENGTH_MS = 100;

// Timing
const unsigned long DEBOUNCE_MS          = 10;    // a switch must stay put this long before it counts
const unsigned long MIN_ROUND_LENGTH_MS  = 500;   // never clear by itself sooner than this after the first jump
const unsigned long HEARTBEAT_MS         = 100;   // send the status at least this often (the tablet waits 250 ms)
const unsigned long MIN_SEND_GAP_MS      = 10;    // ...but never more often than this
const unsigned long PRACTICE_MIN_WAIT_MS = 2000;  // practice mode: "go!" comes after a random wait
const unsigned long PRACTICE_MAX_WAIT_MS = 6000;  //   between these two times


// ============================================================================
//  LIBRARIES
//
//  Works with the "esp32" board package 3.x and 4.x. Version 4 replaced the
//  BLE library with a new one, so the BLE code further down comes in two
//  versions. The right one is picked automatically.
// ============================================================================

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
    #include <BLEServer.h>
    #include <BLEUtils.h>
    #include <BLE2902.h>
  #endif
#endif


// ============================================================================
//  MESSAGE PROTOCOL
//
//  A message is a few bytes. The first byte says what kind of message it is.
//  Every message starts and ends with the byte 0xC0, so the other side can
//  tell where one message ends and the next begins. (This is called SLIP
//  framing. See sendMessage() and receiveByte().)
//
//  There are two message sets. The box works out which one a device speaks
//  from the first message it sends, and answers in the same set.
// ============================================================================

// ---- Tablet message set (codes 80-90): used by the Android tablet app and
//      the Display Box. Codes marked (Display Box) are only used by the
//      Display Box; the tablet never sends them.
const byte JJ_RESET    = 80;  // tablet -> box : "hello". Box replies with VERSION_REPLY.
const byte JJ_SETSTYLE = 81;  // tablet -> box : 1 byte. Bit N set = chair N+1's switch is inverted.
const byte JJ_SETMASK  = 82;  // tablet -> box : 1 byte. Bit N set = chair N+1 is in use.
const byte JJ_SETLATCH = 83;  // tablet -> box : 1 byte. One of the LATCH_* values below.
const byte JJ_GETORDER = 84;  // (not used)
const byte JJ_GETTIMER = 85;  // (Display Box) display -> box : "send me the reaction times"
const byte JJ_SETSTATE = 86;  // (not used: seat state is packed into JJ_SETORDER instead)
const byte JJ_SETORDER = 87;  // box -> tablet : 8 bytes, one per chair. See buildStatusMessage().
const byte JJ_SETTIMER = 88;  // (Display Box) box -> display : 16 bytes, 2 per chair (high byte first), milliseconds
const byte JJ_VERSION  = 89;  // box -> tablet : the reply to JJ_RESET
const byte JJ_PRACTICE = 90;  // (Display Box) display -> box : start a practice round
                              //               box -> display : "go!" just sounded (only sent to a
                              //               device that asked for practice, so the tablet never sees it)

// Values for JJ_SETLATCH
const byte LATCH_OFF    = 0;  // normal: the order clears by itself when everyone sits down
const byte LATCH_FREEZE = 1;  // tablet "lock": no new jumps are recorded and nothing clears
const byte LATCH_HOLD   = 2;  // (Display Box) table quizzing: new jumps ARE recorded, but the
                              //       order is kept after everyone sits, until the latch is released
// TODO: confirm what the tablet means by "latch". The earlier ESP32 version
//       treated it as "freeze". J432 and BleQuizBox treated it as "hold".

// The reply to JJ_RESET. Copied unchanged from the earlier ESP32 version,
// which was tested against the tablet.
// TODO: confirm these bytes. Bytes 2-4 are "J", "4", "3" in display font, but
//       byte 1 is 9 (the OLD J432 code for JJ_VERSION) and the last version
//       digit ("2" = 91) is missing. It may be off by one byte. If the tablet
//       connects happily, leave it alone.
const byte VERSION_REPLY[5] = {JJ_VERSION, 9, 30, 102, 79};

// ---- Old J432 message set (codes 0-10): the JumpJudge PC program, exactly
//      as J432_Arduino.ino spoke it on its USB cable.
const byte J432_RESET    = 0;   // box -> PC : sent once at power-on
const byte J432_SETSTYLE = 1;   // PC -> box : 1 byte, one bit per seat (J432 bit order). Bit set = classic seat.
const byte J432_SETMASK  = 2;   // PC -> box : 1 byte, one bit per seat. Bit set = in use.
const byte J432_SETLATCH = 3;   // PC -> box : 0 = off, anything else = on (jumps still count, nothing clears)
const byte J432_GETORDER = 4;   // PC -> box : (J432 never answered this)
const byte J432_GETTIMER = 5;   // PC -> box : (J432 never answered this)
const byte J432_SETSTATE = 6;   // box -> PC : 1 byte, one bit per seat. Bit set = seat is up.
const byte J432_SETORDER = 7;   // box -> PC : 8 bytes, the jump rank of each seat, in J432's seat order
const byte J432_SETTIMER = 8;   // (not used by J432)
const byte J432_VERSION  = 9;   // PC -> box : request. Box replies 9 + "J432" in display font.
const byte J432_PRACTICE = 10;  // (not used by J432)

// J432 numbered its seat bits and seat order differently from the tablet set.
// These two tables are copied from J432_Arduino.ino (ChairBit and ChairMap).
const byte J432_CHAIR_BIT[NUM_CHAIRS] = {0x80, 0x40, 0x20, 0x10, 0x01, 0x02, 0x04, 0x08};
const byte J432_CHAIR_MAP[NUM_CHAIRS] = {4, 5, 6, 7, 3, 2, 1, 0};
const byte J432_VERSION_REPLY[5] = {J432_VERSION, 0x1E, 0x66, 0x4F, 0x5B};  // "J", "4", "3", "2" (protocol 4.3.1)

// SLIP framing bytes. A real 0xC0 or 0xDB inside a message is sent as two
// bytes (0xDB then 0xDC or 0xDD), so it can't be mistaken for a message end.
const byte SLIP_END     = 0xC0;  // marks the start/end of a message
const byte SLIP_ESC     = 0xDB;  // "the next byte is special"
const byte SLIP_ESC_END = 0xDC;  // ESC + this = a real 0xC0 inside the message
const byte SLIP_ESC_ESC = 0xDD;  // ESC + this = a real 0xDB inside the message
const int  SLIP_MAX     = 100;   // longest message we accept

const unsigned long NO_TIME = 0xFFFF;  // "no reaction time for this chair"

// BLE: the IDs the HC-10 module used, and its packet size
const uint16_t HC10_SERVICE_UUID = 0xFFE0;
const uint16_t HC10_CHAR_UUID    = 0xFFE1;
const int      BLE_CHUNK         = 20;   // the HC-10 sends at most 20 bytes per notification


// ============================================================================
//  STATE  (everything the box remembers while it runs)
// ============================================================================

// --- Seat settings sent by the tablet / Display Box / PC ---
bool chairInUse[NUM_CHAIRS];      // false = empty seat, ignore it
bool chairInverted[NUM_CHAIRS];   // false: switch CLOSED (pin LOW)  means "jumped"
                                  // true : switch OPEN   (pin HIGH) means "jumped"
byte latchMode = LATCH_OFF;
bool latchFromJ432 = false;       // the latch was turned on by the J432 PC program
bool havePendingMask = false;     // J432: a new list of seats that arrived while latched
bool pendingMask[NUM_CHAIRS];     //   waits here until the latch comes off

// --- Debounced switch readings ---
bool pinIsLow[NUM_CHAIRS];                // the steady (debounced) reading
bool rawIsLow[NUM_CHAIRS];                // the latest raw reading
unsigned long rawChangedAt[NUM_CHAIRS];   // when the raw reading last changed

// --- The current round ---
byte jumpRank[NUM_CHAIRS];                // 0 = hasn't jumped. 1 = first, 2 = second...
unsigned long reactionMs[NUM_CHAIRS];     // ms after the reference moment, or NO_TIME
byte nextRank = 1;                        // the rank the next jumper will get
unsigned long firstJumpAt = 0;            // millis() of the first jump
unsigned long referenceAt = 0;            // reaction times are measured from here:
bool referenceValid = false;              //   the first jump, or the practice "go!" beep
bool mustSitFirst[NUM_CHAIRS];            // still standing when the round was cleared:
                                          //   must sit down before they can jump again

// --- Practice mode ---
bool practiceWaiting = false;             // waiting to sound the "go!" beep
unsigned long practiceBeepAt = 0;

// --- Buzzer ---
bool beeping = false;
unsigned long beepEndsAt = 0;

// --- Reset button ---
bool resetIsPressed = false;
bool resetRawPressed = false;
unsigned long resetChangedAt = 0;

// --- Connections: one "Link" each for USB, Classic and BLE ---
enum { LINK_USB, LINK_CLASSIC, LINK_BLE, NUM_LINKS };
const char *LINK_NAME[NUM_LINKS] = {"USB", "Classic", "BLE"};
enum { DIALECT_TABLET, DIALECT_J432 };

struct Link {
  bool connected;                    // something is connected (USB: the PC has sent a message)
  byte dialect;                      // which message set it speaks
  bool wantsGo;                      // asked for practice: tell it when "go!" sounds
  byte rx[SLIP_MAX];                 // the message being received...
  int  rxLength;                     // ...how many bytes of it so far
  bool rxEscape;                     // the last byte was SLIP_ESC
  byte lastStatus[1 + NUM_CHAIRS];   // tablet set: the last status message sent
  unsigned long lastSendAt;          // tablet set: when it was sent
  bool sendNow;                      // send the status straight away (just connected)
  byte lastSeatBits;                 // J432 set: the last seat state sent
  bool seatBitsSent;                 // J432 set: lastSeatBits is valid
};
Link links[NUM_LINKS];

#if ENABLE_CLASSIC
BluetoothSerial SerialBT;
#endif

#if ENABLE_BLE
#if NEW_BLE_LIBRARY
BLECharacteristic bleChar;                // FFE1
#else
BLEServer *bleServer = nullptr;
BLECharacteristic *bleChar = nullptr;     // FFE1
#endif
QueueHandle_t bleRxQueue;                 // bytes written by the BLE device, waiting for loop()
volatile bool bleConnected = false;       // set by the BLE callbacks
volatile bool bleAdvertiseAgain = false;  // a device disconnected: advertise again
unsigned long bleDisconnectedAt = 0;      // when it disconnected (0 = nothing to do)
byte bleTx[256];                          // bytes waiting to go out to the BLE device
int  bleTxLength = 0;
#endif


// ============================================================================
//  HELPERS
// ============================================================================

// Debug text goes to the USB serial monitor, but only until a PC program
// starts talking the J432 protocol on that cable.
bool debugOn() {
  return !links[LINK_USB].connected;
}

// Is this chair "up" (jumped) right now? Uses the debounced reading.
// Up = switch closed (pin LOW), or switch open on an inverted seat.
bool chairIsUp(int chair) {
  return pinIsLow[chair] != chairInverted[chair];
}

// Start a beep (and light the LED). updateBeep() stops it after BEEP_LENGTH_MS.
void startBeep(int hz) {
  if (BUZZER_PIN >= 0) tone(BUZZER_PIN, hz);
  digitalWrite(LED_PIN, HIGH);
  beeping = true;
  beepEndsAt = millis() + BEEP_LENGTH_MS;
}

void updateBeep() {
  if (beeping && (long)(millis() - beepEndsAt) >= 0) {
    if (BUZZER_PIN >= 0) noTone(BUZZER_PIN);
    digitalWrite(LED_PIN, LOW);
    beeping = false;
  }
}

// Print the jump order to the USB serial monitor (handy for testing).
void printOrder() {
  Serial.print("Jump order: [ ");
  for (int chair = 0; chair < NUM_CHAIRS; chair++) {
    Serial.print(jumpRank[chair]);
    if (chair < NUM_CHAIRS - 1) Serial.print(", ");
  }
  Serial.print(" ]   up: ");
  for (int chair = 0; chair < NUM_CHAIRS; chair++) Serial.print(chairIsUp(chair) ? '^' : '.');
  Serial.println();
}


// ============================================================================
//  SENDING  (box -> tablet / display / PC)
// ============================================================================

#if ENABLE_BLE
// Queue bytes for the BLE device. bleFlush() sends them at the end of each
// loop(), at most 20 bytes per packet, the way the HC-10 passed data through.
void bleQueue(const byte *bytes, int n) {
  if (bleTxLength + n > (int)sizeof(bleTx)) bleTxLength = 0;   // overflow: drop the backlog
  memcpy(bleTx + bleTxLength, bytes, n);
  bleTxLength += n;
}

// Send whatever is queued for the BLE device (as BLE "notifications").
void bleFlush() {
  if (!bleConnected || !bleChar) {
    bleTxLength = 0;
    return;
  }
  for (int offset = 0; offset < bleTxLength; offset += BLE_CHUNK) {
    int n = min(BLE_CHUNK, bleTxLength - offset);
#if NEW_BLE_LIBRARY
    bleChar.setValue(bleTx + offset, n);
    bleChar.notify(bleTx + offset, n);
#else
    bleChar->setValue(bleTx + offset, n);
    bleChar->notify();
#endif
  }
  bleTxLength = 0;
}
#endif

// Raw bytes to one connection.
void linkWrite(int link, const byte *bytes, int n) {
  if (link == LINK_USB) {
    Serial.write(bytes, n);
  }
#if ENABLE_CLASSIC
  else if (link == LINK_CLASSIC) {
    SerialBT.write(bytes, n);
  }
#endif
#if ENABLE_BLE
  else if (link == LINK_BLE) {
    bleQueue(bytes, n);
  }
#endif
}

// Send one message to one connection, wrapped in SLIP framing.
void sendMessage(int link, const byte *data, int length) {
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
  linkWrite(link, frame, n);
}

// Build the tablet-set JJ_SETORDER status message. One byte per chair:
//
//     bit:   7    6        5       4       3 2 1 0
//            0  inverted  in use  up now   rank (0 = not jumped)
//
void buildStatusMessage(byte *msg) {
  msg[0] = JJ_SETORDER;
  for (int chair = 0; chair < NUM_CHAIRS; chair++) {
    byte b = jumpRank[chair] & 0x0F;
    if (chairIsUp(chair))     b |= 0x10;
    if (chairInUse[chair])    b |= 0x20;
    if (chairInverted[chair]) b |= 0x40;
    msg[1 + chair] = b;
  }
}

// Tablet set: send the status message
//   - straight away when anything changed (but not more than every MIN_SEND_GAP_MS)
//   - otherwise every HEARTBEAT_MS, so the tablet knows the box is still there.
void sendTabletStatus(int link) {
  Link &L = links[link];
  byte msg[1 + NUM_CHAIRS];
  buildStatusMessage(msg);

  unsigned long now = millis();
  bool changed      = memcmp(msg, L.lastStatus, sizeof(msg)) != 0;
  bool heartbeatDue = (now - L.lastSendAt) >= HEARTBEAT_MS;
  bool gapOk        = (now - L.lastSendAt) >= MIN_SEND_GAP_MS;

  if (L.sendNow || heartbeatDue || (changed && gapOk)) {
    sendMessage(link, msg, sizeof(msg));
    memcpy(L.lastStatus, msg, sizeof(msg));
    L.lastSendAt = now;
    L.sendNow = false;
  }
}

// J432 set: the seats that are up, as one byte in J432's bit order.
// (J432 called this "SeatBits": seats in use only, 1 = up, whatever the seat style.)
byte j432SeatBits() {
  byte bits = 0;
  for (int chair = 0; chair < NUM_CHAIRS; chair++) {
    if (chairInUse[chair] && chairIsUp(chair)) bits |= J432_CHAIR_BIT[chair];
  }
  return bits;
}

// J432 set: works like J432's writeUSB(). Whenever a seat goes up or down,
// send J432_SETSTATE, then J432_SETORDER too, unless every seat is down.
void sendJ432Status(int link) {
  Link &L = links[link];
  byte bits = j432SeatBits();
  if (!L.sendNow && L.seatBitsSent && bits == L.lastSeatBits) return;

  byte state[2] = {J432_SETSTATE, bits};
  sendMessage(link, state, 2);
  if (bits != 0) {
    byte order[1 + NUM_CHAIRS];
    order[0] = J432_SETORDER;
    for (int i = 0; i < NUM_CHAIRS; i++) order[1 + i] = jumpRank[J432_CHAIR_MAP[i]];
    sendMessage(link, order, sizeof(order));
  }
  L.lastSeatBits = bits;
  L.seatBitsSent = true;
  L.sendNow = false;
}

// Send the status to everything connected, each in its own message set.
void sendStatusToLinks() {
  for (int link = 0; link < NUM_LINKS; link++) {
    if (!links[link].connected) continue;
    if (links[link].dialect == DIALECT_J432) sendJ432Status(link);
    else                                     sendTabletStatus(link);
  }
}

// Print the order to the USB serial monitor whenever it changes,
// whether or not anything is connected over Bluetooth.
void printIfChanged() {
  static byte lastPrinted[1 + NUM_CHAIRS];
  byte msg[1 + NUM_CHAIRS];
  buildStatusMessage(msg);
  if (memcmp(msg, lastPrinted, sizeof(msg)) != 0) {
    memcpy(lastPrinted, msg, sizeof(msg));
    if (debugOn()) printOrder();
  }
}

// Reply to JJ_GETTIMER with every chair's reaction time (2 bytes each, high byte first).
void sendTimers(int link) {
  byte msg[1 + 2 * NUM_CHAIRS];
  msg[0] = JJ_SETTIMER;
  for (int chair = 0; chair < NUM_CHAIRS; chair++) {
    unsigned long t = reactionMs[chair];
    if (t > NO_TIME) t = NO_TIME;
    msg[1 + 2 * chair] = (t >> 8) & 0xFF;
    msg[2 + 2 * chair] = t & 0xFF;
  }
  sendMessage(link, msg, sizeof(msg));
}


// ============================================================================
//  ROUNDS
// ============================================================================

// Forget the current jump order and get ready for the next question.
// Anyone still standing (e.g. when the reset button is pressed mid-round)
// has to sit down before they can jump again, so they don't instantly grab
// rank 1 of the new round.
void clearRound() {
  for (int chair = 0; chair < NUM_CHAIRS; chair++) {
    jumpRank[chair] = 0;
    reactionMs[chair] = NO_TIME;
    mustSitFirst[chair] = chairIsUp(chair);
  }
  nextRank = 1;
  referenceValid = false;
  practiceWaiting = false;
}

// Are any in-use chairs up right now?
bool anyChairUp() {
  for (int chair = 0; chair < NUM_CHAIRS; chair++) {
    if (chairInUse[chair] && chairIsUp(chair)) return true;
  }
  return false;
}

// Practice mode (the Display Box asks for it): wait a random 2-6 seconds,
// then beep "go!". Reaction times are measured from that beep.
void startPractice() {
  clearRound();
  practiceWaiting = true;
  practiceBeepAt = millis() + random(PRACTICE_MIN_WAIT_MS, PRACTICE_MAX_WAIT_MS + 1);
}

// Practice mode: sound "go!" when the random wait is over.
void updatePractice() {
  if (practiceWaiting && (long)(millis() - practiceBeepAt) >= 0) {
    practiceWaiting = false;
    referenceAt = millis();
    referenceValid = true;
    startBeep(PRACTICE_BEEP_HZ);
    // Tell the Display Box, so it can beep "go!" too if its buzzer is the one people hear.
    for (int link = 0; link < NUM_LINKS; link++) {
      if (links[link].connected && links[link].wantsGo && links[link].dialect == DIALECT_TABLET) {
        byte go = JJ_PRACTICE;
        sendMessage(link, &go, 1);
      }
    }
  }
}

// Look at every in-use chair and hand out ranks to anyone who just jumped.
//
// Fairness: the chairs are checked in a new random order every time, so if
// two people jump at the same instant, neither chair is always favoured.
void recordNewJumps() {
  if (latchMode == LATCH_FREEZE) return;   // the tablet has locked the order

  int order[NUM_CHAIRS];
  int count = 0;
  for (int chair = 0; chair < NUM_CHAIRS; chair++) {
    if (chairInUse[chair]) order[count++] = chair;
  }
  // Shuffle (Fisher-Yates)
  for (int i = count - 1; i > 0; i--) {
    int j = random(i + 1);
    int tmp = order[i];
    order[i] = order[j];
    order[j] = tmp;
  }

  for (int k = 0; k < count; k++) {
    int chair = order[k];
    if (!chairIsUp(chair)) {
      mustSitFirst[chair] = false;         // they've sat down: free to jump again
      continue;
    }
    if (mustSitFirst[chair] || jumpRank[chair] != 0 || nextRank > NUM_CHAIRS) continue;

    unsigned long now = millis();
    if (nextRank == 1) {                   // first jumper of the round
      firstJumpAt = now;
      startBeep(JUMP_BEEP_HZ);
      if (practiceWaiting) {
        practiceWaiting = false;           // jumped before "go!": cancel the beep, no times
      } else if (!referenceValid) {
        referenceAt = now;                 // normal round: times are measured from the first jump
        referenceValid = true;
      }
    }
    jumpRank[chair] = nextRank++;
    reactionMs[chair] = referenceValid ? (now - referenceAt) : NO_TIME;
  }
}

// Clear the order by itself once everyone has sat back down
// (not while a latch is on, and not within 0.5 s of the first jump).
void autoClearRound() {
  bool roundInProgress = (nextRank > 1);
  bool longEnough = (millis() - firstJumpAt) >= MIN_ROUND_LENGTH_MS;
  if (roundInProgress && latchMode == LATCH_OFF && longEnough && !anyChairUp()) {
    clearRound();
  }
}


// ============================================================================
//  INPUTS
// ============================================================================

// Read every chair switch and "debounce" it: a new reading only counts once
// it has stayed the same for DEBOUNCE_MS, so a switch's contacts bouncing
// for a moment aren't taken as a jump. Every chair gets the same small
// delay, so the jump order isn't affected.
// TODO (hardware): if seats ever trigger by themselves, raise DEBOUNCE_MS.
void readChairSwitches() {
  unsigned long now = millis();
  for (int chair = 0; chair < NUM_CHAIRS; chair++) {
    bool low = (digitalRead(CHAIR_PINS[chair]) == LOW);
    if (low != rawIsLow[chair]) {
      rawIsLow[chair] = low;
      rawChangedAt[chair] = now;
    } else if (low != pinIsLow[chair] && (now - rawChangedAt[chair]) >= DEBOUNCE_MS) {
      pinIsLow[chair] = low;
    }
  }
}

// The reset button clears the jump order (once per press, debounced 20 ms).
void checkResetButton() {
  unsigned long now = millis();
  bool pressed = (digitalRead(RESET_BUTTON_PIN) == LOW);
  if (pressed != resetRawPressed) {
    resetRawPressed = pressed;
    resetChangedAt = now;
  } else if (pressed != resetIsPressed && (now - resetChangedAt) >= 20) {
    resetIsPressed = pressed;
    if (pressed) {
      if (debugOn()) Serial.println("Reset button pressed");
      clearRound();
    }
  }
}


// ============================================================================
//  RECEIVING  (tablet / display / PC -> box)
// ============================================================================

// New seat style. A new style can make seated people suddenly look "up",
// so a change starts a fresh round and nobody gets a rank by accident.
void applyStyle(const bool *inverted) {
  bool changed = false;
  for (int chair = 0; chair < NUM_CHAIRS; chair++) {
    if (inverted[chair] != chairInverted[chair]) changed = true;
    chairInverted[chair] = inverted[chair];
  }
  if (changed) clearRound();
}

// New list of seats in use. A change starts a fresh round too.
void applyMask(const bool *inUse) {
  bool changed = false;
  for (int chair = 0; chair < NUM_CHAIRS; chair++) {
    if (inUse[chair] != chairInUse[chair]) changed = true;
    chairInUse[chair] = inUse[chair];
  }
  if (changed) clearRound();
}

// J432: use the seat list that was held back while the latch was on.
void applyPendingMask() {
  if (havePendingMask) {
    havePendingMask = false;
    applyMask(pendingMask);
  }
}

// A message in the tablet set (80-90).
void handleTabletMessage(int link, const byte *msg, int length) {
  byte command = msg[0];

  if (command == JJ_RESET) {
    sendMessage(link, VERSION_REPLY, sizeof(VERSION_REPLY));
  }
  else if (command == JJ_SETSTYLE && length >= 2) {
    bool inverted[NUM_CHAIRS];
    for (int chair = 0; chair < NUM_CHAIRS; chair++) inverted[chair] = (msg[1] >> chair) & 1;
    applyStyle(inverted);
  }
  else if (command == JJ_SETMASK && length >= 2) {
    bool inUse[NUM_CHAIRS];
    for (int chair = 0; chair < NUM_CHAIRS; chair++) inUse[chair] = (msg[1] >> chair) & 1;
    havePendingMask = false;
    applyMask(inUse);
  }
  else if (command == JJ_SETLATCH && length >= 2) {
    if (msg[1] == LATCH_FREEZE)    latchMode = LATCH_FREEZE;
    else if (msg[1] == LATCH_HOLD) latchMode = LATCH_HOLD;
    else                           latchMode = LATCH_OFF;
    latchFromJ432 = false;
    if (latchMode == LATCH_OFF) applyPendingMask();
    // Releasing the latch while everyone is seated clears the round straight away.
    // (The Display Box clears a held round by sending LATCH_OFF then LATCH_HOLD.)
    if (latchMode == LATCH_OFF && !anyChairUp()) clearRound();
  }
  else if (command == JJ_GETTIMER) {
    sendTimers(link);
  }
  else if (command == JJ_PRACTICE) {
    links[link].wantsGo = true;
    startPractice();
  }
  // Anything else is ignored.
  // TODO: JJ_GETORDER (84) is defined but nothing uses it. Find out
  //       whether the tablet ever sends it and expects an answer.
}

// A message in the old J432 set (0-10), handled the way J432's readUSB() did.
void handleJ432Message(int link, const byte *msg, int length) {
  byte command = msg[0];

  if (command == J432_SETSTYLE && length >= 2) {
    bool inverted[NUM_CHAIRS];
    for (int chair = 0; chair < NUM_CHAIRS; chair++) {
      inverted[chair] = !(msg[1] & J432_CHAIR_BIT[chair]);   // J432: bit set = classic seat (up = LOW)
    }
    applyStyle(inverted);
  }
  else if (command == J432_SETMASK && length >= 2) {
    bool inUse[NUM_CHAIRS];
    for (int chair = 0; chair < NUM_CHAIRS; chair++) inUse[chair] = (msg[1] & J432_CHAIR_BIT[chair]) != 0;
    if (latchMode != LATCH_OFF && latchFromJ432) {
      // J432 kept the old seats while latched and switched when the latch came off.
      memcpy(pendingMask, inUse, sizeof(pendingMask));
      havePendingMask = true;
    } else {
      applyMask(inUse);
    }
  }
  else if (command == J432_SETLATCH && length >= 2) {
    if (msg[1] == 0) {
      latchMode = LATCH_OFF;
      latchFromJ432 = false;
      applyPendingMask();
      // As in J432, the order then clears by itself once everyone is seated.
    } else {
      latchMode = LATCH_HOLD;   // J432's latch: new jumps still count, nothing clears
      latchFromJ432 = true;
    }
  }
  else if (command == J432_VERSION && length == 1) {
    sendMessage(link, J432_VERSION_REPLY, sizeof(J432_VERSION_REPLY));
  }
  // J432_RESET, GETORDER, GETTIMER and PRACTICE: J432 ignored these, and so do we.
}

// Act on one complete message, and remember which message set the device speaks.
// Codes 80-90 = tablet set, 0-10 = J432 set. Anything else is ignored.
void handleMessage(int link, const byte *msg, int length) {
  if (length < 1) return;
  Link &L = links[link];
  byte command = msg[0];
  bool tabletSet = (command >= JJ_RESET && command <= JJ_PRACTICE);
  bool j432Set   = (command <= J432_PRACTICE);
  if (!tabletSet && !j432Set) return;   // not a JumpJudge message

  // The first message from the PC on the USB cable: stop printing debug text
  // there and start sending protocol messages.
  if (link == LINK_USB && !L.connected) {
    L.connected = true;
    L.sendNow = true;
  }
  byte dialect = tabletSet ? DIALECT_TABLET : DIALECT_J432;
  if (L.dialect != dialect) {
    L.dialect = dialect;
    L.seatBitsSent = false;
    L.sendNow = true;
  }

  if (tabletSet) handleTabletMessage(link, msg, length);
  else           handleJ432Message(link, msg, length);
}

// Feed one received byte through the SLIP unwrapping for that connection.
void receiveByte(int link, byte c) {
  Link &L = links[link];
  if (c == SLIP_END) {                 // end of a message
    if (L.rxLength > 0) handleMessage(link, L.rx, L.rxLength);
    L.rxLength = 0;
    L.rxEscape = false;
    return;
  }
  if (c == SLIP_ESC) {                 // next byte is an escaped special byte
    L.rxEscape = true;
    return;
  }
  if (L.rxEscape && c == SLIP_ESC_END) c = SLIP_END;
  if (L.rxEscape && c == SLIP_ESC_ESC) c = SLIP_ESC;
  L.rxEscape = false;

  if (L.rxLength < SLIP_MAX) L.rx[L.rxLength++] = c;
  else L.rxLength = 0;                 // too long: throw it away
}

// Forget everything about a connection (when it connects or disconnects).
// USB starts out in the J432 set, because that's what J432 spoke on USB.
void resetLink(int link) {
  Link &L = links[link];
  memset(&L, 0, sizeof(L));
  L.dialect = (link == LINK_USB) ? DIALECT_J432 : DIALECT_TABLET;
}

// Notice a Bluetooth device connecting or disconnecting.
void updateConnection(int link, bool connectedNow) {
  if (connectedNow == links[link].connected) return;
  resetLink(link);
  links[link].connected = connectedNow;
  links[link].sendNow = connectedNow;   // tell a new device the status straight away
  if (debugOn()) {
    Serial.print(LINK_NAME[link]);
    Serial.println(connectedNow ? " device connected" : " device disconnected");
  }
}


// ============================================================================
//  BLUETOOTH LOW ENERGY  (works like the HC-10 module in the old box)
//
//  The HC-10 offered one "characteristic" (FFE1) inside one "service"
//  (FFE0). A device writes to FFE1 to send bytes to the box, and turns on
//  "notifications" on FFE1 to receive bytes from it. This code does the same.
// ============================================================================

#if ENABLE_BLE

// Bytes the BLE device wrote to FFE1 are passed to loop() through a queue,
// because this runs in the Bluetooth background task, not in loop().
void bleReceived(const uint8_t *data, size_t length) {
  for (size_t i = 0; i < length; i++) xQueueSend(bleRxQueue, &data[i], 0);
}

#if NEW_BLE_LIBRARY
// ---- "esp32" board package 4.x (new BLE library) ----

// Set up FFE0/FFE1 and start advertising (making the box findable).
void startBle() {
  bleRxQueue = xQueueCreate(512, sizeof(byte));
  BLE.begin(BLUETOOTH_NAME);
  BLEServer server = BLE.createServer();

  server.onConnect([](BLEServer &s, const BLEConnInfo &conn) {
    bleConnected = true;
    if (debugOn()) {
      Serial.print("Connected to central: ");      // like BleQuizBox did
      Serial.println(conn.getAddress().toString());
    }
  });
  server.onDisconnect([](BLEServer &s, const BLEConnInfo &conn, uint8_t reason) {
    bleConnected = false;
    bleAdvertiseAgain = true;                       // like the HC-10: be ready for the next device
    if (debugOn()) {
      Serial.print("Disconnected from central: ");
      Serial.println(conn.getAddress().toString());
    }
  });

  BLEService service = server.createService(BLEUUID(HC10_SERVICE_UUID));
  bleChar = service.createCharacteristic(
      BLEUUID(HC10_CHAR_UUID),
      BLEProperty::Read | BLEProperty::Write | BLEProperty::WriteNR | BLEProperty::Notify,
      BLEPermission::ReadWriteOpen);
  bleChar.setDescription("HMSoft");                 // the label HC-10/HM-10 modules give FFE1
  bleChar.onWrite([](BLECharacteristic &c, const BLEConnInfo &conn) {
    size_t length = 0;
    const uint8_t *data = c.getValue(&length);
    bleReceived(data, length);
  });
  server.start();

  BLEAdvertising advertising = BLE.getAdvertising();
  advertising.addServiceUUID(BLEUUID(HC10_SERVICE_UUID));
  advertising.setName(BLUETOOTH_NAME);
  advertising.setScanResponse(true);
  advertising.start();
}

// Make the box findable again (after a device disconnects).
void bleAdvertise() {
  BLE.startAdvertising();
}

#else
// ---- "esp32" board package 2.x / 3.x (original BLE library) ----

// Called by the BLE library when a device connects or disconnects.
class QuizBoxServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer *server) override {
    bleConnected = true;
  }
  void onDisconnect(BLEServer *server) override {
    bleConnected = false;
    bleAdvertiseAgain = true;           // like the HC-10: be ready for the next device
  }
  // These two only add the device's address to the debug text (like BleQuizBox did).
  void onConnect(BLEServer *server, esp_ble_gatts_cb_param_t *param) {
    if (debugOn()) {
      Serial.print("Connected to central: ");
      Serial.println(BLEAddress(param->connect.remote_bda).toString().c_str());
    }
  }
  void onDisconnect(BLEServer *server, esp_ble_gatts_cb_param_t *param) {
    if (debugOn()) {
      Serial.print("Disconnected from central: ");
      Serial.println(BLEAddress(param->disconnect.remote_bda).toString().c_str());
    }
  }
};

// Called by the BLE library when the device writes to FFE1.
class QuizBoxCharCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *characteristic) override {
    bleReceived(characteristic->getData(), characteristic->getLength());
  }
};

// Set up FFE0/FFE1 and start advertising (making the box findable).
void startBle() {
  bleRxQueue = xQueueCreate(512, sizeof(byte));
  BLEDevice::init(BLUETOOTH_NAME);
  bleServer = BLEDevice::createServer();
  bleServer->setCallbacks(new QuizBoxServerCallbacks());

  BLEService *service = bleServer->createService(BLEUUID(HC10_SERVICE_UUID));
  bleChar = service->createCharacteristic(
      BLEUUID(HC10_CHAR_UUID),
      BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_WRITE |
      BLECharacteristic::PROPERTY_WRITE_NR | BLECharacteristic::PROPERTY_NOTIFY);
  bleChar->addDescriptor(new BLE2902());               // lets the device turn notifications on
  BLEDescriptor *label = new BLEDescriptor(BLEUUID((uint16_t)0x2901));
  label->setValue("HMSoft");                           // the label HC-10/HM-10 modules give FFE1
  bleChar->addDescriptor(label);
  bleChar->setCallbacks(new QuizBoxCharCallbacks());
  service->start();

  BLEAdvertising *advertising = BLEDevice::getAdvertising();
  advertising->addServiceUUID(BLEUUID(HC10_SERVICE_UUID));
  advertising->setScanResponse(true);
  BLEDevice::startAdvertising();
}

// Make the box findable again (after a device disconnects).
void bleAdvertise() {
  BLEDevice::startAdvertising();
}

#endif  // NEW_BLE_LIBRARY

// Called from loop(): notice connects/disconnects, read what the BLE device
// sent, and make the box findable again after a disconnect.
void serviceBle() {
  updateConnection(LINK_BLE, bleConnected);
  byte c;
  while (xQueueReceive(bleRxQueue, &c, 0) == pdTRUE) receiveByte(LINK_BLE, c);

  // After a disconnect, wait half a second, then advertise again.
  if (bleAdvertiseAgain) {
    bleAdvertiseAgain = false;
    bleDisconnectedAt = millis();
  }
  if (bleDisconnectedAt != 0 && millis() - bleDisconnectedAt >= 500) {
    bleDisconnectedAt = 0;
    if (!bleConnected) bleAdvertise();
  }
}
#endif


// ============================================================================
//  SETUP AND MAIN LOOP
// ============================================================================

void setup() {
  Serial.begin(115200);
#if ENABLE_USB_PC
  // J432 said "hello" to the PC program at power-on. Do the same, before any
  // debug text, so a PC program sees a proper message first.
  // (In the serial monitor this shows up as a couple of odd characters.)
  byte hello = J432_RESET;
  sendMessage(LINK_USB, &hello, 1);
#endif

  for (int chair = 0; chair < NUM_CHAIRS; chair++) {
    pinMode(CHAIR_PINS[chair], INPUT_PULLUP);
  }
  pinMode(RESET_BUTTON_PIN, INPUT_PULLUP);
  if (BUZZER_PIN >= 0) pinMode(BUZZER_PIN, OUTPUT);
  pinMode(LED_PIN, OUTPUT);

  for (int link = 0; link < NUM_LINKS; link++) resetLink(link);

  // Defaults until the tablet / Display Box / PC says otherwise:
  // all 8 chairs in use, and switch closed (pin LOW) = jumped.
  // TODO: check this default against the real seats. J432's "classic" seats
  //       also count as jumped when the pin reads LOW.
  delay(5);  // let the pull-ups settle before the first reading
  for (int chair = 0; chair < NUM_CHAIRS; chair++) {
    chairInUse[chair] = true;
    chairInverted[chair] = false;
    bool low = (digitalRead(CHAIR_PINS[chair]) == LOW);
    pinIsLow[chair] = low;
    rawIsLow[chair] = low;
    rawChangedAt[chair] = millis();
  }
  clearRound();

  // The shuffle in recordNewJumps() is fair even without a random seed;
  // it only has to avoid always checking the same chair first.

#if ENABLE_CLASSIC
  SerialBT.begin(BLUETOOTH_NAME);
#endif
#if ENABLE_BLE
  startBle();
#endif

  Serial.println();
  Serial.print("Quiz Box ready. Bluetooth name: ");
  Serial.println(BLUETOOTH_NAME);
#if ENABLE_BLE
  Serial.println("  BLE: HC-10 style, service FFE0, characteristic FFE1");
#endif
#if ENABLE_CLASSIC
  Serial.println("  Classic: serial port (SPP)");
#endif
}

void loop() {
  // 1. Commands from the tablet / Display Box / PC, and connects / disconnects
#if ENABLE_USB_PC
  while (Serial.available()) receiveByte(LINK_USB, Serial.read());
#endif
#if ENABLE_CLASSIC
  updateConnection(LINK_CLASSIC, SerialBT.hasClient());
  while (SerialBT.available()) receiveByte(LINK_CLASSIC, SerialBT.read());
#endif
#if ENABLE_BLE
  serviceBle();
#endif

  checkResetButton();     // 2. manual reset
  readChairSwitches();    // 3. debounce the seat switches
  updatePractice();       // 4. practice-mode "go!" beep
  recordNewJumps();       // 5. hand out ranks
  autoClearRound();       // 6. clear when everyone is seated again
  updateBeep();           // 7. stop the beep after 100 ms
  printIfChanged();       // 8. debug output on the USB serial monitor

  // 9. Tell everything that's connected (straight away when something
  //    newly connects, so it doesn't have to wait for the heartbeat).
  sendStatusToLinks();
#if ENABLE_BLE
  bleFlush();
#endif
}
