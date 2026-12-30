# eSH / eSHS mode (Elan speech chips with 5-bit ROM bytes and eDPCM / PCM speech)

Third CPU mode of the Mega emulator, next to EM55 and SONiX.  Files: `em55_mega/eshcore.h` (CPU), `em55_mega/eshaudio.h` (speech decoder), changes in `em55_mega.ino`.

## Choosing the mode
| pin 58 | pin 59 | mode |
|---|---|---|
| open | open | AUTO: image starts with the 5-bit bytes `08 00 00 04` -> eSH, else any byte > 31 in the first 1 KB -> SONiX, else EM55 |
| high | open | force SONiX |
| open | high | force EM55 |
| **high** | **high** | **force eSH** |

Wiring is the same as the other modes: P1 = pins 53,52,51,10, P2 = 66..69, P3 = 6..9, P4 = 54..57, audio PWM = pin 11, EPROM type select = pins 40 / 41 / 50.
A P1 edge wakes the chip.  P2 / P3 input pins wake it only while FMODE.Setkey = 1 (the reset value).

## What is verified and what is not
| Item | Status |
|---|---|
| Instruction set (opcode map) | Matches the Elan manual's instruction table, and the disassembly of the five images is coherent (start-up code, RATE writes, key scan, RET-terminated routines). Not run on a real chip. |
| eDPCM speech decoding (6-bit mode) | **Structurally verified**: in Clown, Club and Kesha every block decodes to exactly 256 samples and sections end with the stop command (483, 2128 and 2080 full 256-sample blocks in a row, then the stop command). The sample arithmetic (step law, signs) follows the published behaviour and gives smooth audio on Club/Kesha, but nobody has listened to it against a real chip yet. Fixed 2026-12-26: the step index carries over between blocks (see "Decoder bug found and fixed" below). |
| PCM sections | Bit layout confirmed on the 128-sample DAC ramps (perfect ramp). Speech in PCM sections (Frankie) not confirmed: the decoded speech looks noisy. |
| RATE register -> sample rate | The 7-bit code is a state of the same LFSR as EM55. Formula f = Fosc/4/(127-p). Matches 109 of the 111 documented codes within 1 Hz (the other two, 0x3D and 0x76, look like typos in the reference list: 10628 vs 10638 Hz and 10240 vs 10204 Hz). Assumes Fosc = 2 MHz (`ESH_FOSC_HZ`): the images' real oscillator option is unknown. |
| 5-bit eDPCM mode | **Not implemented** (nobody has documented the stream). |
| Kesha crash / stutter on the Mega (reported at about 4.4-4.7 s, addresses 0xE796 / 0xED4A / 0xF624 in OrcaROM's counter, position varies from run to run) | NOT reproduced with a clean bus: the real sketch, run in an AVR simulator, plays the whole song, never resets, and its PWM output equals the PC decode sample for sample (0 differences in 158,000 samples). Reproduced when random bit errors are injected on the simulated ROM data bus: a flipped bit in a code byte makes the emulated program run away (PLAY at bogus addresses, then END) and the audio turns to noise, at random places. See the next section. |
| Grave Ravers "In My Head Monster" | Boots and wakes on P1, then runs a key-scan state machine (tick handler at word 0x114, per-key routines at 0x6A8-0x6D0) and goes back to sleep without ever reaching a PLAY, for ~400 tried P1 patterns (steady, taps, multi-key, active-low, a P1/P2 matrix model, 260 random sequences). The only PLAY instructions in its code are at words 0x6C4/0x6C7/0x6CA (bytes 0xDC0, 0xF00, 0x1040, same layout as Club), which decode as very short sounds (0.01-0.9 s at a guessed rate), so the song is not played by them. The earlier "UNVERIFIED" section addresses (0x2CAC0, 0x36840, 0x38280) came from scanning noise and are probably wrong. OrcaROM crashes on this image because it reads bit 4 of the long-jump operand as an address bit (the first such jump is at word 0x6DD, the first timer tick after wake): it lands in data, whose 3rd instruction has an opcode that is not in its instruction table. Update: the file is not damaged. Data ends at 0x56138 and the rest is 0xFF padding (the odd size 518,944 is just that padding). It holds 12 intact eDPCM sections (exact 256-sample blocks, each ends with a stop command) at 0x1000, 0x22340, 0x27940, 0x286C0, 0x29E00, 0x3E980, 0x41BC0, 0x46580, 0x471C0, 0x49140, 0x53780, 0x54C40 that NO PLAY in the code points at. 0x1000 and 0x29E00 match the real-toy recording at 77.9 s and 90.1 s at ~14.5 kHz (z-score 4-5, a hint not proof). Root cause of "never plays" on our side: not found; the code part that should start these sections is missing or not reachable. |
| Arduino build | Compiled with avr-g++ 7.3 for the ATmega2560 (13.3 KB of flash, no errors). NOT run on a board. Sample ISR cost measured in an AVR simulator (simavr) on Kesha: mean 306 cycles, 99.9% under 970, worst 980 (8 ROM reads), against a 1152-cycle period at 13889 Hz. Above about 16 kHz the rare worst samples no longer fit. |
| Audio timing | See the next section. |

Unverified behaviours (assumed): TDAOPT polarity (`ESH_DAOPT`), RLCA/RRCA/ADD/SUB carry rules (taken from the manual text), the wake-up state, the `VOL` scaling ((VOL+1)/8, only after the program writes VOL), CALL when no jump follows, MARK handling.

## Audio timing (changed 2026-12-26: "rough and choppy" report)
Decoding one sample takes 14 us to 61 us depending on the sample (a ROM group load costs 4 reads).  The first version wrote the PWM value at the END of the sample interrupt, so the output instant jittered by that much.  Simulated on Kesha this limits the output to about 15 dB SNR against ideal timing (only about 9 dB at 4-7 kHz), which sounds rough.  Now the interrupt writes the value decoded in the PREVIOUS tick first and only then decodes the next one (one sample, 72 us, of extra delay): about 38 dB in the same simulation.  `Kesha_A/B/C` WAVs (in `eSH_audio_timing_AB.zip`) are the old timing, the new timing and the ideal one rendered from the same decoded stream.
This is a simulation, not a board measurement: if the Mega still sounds rough, send the serial log (the `ISR LATE` lines and `audio overruns:` count).

## Crash and stutter on the Mega (investigation, 2026-12-26)
**Update 2026-12-26:** the crash turned out to be a test mistake (the board was in 512K mode, which only drives A0-A15, so the song wrapped past 64 KB). In 4M mode Kesha plays to the end with no read mismatches. The remaining roughness was the decoder bug described below, not the hardware. The notes in this section are kept because the output-first timing and read checks are still in the firmware.
What was checked, in order:
1. **Output timing** (fixed, see above).  Measured in the simulator on the real sketch: write jitter 51.6 us peak-to-peak before, about 9-12 us now.
2. **Decoder arithmetic on the AVR**: identical to the PC decode, 0 differences in 158,000 samples.
3. **Program logic at 4-5 s**: nothing special happens in the data there (plain 256-sample blocks, no commands).  Releasing or tapping P1 changes nothing.
4. **Bus errors**: a flipped data bit is the one thing that reproduces "crashes at a different place each run + poor sound".  One wrong read in about 10,000 was enough to derail the old firmware within a second or two.
So the prime suspect is the ROM data bus on the real board (supply dip, noise, long wires, slow EPROM), not the firmware logic.  This is a diagnosis by elimination, not a measurement on your board.
What the firmware does now:
* Every code byte the emulated program fetches is read twice (majority of three on a mismatch); block headers are read twice as a whole; the rest of each audio group gets one extra sample of its first byte.  Mismatches are counted and the serial trace prints `ROM READ MISMATCH, total N` (at most twice a second) and `rom read mismatches:` before each sleep.
* **If that counter keeps climbing, the bus is the problem.**  Things to try: 100 nF + 10 uF right at the EPROM's VCC/GND, short address/data wires, a separate supply for motors/relays/amp, a 100 ohm resistor in series with the PWM output, and `ROM_SETTLE_CYCLES` (top of the sketch, default 8 = 500 ns) raised to 12 or 16 for a slow EPROM.
* **If the counter stays at 0 and it still glitches**, the cause is elsewhere (output load, power or something not simulated).
Kesha drives **P2 as outputs and flips P2.2 / P2.3 (0x80 <-> 0x40) about every 205 ms for the whole song, with no all-low state in between** (the shaking).  If a motor, relay or H-bridge hangs on those pins, every reversal is a current spike on the shared supply.  Quick test: set `OUTPUTS_ENABLED` to 0 (top of the sketch) so P2/P3/P4 are never driven; if the stutter disappears, it is the load, not the data.
`esh_tools/sim_real_sketch/` contains the simulator setup (`bash build_and_sim.sh image.bin`; `NOISE=0.0001 bash build_and_sim.sh image.bin` injects bus errors; needs gcc-avr, arduino-core-avr, simavr, libsimavr-dev, libelf-dev).

## Safety
* `ESH_P3_INTERLOCK` (default **1**): P3.2 and P3.3 are never driven high together.  The Clown Scary Skull image does set both bits (P3 = 0xC / 0xD) - with a Peppermint-style H-bridge on those pins that would destroy it.  With the interlock on, both bits stay low in that case.  Set to 0 only for a ROM you know is safe for your hardware.
* The speech stream can change P3 / P4 (waveform control ports).  Only pins configured as outputs are driven, like the chip.
* FMODE.Voiceflash (LED on P3.3) is not emulated on purpose.
* Do not connect motors / H-bridges to P2, P3 or P4 without a hardware interlock; several images leave bits high while asleep.

## Where the facts come from (clean room)
The opcode map, the speech block format and the rate codes were first read from the Elan eSH/eSHS IDE manual and then cross-checked against the open-source OrcaROM project (PolyForm Noncommercial licence).  **No OrcaROM code was copied**: the CPU core, the decoder and the PC test host are new code written for this project.  The adaptive step table is not a table here but eight small closed-form expressions (six distinct) fitted exactly to all 32 x 8 values, and the rate table is the LFSR formula above.  Keep OrcaROM's licence in mind if you ever sell the emulator: only facts were taken from it, and the original work is credited here.

## Findings that differ from what one would assume
* A long jump's operand bit 4 is **not** an address bit (jumps with it set only land on real code when it is ignored): destination = (operand & 15) << 10 | second word.
* Each 10-bit audio word is two 4-bit codes plus 2 spare bits; the spare bits of two consecutive words form a fifth code (5 codes per 2 words).
* Section type is bit 8 of the second word (header): 1 = PCM, 0 = eDPCM.

## PC tools (`esh_tools/`)
* `esh_host.cpp`: runs the same `eshcore.h` on the PC with virtual time.  `g++ -O2 -o esh_host esh_host.cpp`, then `./esh_host image.bin -t 9000 -pulse 1 1 500 4000 -wav out` presses P1.0 from 0.5 s to 4 s and writes every played section as a WAV.  `sweep.sh image` tries every P1/P2/P3 pin.
* `eshdec_ref.py` + `tab.py`: independent Python decoder (the C++ output is sample-identical to it).  `esh_dis.py image start_byte count`: disassembler.
* `rdcount.cpp`: counts EPROM reads per sample.

## Decoder bug found and fixed (2026-12-26): the step index carries over between blocks
Symptom: Kesha sounded rough on the Mega **and** in the PC-rendered WAV (so it was the decoder, not the board). Cause: the decoder reset the adaptive step index to 0 at the start of every 256-sample block. The real format keeps the index running from one block to the next (only the start of a section and the silence escapes reset it, which also matches how OrcaROM's decoder behaves; only that fact was used, no code). With the reset the step size had to climb again in every block, so the decode lagged the real waveform and was pulled back to the stored sample 54 times a second, which is the rough buzz.
Evidence: the block-boundary error (stored absolute sample vs where the decode ended), which I could not explain before, falls from x1.71 (Kesha), x1.17 (Club), x1.36 (Clown) of a normal sample-to-sample step to x1.01-1.02 for all three, i.e. the decode now ends where the encoder says it should. Fixed in `eshaudio.h` (block start) and `esh_tools/eshdec_ref.py`. The firmware was rebuilt and run in the simulator: its PWM output equals the corrected decode exactly (Kesha: 0 mismatches in 534,528 samples; Club: 0 in 474,710), with no late interrupts. Not yet heard on the real board.
`esh_tools/lawfit.py` still restarts the index per block; it is kept only as a record of how the bug was found.
