# SPDX-License-Identifier: GPL-3.0-only
CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -Wno-unused-parameter
CORE = core/acid1.c core/v303.c core/screen.c core/fx.c core/greet.c

all: build/sim build/wavetest build/screenshot build/seqtest build/fxtest build/fuzztest build/fxfuzz build/usbdesc \
     build/usbdesc-loader

build/sim: host/sim.c $(CORE) core/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Icore -o $@ host/sim.c $(CORE) -lm

build/wavetest: host/wavetest.c $(CORE) core/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Icore -o $@ host/wavetest.c $(CORE) -lm

build/screenshot: host/screenshot.c $(CORE) core/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Icore -o $@ host/screenshot.c $(CORE) -lm

build/abphrase: host/abphrase.c $(CORE) core/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Icore -o $@ host/abphrase.c $(CORE) -lm

ab: build/abphrase
	python3 tools/ab_imperfections.py

build/fxdemo: host/fxdemo.c $(CORE) core/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Icore -o $@ host/fxdemo.c $(CORE) -lm

build/fxtest: host/fxtest.c $(CORE) core/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Icore -o $@ host/fxtest.c $(CORE) -lm

# the strip as the FM-1 builds it: 2x, the RAT's diodes from the table
build/fxtest2x: host/fxtest.c $(CORE) core/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -DFX_OS=2 -Icore -o $@ host/fxtest.c $(CORE) -lm

build/seqtest: host/seqtest.c $(CORE) core/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Icore -o $@ host/seqtest.c $(CORE) -lm

# random use: the instrument (keys, buttons, knobs, MIDI, clock, the screen) and the strip (knobs, signals, tempo)
build/fuzztest: host/fuzztest.c $(CORE) core/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Icore -o $@ host/fuzztest.c $(CORE) -lm

build/fxfuzz: host/fxfuzz.c core/fx.c core/fx.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Icore -o $@ host/fxfuzz.c core/fx.c -lm

# the FM-1's USB descriptors read the way Windows reads them, from firmware/src/usb.c itself: the app, and the
# update loader (-DFELUCCA_LOADER). Windows asks for exactly the length a string says (Code 10 when it is short)
USBT = $(CFLAGS) -Wno-unused-function -Wno-int-to-pointer-cast
build/usbdesc: host/usbdesc.c firmware/src/usb.c firmware/hal/fm1_usb.h
	@mkdir -p build
	$(CC) $(USBT) -o $@ host/usbdesc.c

build/usbdesc-loader: host/usbdesc.c firmware/src/usb.c firmware/hal/fm1_usb.h
	@mkdir -p build
	$(CC) $(USBT) -DFELUCCA_LOADER=1 -DFELUCCA_USB_PID=0x0002 -o $@ host/usbdesc.c

# the voice's null test (host/vnull.c): did a change to the 303's code change its sound? Built with the FM-1's own
# maths and no fused multiply-add, so it computes what the FM-1 does. build/vnull a.f32, change, build/vnull b.f32,
# build/vnull --cmp a.f32 b.f32 (--dry: without the output stage)
build/vnull: host/vnull.c $(CORE) core/*.h firmware/include/*.h
	@mkdir -p build
	$(CC) -O2 -fno-builtin -ffp-contract=off -Ifirmware/include -Icore -Wall -Wextra -Wno-unused-parameter -o $@ host/vnull.c $(CORE) -lm

# where the 303 voice's time goes on this computer, at the FM-1's quality (the FM-1 shows the same while SAVE
# is held)
build/vprof: host/vprof.c $(CORE) core/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -DV303_PROF -Icore -o $@ host/vprof.c $(CORE) -lm

# the tests and the fuzzers under the address and undefined-behaviour checkers, at 4x and at the FM-1's 2x
SAN = -O1 -g -fsanitize=address,undefined,float-cast-overflow,float-divide-by-zero -fno-sanitize-recover=all -fno-omit-frame-pointer
fuzz-san:
	@mkdir -p build/san
	$(CC) $(SAN) -Icore -o build/san/seqtest host/seqtest.c $(CORE) -lm
	$(CC) $(SAN) -Icore -o build/san/fxtest host/fxtest.c $(CORE) -lm
	$(CC) $(SAN) -DFX_OS=2 -Icore -o build/san/fxtest2x host/fxtest.c $(CORE) -lm
	$(CC) $(SAN) -Icore -o build/san/fuzztest host/fuzztest.c $(CORE) -lm
	$(CC) $(SAN) -DFX_OS=2 -Icore -o build/san/fuzztest2x host/fuzztest.c $(CORE) -lm
	$(CC) $(SAN) -Icore -o build/san/fxfuzz host/fxfuzz.c core/fx.c -lm
	$(CC) $(SAN) -DFX_OS=2 -Icore -o build/san/fxfuzz2x host/fxfuzz.c core/fx.c -lm
	ASAN_OPTIONS=detect_leaks=0 ./build/san/seqtest | tail -1
	ASAN_OPTIONS=detect_leaks=0 ./build/san/fxtest | tail -1
	ASAN_OPTIONS=detect_leaks=0 ./build/san/fxtest2x | tail -1
	ASAN_OPTIONS=detect_leaks=0 ./build/san/fuzztest 200000 | tail -1
	ASAN_OPTIONS=detect_leaks=0 ./build/san/fuzztest2x 200000 7 | tail -1
	ASAN_OPTIONS=detect_leaks=0 ./build/san/fxfuzz 50000 | tail -1
	ASAN_OPTIONS=detect_leaks=0 ./build/san/fxfuzz2x 50000 7 | tail -1
	ASAN_OPTIONS=detect_leaks=0 ./build/san/fxfuzz 20000 9 192000 | tail -1

screens: build/screenshot
	./build/screenshot build/screens.ppm

build/projtest: host/projtest.c firmware/src/app/acid1_proj.h $(CORE) core/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Icore -o $@ host/projtest.c $(CORE) -lm

test: build/projtest build/sim build/seqtest build/fxtest build/fxtest2x build/fuzztest build/fxfuzz build/usbdesc build/usbdesc-loader
	./build/projtest
	./build/usbdesc
	./build/usbdesc-loader
	./build/sim verify
	./build/seqtest
	./build/fxtest
	./build/fxtest2x
	./build/fuzztest 400000
	./build/fxfuzz 100000
	./build/fxfuzz 20000 3 96000

demo: build/sim
	./build/sim demo build/acid1_demo.wav

web: build/projtest
	sh web/build.sh
	node web/test.mjs
	node web/install-test.mjs
	node web/load-test.mjs
	node web/proj-test.mjs

clean:
	rm -rf build web/acid1.wasm web/acid1-engine.js

.PHONY: all test demo screens web clean fuzz-san
