#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Builds the browser version of ACID-1 from the same core the firmware uses:
#   acid1.wasm      clang with the wasm32 target, no C library (wasm_libm.c stands in)
#   acid1-engine.js the wasm as base64 plus engine.in.js and the pattern file (acid1file.js) (the page and its AudioWorklet load this)
# index.html and acid1-engine.js together are the whole instrument; serve the folder over http(s).
set -e
cd "$(dirname "$0")"
${CLANG:-clang} --target=wasm32 -O2 -ffreestanding -nostdlib -fno-builtin-memset -fno-builtin-memcpy -fno-builtin-memmove \
  -Iinclude -I../core -DACID1_SECRET=1 -DFX_FORMANT=1 -Wall -Wno-unused-function \
  -Wl,--no-entry -Wl,--export-memory -Wl,-z,stack-size=65536 \
  -o acid1.wasm ../core/acid1.c ../core/v303.c ../core/screen.c ../core/fx.c wasm_glue.c wasm_libm.c
{ printf 'globalThis.ACID1_WASM_B64 = "%s";\n' "$(base64 -w0 acid1.wasm)"; cat engine.in.js; cat acid1file.js; } > acid1-engine.js
ls -l acid1.wasm acid1-engine.js
