# SPDX-License-Identifier: GPL-3.0-only
CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -Wno-unused-parameter
CORE = core/acid1.c core/v303.c core/screen.c core/fx.c

all: build/sim build/wavetest build/screenshot build/seqtest build/fxtest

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

screens: build/screenshot
	./build/screenshot build/screens.ppm

test: build/sim build/seqtest build/fxtest build/fxtest2x
	./build/sim verify
	./build/seqtest
	./build/fxtest
	./build/fxtest2x

demo: build/sim
	./build/sim demo build/acid1_demo.wav

web:
	sh web/build.sh
	node web/test.mjs

clean:
	rm -rf build web/acid1.wasm web/acid1-engine.js

.PHONY: all test demo screens web clean
