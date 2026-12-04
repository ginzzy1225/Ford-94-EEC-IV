// Stand-in for the AltSoftSerial library, wired to a pretend engine computer on the data link.
// The pretend computer behaves like the one doncreat0r/eeciv talks to: it answers the "Echo
// Module ID" hello at 2400 baud with 01, and after "Go CART" streams frames at 9600 baud.
#pragma once
#include "Arduino.h"

struct SimEec {
  bool answers = true;         // false = a computer without the data link
  bool answersHello = true;    // false = ignores the hello but still starts on Go CART
  bool streaming = false;
  long streamBaud = 9600;
  std::vector<uint8_t> heard;  // bytes the Nano sent, as received on the wire
  std::vector<long> heardBaud;
  struct Reply { unsigned long long us; uint8_t b; long baud; };
  std::vector<Reply> replies;  // what the computer puts on the wire, and at what speed
  unsigned long long nextFrameUs = 0;
  uint8_t frameId = 0;
  int deViolations = 0;        // bytes sent while the MAX485 driver was off

  static uint8_t vp(uint8_t lo, uint8_t nib) {
    return (uint8_t)((((lo & 0x0F) ^ (lo >> 4) ^ (nib & 0x0F) ^ 0x0A) << 4) | (nib & 0x0F));
  }
  bool endsWith(const uint8_t *f, size_t n) {
    if (heard.size() < n) return false;
    return memcmp(&heard[heard.size() - n], f, n) == 0;
  }
  void onByte(uint8_t b, long baud, bool driverOn) {
    if (!driverOn) deViolations++;
    heard.push_back(b);
    heardBaud.push_back(baud);
    static const uint8_t echo[11] = {0, 0, 0, 0, 0, 0x01, 0x82, 0, 0, 0, 0x83};
    static const uint8_t go[11] = {0, 0, 0, 0, 0, 0x01, 0x04, 0, 0, 0, 0x05};
    if (!answers || baud != 2400) return;
    if (answersHello && endsWith(echo, 11)) replies.push_back({sim_us + 15000, 0x01, 2400});
    if (endsWith(go, 11)) { streaming = true; nextFrameUs = sim_us + 30000; }
  }
  // Frame: sync word 00 00, frame-ID word, two data words; each word's high nibble is parity.
  void stream(long listeningBaud) {
    if (!streaming || listeningBaud != streamBaud) return;
    while (nextFrameUs <= sim_us) {
      uint8_t status = 0x40, d1 = 0x12, d2 = 0x34;
      uint8_t bytes[10] = {0, 0, status, vp(status, frameId), d1, vp(d1, 0x3), d2, vp(d2, 0x5), 0, 0};
      for (int i = 0; i < 8; i++) replies.push_back({nextFrameUs + i * 1000, bytes[i], streamBaud});
      frameId = (frameId + 1) & 0x0F;
      nextFrameUs += 25000;
    }
  }
};
extern SimEec sim_eec;

class AltSoftSerial {
 public:
  long baud = 0;
  bool open = false;
  std::vector<uint8_t> rx;
  void begin(long b) { baud = b; open = true; rx.clear(); }
  void end() { open = false; rx.clear(); }
  void write(uint8_t b) {
    sim_us += 10000000ULL / baud;  // one byte, 10 bits
    sim_eec.onByte(b, baud, sim_pins[7] == 1);
  }
  void flushOutput() {}
  void flushInput() { pump(); rx.clear(); }
  void pump() {
    sim_eec.stream(baud);
    for (auto it = sim_eec.replies.begin(); it != sim_eec.replies.end();) {
      if (it->us <= sim_us) {
        // Heard only while listening (driver off) at the speed it was sent.
        if (open && baud == it->baud && sim_pins[7] == 0) rx.push_back(it->b);
        it = sim_eec.replies.erase(it);
      } else ++it;
    }
  }
  int available() { pump(); return (int)rx.size(); }
  int read() { if (rx.empty()) return -1; uint8_t b = rx[0]; rx.erase(rx.begin()); return b; }
};
