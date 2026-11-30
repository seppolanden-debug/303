# SPDX-License-Identifier: GPL-3.0-only
CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -Wno-unused-parameter
CORE = core/acid1.c core/v303.c

all: build/sim build/wavetest

build/sim: host/sim.c $(CORE) core/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Icore -o $@ host/sim.c $(CORE) -lm

build/wavetest: host/wavetest.c $(CORE) core/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Icore -o $@ host/wavetest.c $(CORE) -lm

test: build/sim
	./build/sim verify

demo: build/sim
	./build/sim demo build/acid1_demo.wav

clean:
	rm -rf build

.PHONY: all test demo clean
