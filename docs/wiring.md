# Wiring the Nano

## Parts (about $15)

- Arduino Nano clone (5 V) and a USB cable that carries data, not just charge
- Small breadboard and jumper wires
- 2 × PC817 optocouplers (4-pin DIP; often sold in packs)
- 1 × 1N4148 diode (any small signal diode works)
- 3 × 470 Ω resistors
- Three wires long enough to reach from the plug to the laptop, with small male pins, spade terminals or alligator clips on the far ends so they fit the cavities
- A multimeter

The optocouplers keep the Nano from ever being directly connected to the computer's test lines.

## PC817 pins

Looking down at the chip, the dot or notch marks pin 1:

```
   1 (LED +, anode)   [•   ] 4 (collector)
   2 (LED -, cathode) [    ] 3 (emitter)
```

## The circuit

![Breadboard wiring: motorhome wires on the left, two PC817 optocouplers in the middle, the Nano on the right](img/breadboard-wiring.svg)

This is a wiring map, not a hole-by-hole layout. Any placement works as long as every connection matches:

- **Nano** straddles the center gap at one end of the board, USB-C end facing off the board.
- **Rails:** Nano 5V to the red (+) rail, one Nano GND to the blue (−) rail. Every "GND" in the drawing can go to that blue rail.
- **PC817s** both straddle the center gap. U1 sits with its dot (pin 1) top-left. U2 sits turned around, dot bottom-right, so its transistor pins (3, 4) face the motorhome wires.
- **The ground tie** joins signal return to the Nano's ground. Without it, U1 can't see the STO pulses.
- **The diode's band** goes toward the STO wire.
- **Motorhome leads:** three long wires with back-probe pins or clips, taped and labeled STO, SIG RTN, STI. Colors shown are from the 1994 7.5L pickup diagram ([pinout-1994-7.5L.md](pinout-1994-7.5L.md)); confirm on the van.

The same circuit as text:

```
            U1: reads the self-test output (STO)

 Nano 5V ── 470Ω ── U1 pin 1        U1 pin 4 ── Nano D2
                    U1 pin 2 ──►|── wire STO   U1 pin 3 ── Nano GND
                         (1N4148: band side toward the STO wire)


            U2: grounds the self-test input (STI)

 Nano D3 ── 470Ω ─ U2 pin 1         U2 pin 4 ── 470Ω ── wire STI
 Nano GND ──────── U2 pin 2         U2 pin 3 ────────── wire SIG RTN


 Nano GND ──────────────────────────────────────────── wire SIG RTN
```

Three wires go to the motorhome, so label them with tape:

| Wire | Connects on the board to | Goes into |
|---|---|---|
| **SIG RTN** | Nano GND and U2 pin 3 | the signal return cavity |
| **STI** | the 470 Ω resistor on U2 pin 4 | the one-wire STI connector |
| **STO** | the band end of the 1N4148 | the self-test output cavity |

How it works:

- At rest, STO sits near 12 V through the CHECK ENGINE bulb, which shares the wire (Probst p. 137). The diode blocks, so nothing flows and the reader shows idle. (That's with the key ON and the light out. With the key OFF the real STO may read ACTIVE too: the CHECK ENGINE bulb ties the wire to the switched ignition feed, and with the key off other loads on that feed pull it toward ground. That's expected; see [connector.md](connector.md).)
- When the computer flashes a code, it pulls STO to ground. Current flows from the Nano's 5 V through the 470 Ω resistor, U1's LED and the diode into STO. U1's transistor then pulls D2 low, and the Nano records the time. The Nano's own LED (marked L) flashes along with the codes.
- When the laptop says to start a test, D3 goes high and lights U2's LED. U2's transistor then connects STI to signal return, which is the same thing the paperclip did. The 470 Ω on D3 gives the LED about 8 mA, so the transistor can sink at least 4 mA and pull STI firmly low. (An earlier version of this drawing used 1 kΩ there, which left little margin.)

## Bench checks before going to the motorhome

With the Nano unplugged:

1. Beep the meter from each wire end to the right point on the board.
2. Make sure no two wires beep to each other, except SIG RTN to Nano GND.

With the Nano on USB and the sketch uploaded:

3. Run `eec_scan.py watch`. It should say the line is idle.
4. Touch the STO wire to the SIG RTN wire. The Nano's L LED lights, `watch` prints ACTIVE, and it prints idle again when you let go. That checks U1, the diode and the resistor.
5. Run `eec_scan.py watch --sti`, with the meter on ohms between the STI and SIG RTN wires. It should read low (a few hundred ohms, the 470 Ω plus the transistor) while `watch --sti` runs, and open when it stops. That checks U2.

## Uploading the sketch

Install the Arduino IDE (or `arduino-cli`), choose board **Arduino Nano**, processor **ATmega328P (Old Bootloader)** for most clones, open `arduino/eec_bridge/eec_bridge.ino` and upload. If the upload says "not in sync", pick **ATmega328P** instead.

```sh
arduino-cli core install arduino:avr
arduino-cli compile --upload -p <port> --fqbn arduino:avr:nano:cpu=atmega328old arduino/eec_bridge
```

On Windows the port is something like `COM4` (Device Manager → Ports). Clones with a CH340 chip may need its driver.

## Tips

- Run the laptop on its battery during tests, not plugged into the motorhome's inverter or shore power. The Nano's ground is tied to the engine computer's signal return.
- Key OFF before plugging the wires in or pulling them out.
- The reader adds about 7 mA to the STO line. Probst warns against anything that draws more than 0.5 A there (p. 219), so don't substitute a test light with a big bulb.

## The MAX485 data-link module (Phase 2, not used for codes)

A 5 V MAX485 RS-485 module connects the Nano to the computer's data link. The firmware (version 1.1) uses it for the **Data link probe** screen, which finds out whether the computer will send live data. It isn't needed for reading codes, and its three Nano pins (D7, D8, D9) don't touch the code-reader wiring, so it can stay on the board or come off without changing anything above. The firmware keeps the module's driver off (D7 low) except for the moment it sends a request. The plan and the test steps are in [plan-android-tablet.md](plan-android-tablet.md) (Phase 2, Path A).

![Full board with the MAX485: the code reader as above, plus the MAX485 module connecting the two data wires to Nano pins D7, D8 and D9](img/breadboard-wiring-max485.svg)

| MAX485 pin | Goes to | Why |
|---|---|---|
| RO (receiver out) | Nano D8 | AltSoftSerial's receive pin on a Nano |
| DI (driver in) | Nano D9 | AltSoftSerial's transmit pin on a Nano |
| RE and DE | Jumpered together, to Nano D7 | One pin switches between listening (low) and talking (high) |
| VCC | 5 V rail | |
| GND | Blue (GND) rail | Shares the computer's ground through the ground tie, which RS-485 needs |
| A | Tan/orange data wire (914) | First guess; polarity unknown |
| B | Pink/light blue data wire (915) | Swap A and B if the computer never answers; it's harmless |

Notes:

- **AltSoftSerial** (an Arduino library) always uses D8 and D9 on a Nano. It handles 2400–19200 baud more reliably than the built-in SoftwareSerial. The Nano's hardware serial port stays on USB. Install it once in the Arduino IDE (Tools → Manage Libraries → "AltSoftSerial") before uploading the sketch.
- **Join RE and DE** with a short jumper on the module's header, so one Nano pin drives both.
- **Terminating resistor:** most of these modules have a 120 Ω resistor across A and B, usually a small surface-mount part marked "121". It's meant for long networks and may load a short vehicle link. Leave it on at first. If the computer never answers at any speed or polarity, removing it is one of the things to try.
- **Before connecting A and B:** with the key on, measure each data wire to ground. Both must read between 0 and 5 V. If either reads near 12 V, don't connect.
- **Both red rails are 5 V:** if the board's top and bottom rails aren't already joined, jumper them, and the same for the blue GND rails.
