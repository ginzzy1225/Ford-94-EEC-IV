// Data link probe helpers. Run: node --test tests/web/*.test.mjs
import { test } from "node:test";
import assert from "node:assert/strict";
import { parityOk, makeFrame, analyze, looksLikeCart, parseDcl, hexToBytes, toHex, verdict,
  stepTimeout, PLAN, ECHO_ID } from "../../web/js/dcl.js";

test("parity check matches doncreat0r's VPARITY", () => {
  // VPARITY(x, y) = (((x & 0xF) ^ (x >> 4) ^ (y & 0xF) ^ 0xA) << 4) | (y & 0xF)
  for (let lo = 0; lo < 256; lo += 7) {
    for (let nib = 0; nib < 16; nib++) {
      const hi = ((((lo & 0xf) ^ (lo >> 4) ^ nib ^ 0xa) & 0xf) << 4) | nib;
      assert.ok(parityOk(lo, hi));
      assert.ok(!parityOk(lo, hi ^ 0x10));
    }
  }
  assert.ok(!parityOk(0, 0), "a sync word never passes, so it can't be mistaken for data");
  // Ford's worked example (CART chapter, figure 7-18): word 252F, parity nibble 2.
  assert.ok(parityOk(0x2f, 0x25));
  assert.ok(!parityOk(0x2f, 0x35));
});

test("a real-looking stream is recognized", () => {
  let bytes = [];
  for (let id = 0; id < 6; id++) bytes = bytes.concat(makeFrame(id, 0x40, [[0x12, 3], [0x34, 5]]));
  const a = analyze(bytes);
  assert.equal(a.frames, 6);
  assert.equal(a.parity, 1);
  assert.ok(looksLikeCart(a));
});

test("the simulated Nano's stream is recognized", () => {
  // Copied from tests/firmware output (the firmware sim's pretend computer).
  const a = analyze(hexToBytes("000040E012A33485000040F112A33485000040C212A33485"));
  assert.ok(a.frames >= 2 && looksLikeCart(a));
});

test("noise is not mistaken for data", () => {
  let seed = 7;
  const rnd = () => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) & 0xff;
  const noise = Array.from({ length: 400 }, rnd);
  const a = analyze(noise);
  assert.ok(a.parity < 0.3, `parity ${a.parity}`);
  assert.ok(!looksLikeCart(a));
  assert.ok(!looksLikeCart(analyze([0xff, 0xff, 0xff, 0xfe, 0x00])));
  assert.ok(!looksLikeCart(analyze([])));
});

test("Nano probe lines parse", () => {
  assert.deepEqual(parseDcl("DCL BEGIN CART 9600"), { type: "BEGIN", op: "CART", baud: 9600 });
  assert.deepEqual(parseDcl(`DCL TX 2400 2 ${ECHO_ID}`), { type: "TX", baud: 2400, stop: 2, hex: ECHO_ID });
  assert.deepEqual(parseDcl("DCL RX 65 01A0"), { type: "RX", ms: 65, bytes: [0x01, 0xa0] });
  assert.deepEqual(parseDcl("DCL ECHO 65"), { type: "ECHO", ms: 65 });
  assert.deepEqual(parseDcl("DCL END CART 153 DONE"), { type: "END", op: "CART", count: 153, status: "DONE" });
  assert.equal(parseDcl("K 500 0 0"), null);
  assert.equal(toHex([0, 1, 0xab]), "0001AB");
});

test("verdicts", () => {
  const step = (bytes, echo = false) => ({ label: "x", echo, analysis: analyze(bytes) });
  assert.equal(verdict([step([]), step([])]).kind, "silent");
  assert.equal(verdict([step([0xff, 0x13, 0x77])]).kind, "noise");
  assert.equal(verdict([step([0x01], true)]).kind, "answered");
  const frames = [...makeFrame(0, 0x40, [[1, 2]]), ...makeFrame(1, 0x40, [[1, 2]])];
  assert.equal(verdict([step([]), step(frames, true)]).kind, "talking");
});

test("every plan step has a sensible time limit and a valid command", () => {
  for (const s of PLAN) {
    assert.match(s.cmd, /^DCL (LISTEN|SEND|CART|GO) \d+ /);
    const t = stepTimeout(s.cmd);
    assert.ok(t > 1000 && t < 20000, `${s.cmd} -> ${t}`);
  }
});
