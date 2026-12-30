# EM55000 emulator for Arduino Mega 2560

Runs a ROM image from a real EPROM (27C512 / 27C4001 / 27C801) plugged into the Mega, exactly like the EM55000 would.
Tested on PC only: the C++ core produces the same 40 P3 events as the Python emulator (max 0.5 ms apart) on your v20 ROM,
including abort and partial mode. **Not yet compiled for the AVR or run on a real Mega** (no AVR compiler here), so expect to fix a typo or two.

## Build
1. Arduino IDE -> open `em55_mega/em55_mega.ino` (the folder also holds `em55core.h`). Board: Arduino Mega 2560. Upload.
2. Settings you may want in `em55core.h`: `TICK_US_T3` = length of one timer tick in microseconds (default 7000; nominal chip value 6800).

## Wiring (Mega pins)
| Signal | Mega pin(s) |
|---|---|
| EPROM D0..D7 | 22..29 (PORTA) |
| EPROM A0..A7 | 37,36,35,34,33,32,31,30 (PORTC: A0=37 ... A7=30) |
| EPROM A8..A15 | 49,48,47,46,45,44,43,42 (PORTL: A8=49 ... A15=42) |
| EPROM A16..A19 | A8,A9,A10,A11 (pins 62..65) |
| EPROM /CE1, /OE | 38, 39 (driven low) - with ONE EPROM you may tie both pins to GND |
| EPROM /CE2, /CE3, /CE4 | 2, 3, 5 (only used with 2 or 4 EPROMs) |
| Number of EPROMs (read at power-up, 10k pull-downs) | none = 1, pin 60 high = 2, pin 61 high = 4 |
| EPROM VCC / GND | 5V / GND. VPP and /PGM pins: to VCC (read mode) - check your datasheet |
| P2.0..P2.3 (inputs, high = pressed) | 66,67,68,69 (= A12..A15) + 10k pull-down to GND on each. These pins can wake the Mega from sleep |
| EPROM type select (high = selected, 10k pull-down on each) | 40 = 27C512, 41 = 27C4001, 50 = 27C801. Nothing selected = 27C4001. Define `MODE_ACTIVE_LOW` in the sketch to use a jumper to GND instead (internal pull-ups) |
| P3.0..P3.3 (outputs) | 6,7,8,9 (P3.0 = PEPPERMINT, P3.1 = HIPS, P3.2 = HAT UP, P3.3 = HAT DOWN) |
| Audio out | 11 (PWM 62.5 kHz) |

- Use a 32-pin ZIF socket. The pin numbers differ between the 28-pin 27C512 and the 32-pin 27C4001/27C801: wire each EPROM **signal name** to the Arduino pin above and check every pin against your datasheet. I have not verified pin numbers here.
- The type-select pins decide which address lines the Mega drives: 27C512 = A0..A15, 27C4001 = A0..A18, 27C801 = A0..A19. Lines a chip doesn't have are left as inputs, so they never fight a pin that means something else on a 28-pin part.
- P3 pins are inputs (hi-Z) until the program sets the direction bits, exactly like the chip. Add 10k pull-downs on every relay/hat driver input so nothing moves at power-up.
- Audio: the PWM output swings 0-5 V. Do NOT connect it straight to anything powered by 3.3 V or to the original EM55 audio path. Use a series 10 uF capacitor, a divider and a simple RC low-pass (for example 1k + 100 nF) into your amplifier.

## Sleep
When the program executes END (including the first `poweron:` run at power-up) the Mega stops audio, puts the EPROM in standby (/CE and /OE high) and goes into power-down sleep. A change on any P2 pin wakes it and execution resumes at the wake vector (`init:`), like the chip. Wake-up takes roughly a millisecond (crystal start-up), so keep the button pressed longer than that: `init:` reads P2 on its very first instruction.
Note: the Mega *board* still draws tens of mA (USB chip, regulator, power LED). For battery use you need a bare ATmega2560 or a board without those parts.

## How it behaves
- Power-up runs the chip's own boot code from the EPROM, then your `poweron:` code, then sleeps (END).
- A rising edge on any P2 pin wakes it (vector 0x003 -> `init:`). Press = high.
- Audio is read straight from the EPROM at the RATE2 sample rate, decoded (5-bit blocks with gain) and played on pin 11.
- One timer tick = `TICK_US_T3` microseconds. If the sequence drifts against your real figure, tune this number first.

## PC test
`g++ -O2 test_host.cpp -o test_host && ./test_host Peppermint_twist.bin 1000:100:1`   (press P2.0 at 1 s for 100 ms; 4 as third value = P2.2)

## Datasheet review (EM55000 IDE guide) - what was checked / changed
Matched the guide already: 10-bit instruction set, 2-level call stack, M0-M15, STATUS/Carry rules, RSTTF/RSTCF, P2/P3/P4 latch+status reset values (retained over sleep), RATE2 range, TIMER 0..3 (0.85/1.7/3.4/6.8 ms nominal), volume 0 = mute, PAUSE2 keeps Ch2flag=1, a new PLAY2 ends a pause, Ch2flag/Timerflag cleared on wake, Carryflag unchanged on wake.
Added/fixed after the review:
- STOPDA now stops playback (was a NOP).
- KEYB: P2 no longer wakes the chip afterwards (guide A.2.1). Only a Mega reset gets out (P1 is not wired). Disable with `#define EM55_KEYB_DISABLES_WAKE 0`.
- CFLAG bit1 (Ch2mute) mutes the PWM output; playback keeps running.
- TDAOPT: new `EM55_DAOPT` macro (0 = jmp after TDAOPT executes = old behaviour, 1 = skipped).
- Table-read mode: TMODE (=3), INCDP2, MOV A,DATAL/DATAM/DATAH. Unit-tested. ASSUMPTION: a table entry is a 10-bit word packed like code words, DP2 counts words, PLAY2 loads DP2 = byte offset/2. Verify with a test ROM before relying on it.
- FMODE.IRf: 38 kHz on P3.2 (pin 8, Timer4 OC4C) while P3.2 is an output. Compiled-untested on AVR.
- FMODE.Voice2f (LED flash on P3.3) is deliberately NOT emulated: P3.3 is HAT DOWN in this project.
- 64 ms power-on init delay and 1.5 ms wake latency (guide A.2); FMODE is switched off before sleep (guide A.2.7).
Still not modelled: DFLAG.Mark2 (reads 0), INTER 7->8 bit interpolation, EM55000S differences (MOV TIMER also clears the timer counter), P1 pull-downs (P1 reads 15).
Regression: v20 Peppermint ROM still gives the same 40 P3 events with HAT UP / HAT DOWN never high together.

## Port 1 / BootyShakers (added)
BootyShakers executes KEYB: after that only Port 1 wakes the chip and Port 2 becomes a driven output (key-scan lines). The sketch now has:
- P1.0..P1.3 on Mega pins 53,52,51,10 (10k pull-downs), any edge wakes the Mega from sleep.
- P2 pins (66..69) are driven only after KEYB and only when P2S bit = 0; before KEYB they are plain inputs (Peppermint Twist behaviour unchanged).
- P1 reads 15 until the program reaches poweron (word 0x16D) so the boot library never enters its factory self-test; afterwards the real pins are read.
- The timer keeps running after wake-up (BootyShakers' init waits for the timer flag without setting TIMER).
- test_host.cpp: press masks 1,2,4,8 = P2.0..P2.3, 16,32,64,128 = P1.0..P1.3.
Verified on the PC harness only: v20 Peppermint still 40/40 P3 events, BootyShakers wakes from a P1 press and starts playing. The real key matrix wiring of the Booty board is not known, so button behaviour on your bench may differ.

## P1 polarity (BootyShakers)
Analysis of the ROM: the boot library wants P1 = 15 when idle and Booty keeps its P2 scan lines LOW during sleep, so its keys are active low.
The sketch now enables the internal pull-ups on P1 (pins 53,52,51,10) by default (`#define P1_PULLUP 0` for the old pull-down behaviour).
No external resistors needed. Wire a button from the P1 pin to GND (quick test) or to a P2 pin (pins 66..69, which Booty drives low) - NOT to 5 V.

## P1 polarity - correction
Simulation of the BootyShakers ROM: with P1 idle = 15 (pull-ups) the program starts its sound loop with no key pressed at all (random 0.5 s snippets jumping between sounds).
With P1 idle = 0 (10k pull-downs, button to 5V) it stays quiet until P1.0 goes high. The default is therefore back to `P1_PULLUP 0`.

## Call stack (BootyShakers fix)
The EM55 has a 2-level call stack. The BootyShakers ROM leaves calls un-returned, so the stack overflows constantly. The core now models a 2-entry circular stack
(a 3rd call overwrites the oldest return address, RET always pops). Before this the 3rd call lost its return address and the program flow went wrong.
Peppermint Twist regression unchanged (40/40 events). This is an assumption about the chip, verified only by the improved Booty behaviour in simulation.

## Port 4 (added)
BootyShakers writes P4/P4S (EM55450..700 series have a 4-bit Port 4). The Mega now drives P4.0..P4.3 on pins A0..A3 (54..57), same rules as P3 (status bit 1 = hi-Z input).
Motor H-bridge outputs: before connecting a real driver, make sure the two direction signals can never be high together (use a hardware interlock).

## BootyShakers_clean.bin (plain timed show)
The original ROM's key-scan program depends on chip behaviour we could not reproduce. BootyShakers_clean.bin keeps the original audio, boot library and
wake vectors, and replaces only the program (words 0x16D+) by a straight script (em55_tools/mk_booty.py builds it from the original BIN).
The script is the original's own sequence: 21 sounds back to back, with the P3/P2 output changes at the same moments as the original
(checked against a video of the real figure: turntable right ~2.1 s and ~12.4 s, return ~8.9 s and ~25.6 s, total 29.6 s).
Assumed pin roles (from the video timing): P3.0 = turntable right, P3.1 = turntable return (never high together), P3.2/P3.3 and P2.2/P2.3 = other
actions/LEDs (head bob not yet identified). Button = any P1 pin high. Burn on the same type of EPROM as the original dump (512 KB).

## End of a sound = header block 0x0B (BootyShakers fix)
The last 64-byte block of every sound has header 0x0B.  Most sounds also carry a run of 0x1F
padding after it, but BootyShakers sections 0x1140, 0x36840 and 0x55440 do not: the data that
follows is the NEXT sound.  Stopping only on the 0x1F run made the Mega play those three sounds
too long (a repeated ~1 s intro, glitches near 15 s and 23 s).  The ISR now also stops at the end
of a block whose header is 0x0B.  (em55_tools/em55_audio.py has the same rule.)

## End-of-sound rule, corrected again (Dancing Hamsters)
The header-0x0B block is the ONLY end marker: in all 23 Hamsters sounds it ends exactly where the next sound starts.  Runs of 0x1F
samples occur inside sounds (up to a whole block), so stopping on them cut sounds short (0x4BC80 played 17 ms instead of 0.94 s)
and made the show end at 16 s instead of ~34 s.  The ISR now ends a sound at the 0x0B block only and drops the padding inside it.
END_BY_RUN 1 in the sketch restores the old run rule for ROMs that have no 0x0B markers.

## Root cause of the "EASY ROMs need a patch" problem: RAM pages (core fix)
PAGE0..PAGE7 (opcodes 0x1E0..0x1E7) select one of 8 RAM pages of 16 nibbles; M0..M15 always refer to the selected page
(guide, instruction table: "PAGEn - Select n-th page memory"; the boot library clears all 8 pages by calling the same routine after
PAGE0 .. PAGE7).  The core ignored PAGEn, so every page aliased onto one set of 16 registers.  Handwritten programs such as Peppermint
Twist only use page 0 and were unaffected; EASY-compiled programs (BootyShakers, Dancing Hamsters) keep flags, key-scan state and
delay counters on pages 4, 6 and 7, overwrote each other, and hung in their scan loop.  em55core.h now has M[8][16] and rpage.
With it the original, unpatched programs of both ROMs run correctly in the PC simulation, and the Peppermint output is unchanged.
The flash replacement programs that were used as a workaround have been removed from the sketch: every ROM runs its own program.
Note: the original programs do what the ROM was compiled to do.  Both ROMs ignore a new press while their show runs
(Hamsters P1.1/P1.2 start other sequences, probably the demo), so "press again stops" is not available for them (a ROM compiled with the EASY default does stop on a new press).

## ROMs tested (all run their own program, no patches)
| ROM | Button | Outputs | Notes |
|---|---|---|---|
| Peppermint Twist (PEPPERMINT_TWIST.ASM v20) | P2 wake input (see PINOUT.txt) | P3 (P3.2 / P3.3 hat, never both high) | handwritten, RAM page 0 only |
| BootyShakers Snowman | any P1 pin (P1.0 = pin 53 normally) | P2, P3, P4 (turntable / head bob) | EASY-compiled, plays once, ~28 s, sleeps |
| Dancing Hamsters - Lil Hamsta | P1.0 = pin 53 starts the show (~35 s, then sleep); P1.1 / P1.2 start other sequences (probably demo) | P3.0..P3.3 | EASY-compiled, ~10.6 kHz, no Port 4 |
| Funky Monkeys - Animal House | P1.0 or P1.1 (P1.2 / P1.3 do nothing) | P2, P3 | EASY-compiled, ~16.5 kHz, 13 sounds, ~27 s, sleeps |
| Frogz - Ride Wit Me | P1.0 or P1.1 start the ~31 s show; P1.2 / P1.3 start shorter sequences | P2, P3, P4 | EASY-compiled, ~10.6 kHz, 21 sounds, program uses code pages up to 15 |
Wiring for all of them: external 10k pull-down on each P1 pin, button from 5 V to the pin; EPROM type pins 40/41/50 as in PINOUT.txt.

## Program pages 8..15 (Frogz)
Jump/call page prefixes are 0x100+n.  The core only accepted n = 0..7; Frogz (a larger program) uses pages up to 15 (e.g. word 0x109 before a jump), so it ran into
garbage.  Prefixes 0x100..0x10F are now accepted.  Funky Monkeys (13 sounds, ~27 s) and Frogz (21 sounds, ~31 s) run their own programs from a tap on P1.0.

## eSH / eSHS mode
Elan eSH/eSHS images (5-bit bytes, eDPCM/PCM speech) run in a third mode: set pins 58 AND 59 high, or leave them open for auto-detection.  See `README_ESH.md` (what is verified, what is not, safety notes).


## Number of EPROMs (1, 2 or 4) - new
Dual-EPROM SONiX readers (SN67090/120/168: 2 x 27C4001 = Lo `.BN1` + Hi `.BN2`; 4 x 27C4001 for the biggest chips) work in **every** CPU mode (EM55, SONiX, eSH):
* Pin **60 high** = 2 EPROMs, pin **61 high** = 4 EPROMs, both open = 1 EPROM (10k pull-downs, or `MODE_ACTIVE_LOW`).  Read once at power-up.
* /CE1 = pin 38, /CE2 = pin 2, /CE3 = pin 3, /CE4 = pin 5.  A0..A19, D0..D7 and /OE (pin 39) go to all chips in parallel.  **Do not tie /CE to GND** with 2 or 4 chips.
* Chip k holds bytes k x SIZE ... (k+1) x SIZE - 1 (SIZE = 64 KB / 256 KB / 512 KB / 1 MB from the type pins: 40 = 27C512, **40 AND 41 together = 27C2001**, 41 = 27C4001, 50 = 27C801): exactly what `split file.bin 4` writes (4 = 4 Mbit chips).  `.BN1` -> chip 1, `.BN2` -> chip 2, and so on; a short last file is fine.  Beyond the last chip the numbers wrap.
* PC test: `sx_host -chips 512 file.bn1 file.bn2 -t 60000 ...` (512 = KB per chip) gives the same result as the combined `.BIN`.
* With one chip the bus code is as fast as before (one extra compare per read); the chip switch only costs a few cycles when the address crosses into the next chip.  Standby (END) releases every /CE.

### 4 x 27C2001 (256 KB each, `split file.bin 2` -> .BN1..BN4)
* Type pins: **40 AND 41 both high** (27C2001), pin 50 low, count pin **61** high (4 EPROMs).  The Mega drives A0..A17 and keeps **pin 64 high**, so chip pin 31 (/PGM on a 27C2001) is held high by the Mega: wire chip pin 31 to Mega pin 64 (or to 5 V); do not use it as A18.
* Chip pin 1 (VPP) to 5 V.  A16 = Mega 62, A17 = Mega 63 (chip pin 30).  /CE: chips 1..4 = Mega 38, 2, 3, 5.  .BN1 -> chip 1 ... .BN4 -> chip 4.
* The 27C2001 pinout is from memory of the M27C2001 datasheet (same as the 27C4001 except pin 31 = /PGM and no A18): verify before powering.
* At power-up the serial monitor (115200) prints one line per chip, then "chip size 2^18 bytes x 4 = 0x100000 bytes".  A chip that reads all 00 / all FF, or exactly like chip 1, gets a "*** CHIP n looks empty / not selected" warning.  If pin 50 is high together with pin 40/41 the monitor warns that the 27C801 setting wins.
