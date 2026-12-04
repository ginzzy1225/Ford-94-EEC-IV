// EEC-IV self-test bridge: USB serial <-> Ford EEC-IV self-test connector.
//
// Turns a 5 V Arduino Nano (or Uno) into a code reader for 1984-1995 Ford EEC-IV engine
// computers, built for a 1994 E-350 motorhome chassis with the 7.5L (460).
//
// The EEC-IV reports its fault codes as pulses: during a self-test it pulls the Self-Test
// Output (STO) line to ground in groups (3 pulses, pause, 2 pulses... = code 32x). A self-test
// starts when the Self-Test Input (STI) line is grounded. This sketch:
//   - grounds STI on command, through optocoupler U2 (so the Nano never touches STI directly)
//   - watches STO through optocoupler U1 and timestamps every change in milliseconds
//   - (1.1) probes the computer's data link (DCL) through a MAX485 module, to find out whether
//     this computer will send live data. It only sends "hello" requests; it can't change the
//     computer's programming.
// The laptop / tablet does all the decoding.
//
// Needs the AltSoftSerial library (Arduino IDE: Tools > Manage Libraries > "AltSoftSerial").
//
// Wiring (see docs/wiring.md):
//   D2  <- U1 phototransistor collector (U1 emitter to Nano GND). Low = STO active.
//   D3  -> 470R -> U2 LED anode (U2 LED cathode to Nano GND). High = ground STI.
//   5V  -> 470R -> U1 LED anode; U1 LED cathode -> 1N4148 anode; diode cathode -> STO wire
//   U2 phototransistor collector -> 470R -> STI wire; U2 emitter -> SIG RTN wire
//   Nano GND -> SIG RTN wire (the same wire)
//   MAX485 (optional, data link): RO -> D8, DI -> D9, RE+DE -> D7, A/B -> data wires 914/915
//
// USB protocol, 115200 baud, one line per message:
//   Nano -> laptop
//     EECBRIDGE 1.1 DCL       on reset
//     E <ms> <0|1>            STO changed; 1 = active (EEC pulling it low)
//     K <ms> <0|1> <sti>      keepalive every 500 ms: current STO state and STI (0/1)
//     OK STI <0|1>            reply to STI command
//     PONG                    reply to PING
//     WARN STI TIMEOUT        STI was released automatically (see STI_MAX_MS)
//     ERR <line>              unknown or malformed command
//     ERR BUSY <line>         command refused while a data-link probe runs (send DCL STOP)
//   laptop -> Nano
//     STI 1 / STI 0           ground / release the self-test input
//     PING
//
// Data-link probe (MAX485). Times are ms since the probe step started; bytes are hex:
//   laptop -> Nano
//     DCL LISTEN <baud> <ms>                    listen only
//     DCL SEND <baud> <stop 1|2> <ms> <hex...>  send bytes (e.g. 0000000000018200000083), then listen
//     DCL CART <baud> <ms> [tries]              Ford hello at 2400 baud, 2 stop bits ("Echo Module
//                                               ID"); if the computer answers 01, ask it to start
//                                               streaming ("Go CART") and listen at <baud>
//     DCL GO <baud> <ms> [tries]                send "Go CART" straight away (no hello) at 2400
//                                               baud, 2 stop bits, then listen at <baud>; the way
//                                               babroval/ford-eec-iv-diagnostic and
//                                               flxkrmr/eec-iv-reader-arduino start the link
//     DCL STOP                                  end the step in progress
//   Nano -> laptop
//     DCL BEGIN <op> <baud>
//     DCL TX <baud> <stop> <hex...>
//     DCL RX <ms> <hex...>                      up to 16 bytes per line
//     DCL ECHO <ms>                             the computer answered the hello (sent 01)
//     DCL END <op> <bytes received> <DONE|NOECHO|STOPPED>
//
// The handshake bytes come from doncreat0r/eeciv (MIT license, (c) Dmitry Bobrik), a working
// Ford DCL reader: https://github.com/doncreat0r/eeciv

#include <AltSoftSerial.h>

const uint8_t STO_PIN = 2;
const uint8_t STI_PIN = 3;
const uint8_t DCL_DE_PIN = 7;  // MAX485 RE+DE: low = listen, high = talk
const long USB_BAUD = 115200;
const unsigned long DEBOUNCE_MS = 3;
const unsigned long KEEPALIVE_MS = 500;
// Never leave the self-test input grounded by accident (e.g. the laptop went to sleep).
const unsigned long STI_MAX_MS = 10UL * 60UL * 1000UL;
const unsigned long DCL_MAX_LISTEN_MS = 60000UL;
const uint8_t DCL_MAX_TX = 40;

// Ford DCL frames, from doncreat0r/eeciv (Diag324.c).
const uint8_t DCL_ECHO_ID[11] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x82, 0x00, 0x00, 0x00, 0x83};
const uint8_t DCL_GO_CART[11] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x04, 0x00, 0x00, 0x00, 0x05};

AltSoftSerial dcl;  // always RX = D8, TX = D9 on a Nano
bool dclOpen = false;
long dclBaud = 0;
bool dclBusy = false;
bool dclAbort = false;

bool stoActive = false;      // debounced state
bool rawLast = false;
unsigned long rawChangedAt = 0;
unsigned long lastKeepalive = 0;
bool stiOn = false;
unsigned long stiOnAt = 0;
char line[128];
uint8_t lineLen = 0;

void handleLine();

bool readSto() { return digitalRead(STO_PIN) == LOW; }

void setSti(bool on) {
  stiOn = on;
  stiOnAt = millis();
  digitalWrite(STI_PIN, on ? HIGH : LOW);
}

void printHex(uint8_t b) {
  const char *digits = "0123456789ABCDEF";
  Serial.print(digits[b >> 4]);
  Serial.print(digits[b & 0x0F]);
}

// STO edges, keepalive, STI safety timer and USB commands. Runs from loop() and also while a
// data-link probe is listening, so the line and the STI timer are never left unattended.
void service() {
  unsigned long now = millis();

  bool raw = readSto();
  if (raw != rawLast) {
    rawLast = raw;
    rawChangedAt = now;
  }
  if (raw != stoActive && now - rawChangedAt >= DEBOUNCE_MS) {
    stoActive = raw;
    digitalWrite(LED_BUILTIN, stoActive ? HIGH : LOW);  // the Nano's LED flashes the codes too
    Serial.print(F("E "));
    Serial.print(rawChangedAt);  // time the change started, not when the debounce finished
    Serial.print(' ');
    Serial.println(stoActive ? 1 : 0);
  }

  if (now - lastKeepalive >= KEEPALIVE_MS) {
    lastKeepalive = now;
    Serial.print(F("K "));
    Serial.print(now);
    Serial.print(' ');
    Serial.print(stoActive ? 1 : 0);
    Serial.print(' ');
    Serial.println(stiOn ? 1 : 0);
  }

  if (stiOn && now - stiOnAt >= STI_MAX_MS) {
    setSti(false);
    Serial.println(F("WARN STI TIMEOUT"));
  }

  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (lineLen) handleLine();
    } else if (lineLen < sizeof(line) - 1) {
      line[lineLen++] = c;
    }
  }
}

// ------------------------------------------------------------------------------- data link
void dclTalk(bool on) { digitalWrite(DCL_DE_PIN, on ? HIGH : LOW); }

void dclUse(long baud) {
  if (dclOpen && dclBaud == baud) return;
  if (dclOpen) dcl.end();
  dcl.begin(baud);
  dclOpen = true;
  dclBaud = baud;
}

void dclClose() {
  dclTalk(false);
  if (dclOpen) dcl.end();
  dclOpen = false;
  dclBaud = 0;
}

// Sends bytes at the current speed. Two stop bits = one extra idle bit after each byte.
void dclSend(const uint8_t *bytes, uint8_t n, uint8_t stopBits) {
  unsigned int bitUs = (unsigned int)(1000000L / dclBaud);
  dclTalk(true);
  delayMicroseconds(bitUs);  // let the driver settle with the line idle (high)
  for (uint8_t i = 0; i < n; i++) {
    dcl.write(bytes[i]);
    if (stopBits == 2) {
      dcl.flushOutput();
      delayMicroseconds(bitUs);
    }
  }
  dcl.flushOutput();  // waits for the last stop bit
  dclTalk(false);
  dcl.flushInput();
  Serial.print(F("DCL TX "));
  Serial.print(dclBaud);
  Serial.print(' ');
  Serial.print(stopBits);
  Serial.print(' ');
  for (uint8_t i = 0; i < n; i++) printHex(bytes[i]);
  Serial.println();
}

// Listens for up to ms, reporting every byte. Returns early (true) if waitFor >= 0 arrives.
bool dclListen(unsigned long ms, unsigned long t0, int waitFor, unsigned int &count) {
  uint8_t chunk[16];
  uint8_t n = 0;
  unsigned long chunkAt = 0, lastByteAt = 0;
  bool matched = false;
  unsigned long start = millis();
  while (!dclAbort && millis() - start < ms && !matched) {
    service();
    while (dcl.available() && n < sizeof(chunk)) {
      uint8_t b = dcl.read();
      if (n == 0) chunkAt = millis() - t0;
      chunk[n++] = b;
      count++;
      lastByteAt = millis();
      if (waitFor >= 0 && b == waitFor) {
        matched = true;
        break;
      }
    }
    if (n && (n == sizeof(chunk) || matched || millis() - lastByteAt > 20)) {
      Serial.print(F("DCL RX "));
      Serial.print(chunkAt);
      Serial.print(' ');
      for (uint8_t i = 0; i < n; i++) printHex(chunk[i]);
      Serial.println();
      n = 0;
    }
  }
  if (n) {
    Serial.print(F("DCL RX "));
    Serial.print(chunkAt);
    Serial.print(' ');
    for (uint8_t i = 0; i < n; i++) printHex(chunk[i]);
    Serial.println();
  }
  return matched;
}

void dclEnd(const __FlashStringHelper *op, unsigned int count, const __FlashStringHelper *status) {
  dclClose();
  Serial.print(F("DCL END "));
  Serial.print(op);
  Serial.print(' ');
  Serial.print(count);
  Serial.print(' ');
  Serial.println(dclAbort ? F("STOPPED") : status);
  dclBusy = false;
  dclAbort = false;
}

void dclBegin(const __FlashStringHelper *op, long baud) {
  dclBusy = true;
  dclAbort = false;
  Serial.print(F("DCL BEGIN "));
  Serial.print(op);
  Serial.print(' ');
  Serial.println(baud);
}

bool okBaud(long b) { return b >= 1200 && b <= 57600; }

int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

// "DCL ..." commands. args points just past "DCL ".
void handleDcl(char *args, const char *original) {
  char *op = strtok(args, " ");
  if (!op) {
    Serial.print(F("ERR "));
    Serial.println(original);
    return;
  }
  if (strcmp(op, "STOP") == 0) {
    Serial.println(F("OK DCL STOP"));
    return;
  }
  char *a1 = strtok(NULL, " ");
  char *a2 = strtok(NULL, " ");
  long baud = a1 ? atol(a1) : 0;
  unsigned int count = 0;

  if (strcmp(op, "LISTEN") == 0 && okBaud(baud) && a2) {
    unsigned long ms = min((unsigned long)atol(a2), DCL_MAX_LISTEN_MS);
    dclBegin(F("LISTEN"), baud);
    unsigned long t0 = millis();
    dclUse(baud);
    dclListen(ms, t0, -1, count);
    dclEnd(F("LISTEN"), count, F("DONE"));
  } else if (strcmp(op, "SEND") == 0 && okBaud(baud) && a2) {
    uint8_t stopBits = atoi(a2) == 2 ? 2 : 1;
    char *a3 = strtok(NULL, " ");
    unsigned long ms = a3 ? min((unsigned long)atol(a3), DCL_MAX_LISTEN_MS) : 0;
    uint8_t bytes[DCL_MAX_TX];
    uint8_t n = 0;
    for (char *tok = strtok(NULL, " "); tok; tok = strtok(NULL, " ")) {
      for (char *p = tok; p[0] && p[1] && n < DCL_MAX_TX; p += 2) {
        int hi = hexVal(p[0]), lo = hexVal(p[1]);
        if (hi < 0 || lo < 0) {
          Serial.print(F("ERR "));
          Serial.println(original);
          return;
        }
        bytes[n++] = (hi << 4) | lo;
      }
    }
    if (!a3 || n == 0) {
      Serial.print(F("ERR "));
      Serial.println(original);
      return;
    }
    dclBegin(F("SEND"), baud);
    unsigned long t0 = millis();
    dclUse(baud);
    dclSend(bytes, n, stopBits);
    dclListen(ms, t0, -1, count);
    dclEnd(F("SEND"), count, F("DONE"));
  } else if (strcmp(op, "CART") == 0 && okBaud(baud) && a2) {
    unsigned long ms = min((unsigned long)atol(a2), DCL_MAX_LISTEN_MS);
    char *a3 = strtok(NULL, " ");
    int tries = a3 ? constrain(atoi(a3), 1, 10) : 3;
    dclBegin(F("CART"), baud);
    unsigned long t0 = millis();
    bool echo = false;
    for (int i = 0; i < tries && !echo && !dclAbort; i++) {
      dclUse(2400);
      dclSend(DCL_ECHO_ID, sizeof(DCL_ECHO_ID), 2);
      echo = dclListen(1000, t0, 0x01, count);
    }
    if (!echo) {
      dclEnd(F("CART"), count, F("NOECHO"));
      return;
    }
    Serial.print(F("DCL ECHO "));
    Serial.println(millis() - t0);
    dclSend(DCL_GO_CART, sizeof(DCL_GO_CART), 2);
    dclUse(baud);  // switch right away: the computer starts streaming at the new speed
    dclListen(ms, t0, -1, count);
    dclEnd(F("CART"), count, F("DONE"));
  } else if (strcmp(op, "GO") == 0 && okBaud(baud) && a2) {
    unsigned long ms = min((unsigned long)atol(a2), DCL_MAX_LISTEN_MS);
    char *a3 = strtok(NULL, " ");
    int tries = a3 ? constrain(atoi(a3), 1, 10) : 2;
    dclBegin(F("GO"), baud);
    unsigned long t0 = millis();
    for (int i = 0; i < tries && count == 0 && !dclAbort; i++) {
      dclUse(2400);
      dclSend(DCL_GO_CART, sizeof(DCL_GO_CART), 2);
      dclUse(baud);
      dclListen(ms, t0, -1, count);
    }
    dclEnd(F("GO"), count, F("DONE"));
  } else {
    Serial.print(F("ERR "));
    Serial.println(original);
  }
}

void handleLine() {
  line[lineLen] = 0;
  char original[sizeof(line)];
  strcpy(original, line);
  lineLen = 0;  // ready for the next line (service() may read more while a probe runs)

  if (strcmp(original, "STI 1") == 0) {
    setSti(true);
    Serial.println(F("OK STI 1"));
  } else if (strcmp(original, "STI 0") == 0) {
    setSti(false);
    Serial.println(F("OK STI 0"));
  } else if (strcmp(original, "PING") == 0) {
    Serial.println(F("PONG"));
  } else if (strcmp(original, "DCL STOP") == 0 && dclBusy) {
    dclAbort = true;
  } else if (strncmp(original, "DCL ", 4) == 0) {
    if (dclBusy) {
      Serial.print(F("ERR BUSY "));
      Serial.println(original);
    } else {
      // Not on the stack: handleLine can run again (nested) while a probe listens.
      static char args[sizeof(line)];
      strcpy(args, original + 4);
      handleDcl(args, original);
    }
  } else if (original[0]) {
    Serial.print(F("ERR "));
    Serial.println(original);
  }
}

void setup() {
  pinMode(STO_PIN, INPUT_PULLUP);
  pinMode(STI_PIN, OUTPUT);
  pinMode(DCL_DE_PIN, OUTPUT);
  dclTalk(false);  // the MAX485 never drives the data wires unless a probe is sending
  pinMode(LED_BUILTIN, OUTPUT);
  setSti(false);
  Serial.begin(USB_BAUD);
  stoActive = rawLast = readSto();
  Serial.println(F("EECBRIDGE 1.1 DCL"));
}

void loop() {
  service();
}
