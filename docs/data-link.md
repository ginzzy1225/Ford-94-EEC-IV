# The data link (DCL): what's known, and how far to take it

The engine computer's data link is the two-wire connection on tan/orange (914) and pink/light blue (915) in the self-test connector. Ford calls the protocol DCL (Data Communication Link), and the chip mode that speaks it CART. This page collects what's known about it and lays out the plan for exploring it. Whether the van's computer actually has it is still open: the **Data link probe** screen answers that ([plan-android-tablet.md](plan-android-tablet.md), Gate 2).

## Sources

| Source | What it gives | Use |
|---|---|---|
| Ford Electronics Division, *EEC-IV 806X* manual, Chapter 7, "Custom Asynchronous Receiver/Transmitter Software Design Information" (38-page scan in [mercury64/eec-iv-reader-arduino](https://github.com/mercury64/eec-iv-reader-arduino/tree/master/documentation), file "CART Software Design.pdf") | The chip and the wire format: framing, timing, speeds, parity, modes | Ford's document; read it there, don't copy it here |
| [doncreat0r/eeciv](https://github.com/doncreat0r/eeciv) (MIT) | Working reader: hello, start request, command words, value map | Our handshake comes from here |
| [babroval/ford-eec-iv-diagnostic](https://github.com/babroval/ford-eec-iv-diagnostic) (MIT) | Working scanner, captured traffic, command words, value names | Decoding |
| [flxkrmr/eec-iv-reader-arduino](https://github.com/flxkrmr/eec-iv-reader-arduino) (no license) | Arduino reader: status-slot meanings, code reads, key-on test and live values over the link | Reference only |
| Ford's DCL protocol description (strategy document "LHBH1", per EECTuning) | The command set, including the load/execute functions | Not public. Ask on EECTuning |

## What Ford's chapter establishes

Summarized in my own words.

- **Where it lives.** The CART is part of the **81C62 (RAM/CART)** or **81C65 (RAM/CART/DUCE)** chip next to the 8061/8065 processor. A computer without one of these has no data link, whatever its wiring. The CART runs from its own **4.9152 MHz crystal**. Board-level clues: a chip marked 81C62 or 81C65, or a crystal marked 4.9152 (many chips carry Ford part numbers instead, so absence proves nothing).
- **Two modes.** *CART mode* is the data link proper. *UART mode* is plain serial: 8 data bits and **2 stop bits**, half duplex, used for the "hello" before CART starts. The computer's program chooses the mode.
- **Speeds.** 2400, 4800, 9600 or 19200 baud, chosen by the computer's program. The probe tries all four.
- **Frames.** In CART mode the computer is the **link master**. Every frame starts with an idle slot and a sync word (`00 00`), followed by up to 15 information-word slots. Each slot is 24 bit-times: a dead bit and idle bits around two ordinary serial bytes (low byte first). At 9600 baud a slot is 2.5 ms and a full 17-slot frame 42.5 ms.
- **Who talks when.** The computer's program decides, slot by slot, which slots it sends and which it listens in. A tester can only talk in the slots the program leaves open for it. That's why the readers above send their requests at exact positions in the frame, and why a Nano (not a plain USB-RS485 adapter) has to sit in the middle.
- **Parity.** Each 16-bit word carries 12 data bits and a 4-bit check in the top nibble: the four nibbles XOR together to `A` (1010). Ford's own worked example is the word `252F`. The probe and `web/js/dcl.js` use this check to tell real frames from noise.
- **No commands.** The chapter covers the chip and wire format, not what the messages mean. That's in the DCL protocol document above.

## What the open-source readers add

- **Starting the link.** doncreat0r sends an "Echo Module ID" hello in UART mode at 2400 baud, waits for `01`, then sends "Go CART". babroval and flxkrmr skip the hello and send "Go CART" directly. The probe does both.
- **The block.** In CART mode the frames cycle through IDs 0–F (a block of 16 frames). The frame-ID word also carries a status byte. Frames 0–3 have a slot where the tester sends a "diagnostic parameter" (the command). Frames 4–B carry status words; flxkrmr names them current diagnostic mode, next diagnostic mode, DCL error flags (low and high), DMR address (low and high) and **ROM ID** (low and high).
- **Commands seen in use.** Read codes, clear codes, run the key-on and running tests, send a value map ("PID map") and read the values back, change speed, and read memory by address ("DMR"). The command words are in doncreat0r's `tables.h` and babroval's `DCL_communication_map.pdf`.
- **The error flags** include "load address parity", "data checksum", and "execute vector parity" and "checksum" errors. That strongly suggests the protocol can load data into the computer's memory and start code running from it. The 8061 can run code from any address, RAM included. How these commands work is in the unpublished protocol document.

## Roadmap

Each stage depends on the one before. Stages 1–5 only read.

1. **Prove the link.** Run the Data link probe with A/B both ways. Export every run. *Done when:* Ford frames come back, or both polarities and the resistor-off test are silent.
2. **Identify the computer over the wire.** Decode the status slots, especially the ROM ID. That ID identifies the program in the computer, which unlocks stages 5 and 7 without pulling the computer for its label. *Done when:* the ROM ID is read the same way twice.
3. **Live dashboard.** Send a value map and show the values on the tablet: rpm, coolant and air temperature, throttle, oxygen sensor, fuel correction, spark, injector pulse, speed, and the E4OD values. Check each against a known reading (dash gauge, a meter on the sensor). Log drives to a file. Expect about 1–2 updates per second per value at 9600 baud, more at 19200.
4. **Codes and self-tests over the link.** Read and clear codes, and run the key-on and running tests, without timing the light. Cross-check against the existing STO reader.
5. **Memory reads.** Look up the ROM ID on EECTuning for a definition of this program (where it keeps each value). With one, read values no scan tool showed: learned fuel corrections, knock, transmission adaptives.
6. **Load/execute (research).** Get the DCL protocol document (ask on EECTuning), and read the program's DCL handler if a definition exists. Only on a **spare computer on the bench**, never the van's. Anything put in RAM is gone at key-off, so this is for experiments and extra diagnostics, not tuning.
7. **Permanent changes: the J3 port.** Real tuning goes through the J3 service port with a Moates QuarterHorse or similar, which stands in for the program chip. Needs a definition for this program (the ROM ID or catalog code tells).

## The spare computer

Before stage 6, and useful long before it:

- A junkyard or used EEC-IV with the **same catalog code** as the van's (from its label). They're usually inexpensive.
- On the bench it needs 12 V on its power and keep-alive pins and ground. It runs (and talks on the data link) without an engine; with no sensors it sets codes, which is fine.
- It's where risky experiments happen, and a tested spare for the van, whose computer has already had leaking capacitors replaced.

Pin numbers for bench power come from [pinout-1994-7.5L.md](pinout-1994-7.5L.md) (on the pickup diagram: keep-alive power pin 1, switched power pins 37 and 57, case ground 20, power grounds 40 and 60; signal return 46 is the Nano's ground tie, not a power ground). Check them against the spare's own catalog code before powering it.

## Safety rules for the experiments

- Engine off, key on, for anything that sends more than the probe's requests, until the link is understood.
- Never experiment while driving. Logging while driving is fine once stage 3 is solid; someone other than the driver watches the tablet.
- Nothing past stage 5 on the van's own computer.
