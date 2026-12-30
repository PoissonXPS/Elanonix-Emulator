# SONiX SN67xxx mode (added to the EM55 emulator)

The same Mega, the same EPROM socket and the same audio output now also run **SONiX SN67006/SN67040-class images** (the kind Sonix02 compiles: 6 bits per EPROM byte).
Files: `em55_mega/sonixcore.h` (CPU + speech decoder), mode selection and the sleep/wake code in `em55_mega.ino`.

## Choosing the mode (2 pins, read once at power-up)
| pin | meaning |
|---|---|
| 58 (A4) high | force **SONiX** |
| 59 (A5) high | force **EM55** |
| both open (10k pull-downs) | **AUTO**: any EPROM byte above 31 in the first 1 KB means SONiX (every EM55 ROM and every Sonix image we have is classified correctly) |

(`#define MODE_ACTIVE_LOW` before the pin section selects by jumper to GND instead.)  `Clown_Skull.BIN` (eSH reader) is not supported; AUTO would call it SONiX - tie pin 59 high if you ever load it.

## Pins in SONiX mode (same pins as EM55 mode)
* EPROM, audio PWM (pin 11), type-select pins 40/41/50: unchanged.  Sonix images are 512 KB for the big chips -> 27C4001.
* **P1** (read only) = 53, 52, 51, 10  - 10k pull-downs, key to 5 V.
* **P2** = 66..69, **P3** = 6..9: both are I/O ports like on the chip.  A bit written **1 drives the pin high; written 0 releases it** (the chip has a pull-down there, the Mega does not -> **add 10k pull-downs on all P2 and P3 pins**, same as the P2 wiring in EM55 mode).
* **SN67090 / 120 / 168 class** (P2..P5, no P1) now runs too: the image is recognised by its start-up code (END = 0x1F7 instead of 0x0C0).  **P4** = pins 54..57, **P5** = pins 14..17, output use only (reading P4/P5 and waking from them is not implemented; `MOV A,P4/P5` opcodes are unknown).  `MODE`, `MODE1`, `SET4M` are stored/ignored (their effect on the clock is unknown).
* SN67268 / 340 (3-word PLAY, up to 2 MB) are still not decoded: the first PLAY word (0x0C0 + ?) holds address bits we have not seen.

## Behaviour (all verified on the PC, see test log below)
* Power-on runs from word 0 (the Sonix test/start code).  `END` = Mega sleep; **any change on P1, P2 or P3** wakes it and runs `Trigger` (word 2).  P1/P2 wake instantly; P3 has no pin-change interrupt so a 16 ms watchdog polls it.
* Timer: 9-bit counter, 8 us per count -> timer flag every 4.096 ms (`CJC`, `RSTC`, `RSTCF`).  Consistent with the Easy compiler's own delay tables (8 ms minimum step, 0.1 s = 12 ticks, 1 s = 10 x that).
* Speech: `PLAY` takes a ROM word address; sample rate = 1/((56-RATE) x 8 us), `RATE = RH:RL` (default RH=2, RL=3 -> 5952 Hz; clamped to 25 kHz).  `CJP` loops while a section is playing; the section ends at the 0xE00 padding.  The D/A keeps the last value (like the chip), and is ramped to zero before sleeping.
* Outputs: after `END` the port latches keep their value (several images leave P3 bits high while asleep - **do not connect motors/H-bridges without an interlock**).

## Not modelled
* `ENV1/ENV2` (melody envelope), `RCODE1/2` (melody data) - ignored.
* `MOV A,FRA1` (the "flash with voice volume" bit, used by Easy `fv` outputs) is an approximation: bit2 = 1 when the output is within +-12 of mid-level.  Tune with `SX_FRA_THRESHOLD`.
* A second `PLAY` while one is running simply restarts the speech (the Easy library does `PLAY sil` immediately followed by the real sound).
* The Mega is not cycle-exact: instructions run as fast as the AVR allows; only the timer and the sample clock are real time.

## Fix: sounds beyond word 16383 (Kung Fu Hamster glitch)
The first version decoded `PLAY` with only 14 address bits.  Big images (Kung Fu Hamster is 256 KB) have sounds far above that, so from the 4th sound on the Mega started the wrong data: glitchy audio, a jump back to an earlier place, stutter, then sleep.
The real encoding (found with a 9-section test compiled by Sonix02): `opcode = 0x180 | A[13:10]`, `word2 = A[9:5]<<5 | A[18:14]`, A = 32-word-aligned ROM word address (19 bits).  Fixed in `sx_play_addr()` in `sonixcore.h`.  With it Kung Fu Hamster plays its 36 sections (each 0.3-3.3 s, the long ones are the song parts) and sleeps.

## PC test results (sx_host.cpp, virtual time)
* **Scan keys on a real Easy-compiled image** (SN67007, 8-key scan, 4 beeps): TR1..TR4 (P2.0..P2.3 on column P3.0) each wake the chip, debounce about 23 ms, play `sn0` ramp -> their own beep (exactly 1800 samples = 0.302 s) -> `sil` -> `sn1` ramp, then sleep.  An unmapped key plays nothing.
* **Chip self-test** (the Sonix start code's RAM test, forced into by feeding P2 = 5, 10, 3): passes -> P2=3, P3=12.  Exercises CALL1/2/3, RET1/2/3, CAJE m, PAGE0..3, MOV m,a.
* **Peppermint, 35.7 s, compiled by Sonix02:** 212,468 samples, 35.696 s, mean error 1.42/255 against the source wav.
* **All 11 prototype images** boot, sleep, wake on their key (P2.0/P2.1, or P1 for Merry Music Dancers), play their sound sequences (4-22 sections) and go back to sleep; none hang.
* Run it yourself: `g++ -O2 -std=c++14 -o sx_host sx_host.cpp` then `./sx_host IMAGE.BIN -t 20000 -pulse 2 1 500 1500` (P2.0 high at 500 ms for 1.5 s), add `-wav out` to save every played section as a wav, `-key row col at len` for a scan-matrix key, `-selftest` for the RAM test.  `sx_sweep.sh IMAGE.BIN` tries every key.

NOTE: like the rest of this project the sketch has only been syntax-checked on the PC (no AVR toolchain here); the Sonix core and decoder are the same code that runs in the PC test.


## SN67168-class opcodes (from a real compile, `audio_io_test_SN67168.LST`)
Different from the SN67006..060 class: `END` 0x1F7, `NOP` 0x1FF, `STOP` 0x0FE, `INCA` 0x3CF, `P3S` 0x17E, `RL` 0x1CE, `ENV1` 0x1EE, `ENV2` 0x1FE; new: `P4` 0x1CD, `P5` 0x1CB, `P4S` 0x17D, `P5S` 0x17B, `MODE` 0x1FD, `MODE1` 0x1ED, `SET4M` 0x1EB.
Timer instructions use a 0x0F7 prefix: `RSTC` = 0x0F7,0x0FD; `RSTCF` = 0x0F7,0x0FB; `CJC label` = 0x0F7, 0x100|A[13:10], A[9:0] (3 words).  `PLAY` is the same 2-word form (0x180|A[13:10], (A&0x3E0)|A[18:14]).
Verified on the PC with the real compiled test (puttin 32.5 s, grinch past the 512 KB mark, P3 blinking at 200/300/1000 ms).  SN67168 chips use 2 x 4 Mbit EPROMs (Lo = .BN1, Hi = .BN2): see "Number of EPROMs" in README.md.
