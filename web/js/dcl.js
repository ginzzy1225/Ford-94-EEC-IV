// Data link (DCL) probe: what to send, and how to read what comes back.
//
// Ford's DCL "CART" stream, as documented in doncreat0r/eeciv (MIT): the computer sends 2-byte
// words. Each frame starts with a sync word 00 00, then a frame-ID word, then data words. In each
// word the high nibble of the second byte is a check ("vertical parity"):
//     (lo & 0xF) ^ (lo >> 4) ^ (hi & 0xF) ^ 0xA == hi >> 4
// Random noise passes that check about 1 time in 16; a real stream passes it nearly every time.

export const ECHO_ID = "0000000000018200000083"; // "Echo Module ID" hello
export const GO_CART = "0000000000010400000005"; // start streaming

export function parityOk(lo, hi) {
  return (((lo & 0x0f) ^ (lo >> 4) ^ (hi & 0x0f) ^ 0x0a) & 0x0f) === hi >> 4;
}

// One CART frame as the computer sends it: sync word, frame-ID word, data words. Used by the demo
// and the tests. words = [[lowByte, nibble], ...].
export function makeFrame(id, status, words) {
  const vp = (lo, nib) => ((((lo & 0x0f) ^ (lo >> 4) ^ (nib & 0x0f) ^ 0x0a) & 0x0f) << 4) | (nib & 0x0f);
  const out = [0, 0, status, vp(status, id & 0x0f)];
  for (const [lo, nib] of words) out.push(lo, vp(lo, nib));
  return out;
}

export function hexToBytes(hex) {
  const out = [];
  for (let i = 0; i + 1 < hex.length; i += 2) {
    const b = parseInt(hex.slice(i, i + 2), 16);
    if (Number.isNaN(b)) break;
    out.push(b);
  }
  return out;
}

export function toHex(bytes) {
  return bytes.map((b) => b.toString(16).toUpperCase().padStart(2, "0")).join("");
}

// One line from the Nano that starts with "DCL ".
export function parseDcl(text) {
  const p = text.trim().split(/\s+/);
  if (p[0] !== "DCL") return null;
  switch (p[1]) {
    case "BEGIN": return { type: "BEGIN", op: p[2], baud: Number(p[3]) };
    case "TX": return { type: "TX", baud: Number(p[2]), stop: Number(p[3]), hex: p[4] || "" };
    case "RX": return { type: "RX", ms: Number(p[2]), bytes: hexToBytes(p[3] || "") };
    case "ECHO": return { type: "ECHO", ms: Number(p[2]) };
    case "END": return { type: "END", op: p[2], count: Number(p[3]), status: p[4] };
    default: return null;
  }
}

// Looks for Ford CART frames in received bytes.
export function analyze(bytes) {
  let frames = 0;
  for (let i = 0; i + 3 < bytes.length; i++) {
    if (bytes[i] === 0 && bytes[i + 1] === 0 && parityOk(bytes[i + 2], bytes[i + 3])) frames++;
  }
  // Share of 2-byte words passing the check, at the better of the two alignments, ignoring
  // sync words (00 00).
  let best = 0;
  for (const start of [0, 1]) {
    let ok = 0, n = 0;
    for (let i = start; i + 1 < bytes.length; i += 2) {
      if (bytes[i] === 0 && bytes[i + 1] === 0) continue;
      n++;
      if (parityOk(bytes[i], bytes[i + 1])) ok++;
    }
    if (n) best = Math.max(best, ok / n);
  }
  return { bytes: bytes.length, frames, parity: best, has01: bytes.includes(0x01) };
}

export function looksLikeCart(a) {
  return a.frames >= 2 || (a.bytes >= 20 && a.parity >= 0.8);
}

// The probe, step by step. Listening first (a computer left streaming will show up straight
// away), then the Ford hello, then the start request without a hello, then the hello at other
// speeds. Ford's CART chapter lists 2400, 4800, 9600 and 19200 baud; the hello itself is UART
// mode: 8 data bits, 2 stop bits. extraIfEcho runs only if the hello got an answer
// but no frames followed.
export const PLAN = [
  { label: "Listen at 9600", cmd: "DCL LISTEN 9600 1500" },
  { label: "Listen at 19200", cmd: "DCL LISTEN 19200 1000" },
  { label: "Listen at 4800", cmd: "DCL LISTEN 4800 1000" },
  { label: "Listen at 2400", cmd: "DCL LISTEN 2400 1000" },
  { label: "Ford hello (2400), then stream at 9600", cmd: "DCL CART 9600 3000 3", hello: true },
  // Two other open-source readers skip the hello and send "Go CART" straight away.
  { label: "Start request (no hello), listen at 9600", cmd: "DCL GO 9600 1500 2" },
  { label: "Start request (no hello), listen at 2400", cmd: "DCL GO 2400 1500 2" },
  { label: "Hello at 9600, 2 stop bits", cmd: `DCL SEND 9600 2 1000 ${ECHO_ID}` },
  { label: "Hello at 19200, 2 stop bits", cmd: `DCL SEND 19200 2 1000 ${ECHO_ID}` },
  { label: "Hello at 4800, 2 stop bits", cmd: `DCL SEND 4800 2 1000 ${ECHO_ID}` },
];
export const PLAN_IF_ECHO = [
  { label: "Ford hello, then stream at 19200", cmd: "DCL CART 19200 3000 2", hello: true },
  { label: "Ford hello, then stream at 4800", cmd: "DCL CART 4800 3000 2", hello: true },
  { label: "Ford hello, then stream at 2400", cmd: "DCL CART 2400 3000 2", hello: true },
];

// Longest the Nano can take on a step before we give up on it (ms).
export function stepTimeout(cmd) {
  const p = cmd.split(/\s+/);
  if (p[1] === "LISTEN") return Number(p[3]) + 3000;
  if (p[1] === "SEND") return Number(p[4]) + 3000;
  if (p[1] === "CART") return Number(p[3]) + Number(p[4] || 3) * 1300 + 3000;
  if (p[1] === "GO") return (Number(p[3]) + 300) * Number(p[4] || 2) + 3000;
  return 10000;
}

// Overall answer from the step results ({label, echo, analysis}).
export function verdict(steps) {
  const talking = steps.find((s) => looksLikeCart(s.analysis));
  if (talking) {
    return { kind: "talking", title: "The computer is sending live data",
      text: `Ford data frames came back on "${talking.label}". The data link works. Export this run so the frames can be decoded into rpm, temperatures and so on.` };
  }
  const echo = steps.find((s) => s.echo);
  if (echo) {
    return { kind: "answered", title: "The computer answered the hello",
      text: "It replied to Ford's hello, but no data frames followed at any speed. That's close: export this run and keep it, the bytes it sent are the next clue." };
  }
  const total = steps.reduce((n, s) => n + s.analysis.bytes, 0);
  if (total) {
    return { kind: "noise", title: "Something on the line, nothing recognizable",
      text: `${total} bytes came in, but none look like Ford data. Usually that's the two data wires the wrong way round, or noise. Key OFF, swap A and B, and run it again.` };
  }
  return { kind: "silent", title: "No reply",
    text: "Nothing came back. Key OFF, swap A and B, and run it again. If it's silent both ways: check the ground tie and the meter readings, then try removing the module's 120 ohm resistor. If it's still silent, this computer may not have the data link chip (the label's catalog code will tell)." };
}
