# Jump Judge: ESP32 and new-display update

Jump Judge is a quiz-jumping judge. Each quizzer sits on a seat switch, and when a question is read, the box works out who jumped first, second, third and so on, beeps on the first jump, and shows the order.

This repo updates it in three steps:

| # | Goal | Sketch | Board | Status |
|---|------|--------|-------|--------|
| 1 | Replace the Arduino + HC-10 Bluetooth module **Quiz Box** with an ESP32 that uses its built-in Bluetooth, feeding the Android tablet app | [`Main_Controller_ESP32/`](Main_Controller_ESP32/Main_Controller_ESP32.ino) | ESP32 DevKit | BLE works like the HC-10; Classic Bluetooth and the old J432 PC protocol also work |
| 2 | Keep J432 but drive the new **74HC595** 8-digit display modules | replaced by the ESP32 Display Box | | The Display Box does J432's job with the new displays. A wired Arduino J432 for the new displays is not done. |
| 3 | **Wireless Display Box**: an ESP32 with the two displays that talks to the Quiz Box over Bluetooth, so no tablet is needed | [`Display_Box_ESP32/`](Display_Box_ESP32/Display_Box_ESP32.ino) | ESP32 DevKit | Built and tested by Paul on real hardware |

Everything still to do is in [What still needs to be done](#what-still-needs-to-be-done). In the code, search for `TODO`.

---

## How the pieces fit together

```
                                         ┌──BLE (like the HC-10)──> Android tablet app
  Seat switches ──wires──> QUIZ BOX (ESP32) ──BLE or Classic──> DISPLAY BOX (ESP32) ──> front + back LED displays
                           Main_Controller_ESP32 │                Display_Box_ESP32
                                                 └──USB cable──> JumpJudge PC program (old J432 protocol)
```

The Quiz Box takes one BLE device, one Classic Bluetooth device and the USB cable **at the same time**. So the tablet and the Display Box can both be connected, as long as one uses BLE and the other Classic. If two devices send different settings, the last one wins.

## Folder layout

```
Main_Controller_ESP32/Main_Controller_ESP32.ino   ESP32 Quiz Box
Display_Box_ESP32/Display_Box_ESP32.ino           ESP32 wireless Display Box
BleQuizBox_Arduino/BleQuizBox_Arduino.ino         Original Bluetooth quiz box sketch (unchanged)
J432_Arduino/J432_Arduino.ino                     Original J432 display box sketch (unchanged)
```

Each sketch is in its own folder with a matching name, because the Arduino IDE needs that. It also compiles every `.ino` in a folder together, so two sketches in one folder give "duplicate `setup()`/`loop()`" errors.

## Arduino IDE setup

- **ESP32 sketches:** in Boards Manager, install **"esp32 by Espressif Systems"**. Choose **Tools → Board → ESP32 Dev Module**, and **Tools → Partition Scheme → Huge APP (3MB No OTA/1MB SPIFFS)**. With board package 3.x, BLE and Classic Bluetooth together are too big for the default partition, and the upload fails with "Sketch too big" without this. With 4.x each sketch is about 1.15 MB and just fits the default (88% full), but Huge APP leaves room to grow.
- **Board package version:** the sketches are written for esp32 board package 3.x and 4.x (2.x should work too). Version 4 replaced the BLE library, so the BLE code has a 4.x version and a 3.x version, picked automatically. Both sketches were compile-checked with 4.0.0 (Dec 2026); the 3.x version has not been compiled since the change.
- You need an *original* ESP32 (ESP32-WROOM-32 DevKit) for Classic Bluetooth. The S2, S3, C3 and C6 chips have no Bluetooth Classic: on those, set `ENABLE_CLASSIC` to `0` at the top of the sketch and use BLE only.
- No extra libraries: `BluetoothSerial`, `BLE` and `Preferences` come with the ESP32 core.
- **Original Arduino sketches:** Arduino Uno / Nano. `BleQuizBox_Arduino` is an unfinished experiment and doesn't compile (see the questions below).

**Changing pins:** the pin numbers are near the top of each sketch. Don't use GPIO 6–11 (they're wired to the flash memory). GPIO 34–39 are input only with no pull-up resistor: a seat switch or button to GND needs an external pull-up there, and they can't drive the displays. GPIO 0, 2, 5, 12 and 15 affect start-up: they're fine for switches, but a switch held closed at power-on can stop the board booting.

---

## Quiz Box (`Main_Controller_ESP32`)

Reads the seats, works out the jump order, beeps on the first jump, and sends everything to whatever is connected.

**Connections** (all at once; each can be turned off at the top of the sketch):

| Link | Setting | How it works |
|---|---|---|
| BLE | `ENABLE_BLE` | Acts like the old box's HC-10 module: name **"QuizBox5"**, service `FFE0`, characteristic `FFE1` (read, write, write without response, notify), and the messages pass straight through, at most 20 bytes per packet. One BLE device at a time. When it disconnects, the box advertises again so the next device can connect, just like the HC-10. No PIN, like the HC-10's default. |
| Classic | `ENABLE_CLASSIC` | Bluetooth Classic serial port (SPP), name **"QuizBox5"**, exactly as in the previous version. |
| USB | `ENABLE_USB_PC` | The old J432 PC protocol. At power-on the box sends J432's "hello" (`JJ_RESET`, code 0). The USB port shows debug text until the PC sends a message, then it switches to the protocol. |

Every link understands both message sets, the tablet's (80–90) and J432's (0–10). The box replies to each device in the set that device used. See [Bluetooth protocol](#bluetooth-protocol).

**Wiring:** each switch goes between its pin and GND. No resistors are needed because the internal pull-ups are used.

| Chair | Pin | | Chair | Pin |
|---|---|---|---|---|
| 1 | D13 | | 5 | D26 |
| 2 | D12 * | | 6 | D25 |
| 3 | D14 | | 7 | D33 |
| 4 | D27 | | 8 | D32 |

| Other | Pin |
|---|---|
| Reset button (to GND) | D15 |
| Piezo buzzer (to GND) | D18 (set `BUZZER_PIN = -1` if none) |
| Status LED | D2 (built-in) |

\* D12 is a boot-strapping pin. A switch to GND is fine, but don't add an external pull-up resistor to it or the board won't boot.

If both boxes have a buzzer, the first-jump beep sounds from both. Set `BUZZER_PIN = -1` on the one you don't want to hear.

**Features** (the protocol the tablet sees is unchanged):
- J432's half-second guard: the order can't auto-clear less than 0.5 s after the first jump, so a bouncing switch can't clear the round and hand out ranks again.
- Debounce: each switch has to be steady for 10 ms.
- Sends the moment something changes, plus a 100 ms heartbeat for the tablet's 250 ms timeout.
- Reset button clears once per press. Anyone still standing must sit before they can jump again.
- A changed seat style or mask starts a fresh round. Sending the same value again does nothing.
- Commands for the Display Box: practice mode, reaction times, a "hold" latch for table quizzing, and a "go!" message so the Display Box can beep too.
- Old J432 PC protocol, including J432's habit of holding back a mask change until the latch comes off.

## Wireless Display Box (`Display_Box_ESP32`)

This is the wireless J432. It connects to the Quiz Box in the tablet's place and shows the jump order on two 74HC595 displays: the front display shows chair N at position N, and the back display shows the same mirrored. It keeps the J432 features: the start-up seat check ("ALL UP" / "ALL OFF"), the 20-second stopwatch, practice mode, latch (table quizzing) mode, and the settings menu (hold the button at power-on). The settings are saved in flash.

**Wiring:**

| Signal | Pin |
|---|---|
| DIO, both displays | D32 |
| SCK, both displays | D33 |
| RCK, front display | D25 |
| RCK, back display | D26 |
| Button (to GND) | D27 |
| Piezo buzzer | D18 (set `BUZZER_PIN = -1` if none) |

**Using it:** power on the Quiz Box, then the Display Box. After the test pattern it shows the version screen, **`J432 C`** followed by the mode (J, P or L) and the most jumpers shown (4 or 8), the same as J432. The version stays up while it finds the Quiz Box. If that takes more than one try, it shows `bt Conn` until it connects. Then it runs the seat check.

| Button | Does |
|---|---|
| Tap while someone is standing | Start the 20 s stopwatch |
| Tap while the stopwatch runs | Stop it |
| Tap with everyone seated (latch mode) | Clear the order |
| Hold 1.75 s | Redo the seat check |
| Hold while powering on | Settings: max jumpers 4/8, mode J/P/L |

**Settings at the top of the sketch:**

| Setting | Default | Does |
|---|---|---|
| `STOPWATCH_SCREEN` | `2` | Which screen shows the stopwatch: `1` = front, `2` = back. The other screen keeps showing the jump order. (J432 used the front.) |
| `DIGIT_TIME_US` | `500` | How long each digit is lit. 500 µs = 250 full refreshes a second. Lower is smoother but uses more processor time. |
| `ENABLE_BLE`, `ENABLE_CLASSIC` | `1`, `1` | Which ways it may connect to the Quiz Box. |

**Beeps:** this box beeps on the first jump of every round (like J432), when the stopwatch runs out, and for the practice "go!" (with the new Quiz Box). The Quiz Box beeps too if it has a buzzer.

**How it works:**
- **Connecting:** it tries BLE first, then Classic. So it works with the new Quiz Box (usually over BLE, which connects in a second or two), with the earlier Classic-only Quiz Box, and with any HC-10 style box that speaks the tablet's messages. If the link drops, it reconnects and sends the seat setup again.
- **Seat check:** it reads each seat's switch level from the Quiz Box's status messages, then sends the Quiz Box the seat mask and switch style.
- **Display:** a hardware timer lights the next digit every 500 µs, so every digit gets exactly the same time whatever Bluetooth is doing. That replaced a background task that refreshed about 125 times a second, unevenly, which made the digits flicker.

---

## Bluetooth protocol

The same messages go over BLE (the bytes are passed through `FFE1` like an HC-10), Classic serial (SPP) and USB. Every message is wrapped in **SLIP** framing: it starts and ends with `0xC0`, a real `0xC0` byte is sent as `0xDB 0xDC`, and a real `0xDB` as `0xDB 0xDD`. The first byte is the message type.

### Tablet message set (80–90)

Used by the tablet and the Display Box.

| Code | Name | Direction | Payload |
|---|---|---|---|
| 80 | `JJ_RESET` | tablet → box | none. Box replies with `JJ_VERSION` |
| 81 | `JJ_SETSTYLE` | → box | 1 byte: bit N = chair N+1 switch inverted |
| 82 | `JJ_SETMASK` | → box | 1 byte: bit N = chair N+1 in use |
| 83 | `JJ_SETLATCH` | → box | 0 = off, 1 = freeze (tablet), 2 = hold (Display Box) |
| 85 | `JJ_GETTIMER` | display → box | none. Box replies with `JJ_SETTIMER` |
| 87 | `JJ_SETORDER` | box → | 8 bytes, one per chair (below). Sent on every change, and at least every 100 ms |
| 88 | `JJ_SETTIMER` | box → display | 16 bytes: 2 per chair, high byte first, ms (`0xFFFF` = none) |
| 89 | `JJ_VERSION` | box → tablet | `9, 30, 102, 79` (copied from the first ESP32 version, see TODO) |
| 90 | `JJ_PRACTICE` | display → box | none: beep "go!" after a random 2 to 6 s |
| 90 | `JJ_PRACTICE` | box → display | none: "go!" just sounded. Only sent to a device that asked for practice, so the tablet never gets it |

`JJ_SETORDER` byte for each chair:

```
bit:   7     6          5        4         3 2 1 0
       0   inverted   in use   up now    rank (0 = hasn't jumped)
```

### Old J432 message set (0–10)

What J432 spoke to the JumpJudge PC program, handled the same way J432 did. J432's seat bit order is `ChairBit = {0x80, 0x40, 0x20, 0x10, 0x01, 0x02, 0x04, 0x08}` for chairs 1–8.

| Code | Name | Direction | Payload |
|---|---|---|---|
| 0 | `JJ_RESET` | box → PC | none. Sent once at power-on on USB |
| 1 | `JJ_SETSTYLE` | PC → box | 1 byte, J432 bit order: bit set = classic seat (up when the pin is LOW) |
| 2 | `JJ_SETMASK` | PC → box | 1 byte, J432 bit order: bit set = in use. Held back while the latch is on |
| 3 | `JJ_SETLATCH` | PC → box | 0 = off, anything else = on (new jumps still count, nothing clears) |
| 6 | `JJ_SETSTATE` | box → PC | 1 byte, J432 bit order: bit set = seat up. Sent whenever a seat goes up or down |
| 7 | `JJ_SETORDER` | box → PC | 8 bytes of jump ranks in J432's seat order `{5, 6, 7, 8, 4, 3, 2, 1}`. Sent after `JJ_SETSTATE` unless every seat is down |
| 9 | `JJ_VERSION` | PC → box | none. Box replies `9` + "J432" in display font |

Codes 4, 5, 8 and 10 are ignored, as in J432.

---

## What still needs to be done

### Test on real hardware
- [x] **Quiz Box + Display Box over Classic:** Paul built a pair and they basically worked (Dec 2026).
- [ ] **This version:** flash both boxes again (with the Huge APP partition) and check that they find each other over BLE, the digits no longer flicker, the version screen shows, the stopwatch is on the back screen, and the Display Box beeps on the first jump.
- [ ] **Tablet over BLE:** check that the tablet app finds "QuizBox5" and shows jumps. If the app was paired to the old HC-10 by its address, choose the new box in the app once. The free **nRF Connect** app on a phone shows what the old box advertises, to compare.
- [ ] **Tablet over Classic:** the previous version's way, still there.
- [ ] **PC program over USB:** plug the Quiz Box into the PC and start the JumpJudge program.
- [ ] Watch for seats triggering by themselves. If that happens, raise `DEBOUNCE_MS`.
- [ ] Paul's "couple of mysteries" from the first test: find out what they were.

### Open questions
- [ ] The `JJ_VERSION` reply is `89, 9, 30, 102, 79`. Bytes 2 to 4 are "J", "4", "3" in display font, but byte 1 is the old J432 code 9 and the final "2" is missing. Is that what the tablet expects?
- [ ] Latch meaning: in the first ESP32 version (and so for the tablet), latch **freezes** the order and no new jumps count. In J432 and BleQuizBox, latch only stops auto-clearing and new jumps still count. Both are supported (`1` = freeze, `2` = hold), and the old J432 message set always means hold. Which does the tablet app actually mean?
- [ ] Does the tablet ever send `JJ_GETORDER` (84) and expect a reply?
- [ ] Default seat switch style: the Quiz Box assumes "switch closed (LOW) = jumped" until told otherwise, which matches J432's classic seats. Is that right for all the seats in use?
- [ ] `BleQuizBox_Arduino` is an unfinished experiment: it has two `loop()` functions, uses undefined variables, has a malformed UUID, and uses the ArduinoBLE library rather than an HC-10. It would never have compiled. Is the code that actually ran in the old box somewhere?
- [ ] Which way should each display face? Currently the front display has chair 1 at the right-most digit, and the back is mirrored.
- [ ] Pairing several sets in one building: every Quiz Box is called "QuizBox5", so a Display Box connects to whichever it finds first. A box-number setting would fix that without reflashing.

### Nice to have
- [ ] A wired Arduino J432 for the new 74HC595 displays, if still wanted.
- [ ] Let the tablet use practice mode and reaction times (the Quiz Box supports them).
- [ ] Battery power and enclosures for the ESP32 boxes.

---

## History

- **2017 to 2019:** the original J432 for Arduino with TM1638 displays (JumpJudge protocol 4.3.0 in Mar 2017, 4.3.1 in Apr 2019). Separately, a Bluetooth quiz box for the tablet. Both sketches are in this repo as `J432_Arduino` and `BleQuizBox_Arduino`.
- **Aug 2026:** first ESP32 translation of the Quiz Box (Bluetooth Classic, tablet protocol 80 to 90), and a first 74HC595 display draft whose screen code the Display Box now uses.
- **Nov 2026:** cleanup and completion of both ESP32 sketches.
- **Dec 2026:** after Paul's first hardware test. Quiz Box: BLE that works like the old HC-10 module, alongside Classic; the old J432 PC protocol on USB and Bluetooth. Display Box: hardware-timer display refresh (no flicker), the version screen at start-up like J432, the stopwatch on one screen only (the back by default), beeps on the first jump and the practice "go!", and connecting over BLE or Classic.
