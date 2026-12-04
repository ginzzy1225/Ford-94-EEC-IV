// Just enough of the Arduino API to run arduino/eec_bridge on a PC. Time is fake: every call to
// millis() moves the clock forward a little, so the sketch's waiting loops make progress.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#define HIGH 1
#define LOW 0
#define INPUT 0
#define OUTPUT 1
#define INPUT_PULLUP 2
#define LED_BUILTIN 13

class __FlashStringHelper;
#define F(x) (reinterpret_cast<const __FlashStringHelper *>(x))

extern unsigned long long sim_us;
extern int sim_pins[20];
inline unsigned long millis() { sim_us += 50; return (unsigned long)(sim_us / 1000); }
inline void delayMicroseconds(unsigned int us) { sim_us += us; }
inline int digitalRead(uint8_t p) { return sim_pins[p]; }
inline void digitalWrite(uint8_t p, int v) { sim_pins[p] = v; }
inline void pinMode(uint8_t, int) {}
template <class A, class B> auto min(A a, B b) -> decltype(a < b ? a : b) { return a < b ? a : b; }
#define constrain(x, lo, hi) ((x) < (lo) ? (lo) : ((x) > (hi) ? (hi) : (x)))

// USB serial: input lines are released at given times; output is collected.
struct SimSerial {
  std::string out;
  std::vector<std::pair<unsigned long, std::string>> pending;  // (release at ms, text)
  std::string in;
  void begin(long) {}
  void feed() {
    unsigned long now = (unsigned long)(sim_us / 1000);
    for (auto it = pending.begin(); it != pending.end();) {
      if (it->first <= now) { in += it->second; it = pending.erase(it); } else ++it;
    }
  }
  int available() { feed(); return (int)in.size(); }
  int read() { if (in.empty()) return -1; char c = in[0]; in.erase(0, 1); return (unsigned char)c; }
  void print(const char *s) { out += s; }
  void print(const __FlashStringHelper *s) { out += reinterpret_cast<const char *>(s); }
  void print(char c) { out += c; }
  void print(int v) { out += std::to_string(v); }
  void print(unsigned int v) { out += std::to_string(v); }
  void print(long v) { out += std::to_string(v); }
  void print(unsigned long v) { out += std::to_string(v); }
  template <class T> void println(T v) { print(v); out += "\r\n"; }
  void println() { out += "\r\n"; }
};
extern SimSerial Serial;
