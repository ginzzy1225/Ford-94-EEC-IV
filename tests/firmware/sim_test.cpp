// Runs the real arduino/eec_bridge sketch on a PC against a pretend engine computer.
// Build and run: sh tests/firmware/run.sh
#include "Arduino.h"
#include "AltSoftSerial.h"

unsigned long long sim_us = 0;
int sim_pins[20];
SimSerial Serial;
SimEec sim_eec;

#include "../../arduino/eec_bridge/eec_bridge.ino"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); failures++; } else printf("ok   %s\n", msg); } while (0)

static void reset(bool answers) {
  sim_us = 0;
  memset(sim_pins, 0, sizeof(sim_pins));
  sim_pins[2] = 1;  // STO idle (pulled up)
  Serial = SimSerial();
  sim_eec = SimEec();
  sim_eec.answers = answers;
  dclOpen = dclBusy = dclAbort = false;
  stiOn = false;
  lineLen = 0;
  setup();
}

// Sends a command and runs the sketch for `ms` of fake time. Returns output minus keepalives.
static std::string run(const std::string &cmd, unsigned long ms) {
  Serial.out.clear();
  Serial.pending.push_back({(unsigned long)(sim_us / 1000), cmd + "\n"});
  unsigned long long end = sim_us + ms * 1000ULL;
  while (sim_us < end) loop();
  std::string kept, rest = Serial.out;
  size_t i;
  while ((i = rest.find("\r\n")) != std::string::npos) {
    std::string l = rest.substr(0, i);
    rest = rest.substr(i + 2);
    if (l.rfind("K ", 0) != 0) kept += l + "\n";
  }
  return kept;
}
static bool has(const std::string &s, const char *x) { return s.find(x) != std::string::npos; }

int main() {
  reset(true);
  CHECK(has(Serial.out, "EECBRIDGE 1.1 DCL"), "banner says 1.1 with DCL");
  CHECK(sim_pins[7] == 0, "MAX485 driver off at start-up");

  std::string o = run("DCL CART 9600 500", 4000);
  printf("--- CART, computer answers:\n%s", o.c_str());
  CHECK(has(o, "DCL BEGIN CART 9600"), "CART begins");
  CHECK(has(o, "DCL TX 2400 2 0000000000018200000083"), "sends Echo Module ID at 2400 8N2");
  CHECK(has(o, "DCL ECHO"), "sees the 01 answer");
  CHECK(has(o, "DCL TX 2400 2 0000000000010400000005"), "sends Go CART");
  CHECK(has(o, "DCL RX") && has(o, "0000"), "receives CART frames at 9600");
  CHECK(has(o, "DCL END CART") && has(o, " DONE"), "ends DONE");
  CHECK(sim_eec.deViolations == 0, "never sent with the driver off");
  CHECK(sim_pins[7] == 0, "driver off afterwards");

  reset(false);
  o = run("DCL CART 9600 500 2", 4000);
  printf("--- CART, silent computer:\n%s", o.c_str());
  CHECK(has(o, "NOECHO"), "silent computer gives NOECHO");
  int tx = 0;
  for (size_t p = 0; (p = o.find("DCL TX", p)) != std::string::npos; p++) tx++;
  CHECK(tx == 2, "tries the hello twice");
  CHECK(!has(o, "0000000000010400000005"), "no Go CART without an answer");

  reset(true);
  sim_eec.answersHello = false;
  o = run("DCL CART 9600 500 2", 4000);
  CHECK(has(o, "NOECHO"), "a computer that ignores the hello fails the CART step...");
  o = run("DCL GO 9600 500", 2000);
  printf("--- GO, computer ignores the hello:\n%s", o.c_str());
  CHECK(has(o, "DCL TX 2400 2 0000000000010400000005") && has(o, "DCL RX"), "...but GO gets it streaming");
  CHECK(has(o, "DCL END GO") && has(o, " DONE") && sim_pins[7] == 0, "GO ends with the driver off");

  reset(false);
  o = run("DCL GO 9600 300 2", 2000);
  int gotx = 0;
  for (size_t p = 0; (p = o.find("DCL TX", p)) != std::string::npos; p++) gotx++;
  CHECK(gotx == 2 && has(o, "DCL END GO 0 DONE"), "GO on a silent computer tries twice and ends");

  reset(false);
  o = run("DCL LISTEN 19200 300", 600);
  CHECK(has(o, "DCL BEGIN LISTEN 19200") && has(o, "DCL END LISTEN 0 DONE"), "listen on a silent line");

  reset(true);
  o = run("DCL SEND 9600 2 100 0000 01 82", 400);
  CHECK(has(o, "DCL TX 9600 2 00000182"), "SEND parses spaced hex");
  CHECK(has(o, "DCL END SEND 0 DONE"), "SEND ends");

  reset(false);
  Serial.out.clear();
  Serial.pending.push_back({0, "DCL LISTEN 9600 20000\n"});
  Serial.pending.push_back({200, "PING\n"});
  Serial.pending.push_back({300, "DCL LISTEN 9600 10\n"});
  Serial.pending.push_back({400, "STI 0\n"});
  Serial.pending.push_back({500, "DCL STOP\n"});
  while (sim_us < 900000ULL) loop();
  o = Serial.out;
  CHECK(has(o, "PONG"), "answers PING while listening");
  CHECK(has(o, "ERR BUSY DCL LISTEN 9600 10"), "refuses a second probe while busy");
  CHECK(has(o, "OK STI 0"), "STI commands still work while listening");
  CHECK(has(o, "DCL END LISTEN 0 STOPPED"), "DCL STOP ends a long listen early");

  reset(true);
  o = run("DCL CART 99 500", 100);
  CHECK(has(o, "ERR DCL CART 99 500"), "rejects a silly speed");
  o = run("DCL SEND 9600 1 100 0G", 100);
  CHECK(has(o, "ERR DCL SEND"), "rejects bad hex");
  o = run("STI 1", 50);
  CHECK(has(o, "OK STI 1") && sim_pins[3] == 1, "STI still works");

  printf(failures ? "\n%d FAILED\n" : "\nall passed\n", failures);
  return failures ? 1 : 0;
}
