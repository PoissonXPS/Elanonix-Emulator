#!/bin/bash
# Builds the REAL sketch (with the Arduino AVR core) and runs it in the simavr AVR simulator with a simulated EPROM.
# Needs: gcc-avr avr-libc arduino-core-avr simavr libsimavr-dev libelf-dev
# usage: ./build_and_sim.sh image.bin [press_s release_s end_s]      NOISE=0.0001 ./build_and_sim.sh image.bin   (injects bus bit errors)
set -e
IMG="$1"; PRESS=${2:-0.5}; REL=${3:-30}; END=${4:-12}
HERE="$(cd "$(dirname "$0")" && pwd)"; SK="$HERE/../../em55_mega"; B="$(mktemp -d)"; C=/usr/share/arduino/hardware/arduino/avr
cp "$SK"/* "$B"/; cp "$B/em55_mega.ino" "$B/sketch.cpp"
FL="-mmcu=atmega2560 -DF_CPU=16000000L -DARDUINO=10806 -DARDUINO_AVR_MEGA2560 -DARDUINO_ARCH_AVR -Os -ffunction-sections -fdata-sections -fno-exceptions -I$C/cores/arduino -I$C/variants/mega -I$B"
for f in $C/cores/arduino/*.c; do avr-gcc $FL -std=gnu11 -c $f -o $B/$(basename $f).o; done
for f in $C/cores/arduino/*.cpp; do avr-g++ $FL -std=gnu++11 -c $f -o $B/$(basename $f).o; done
avr-g++ $FL -std=gnu++11 -include Arduino.h -c "$B/sketch.cpp" -o "$B/sketch.o"
avr-g++ -mmcu=atmega2560 -Os -Wl,--gc-sections -o "$B/real.elf" "$B/sketch.o" $B/*.c.o $(ls $B/*.cpp.o | grep -v sketch) -lm
gcc -O2 -w -I/usr/include/simavr -o "$B/full" "$HERE/full.c" -lsimavr -lelf -lm
cd "$B" && ./full "$IMG" $PRESS $REL $END "$B/ocr.bin"    # prints the sketch's own serial trace; ocr.bin = every PWM write (cycle, value)
