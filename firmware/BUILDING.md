# Building ACID-1 for the FM-1

GitHub builds it: every push to main runs `.github/workflows/firmware.yml`, which uses the shared FM-1
builder (zvenson/fm1-build) to install JieLi's Linux toolchain and the AC79 SDK, then runs
`python3 tools/build.py`. The package is `build/fw/acid1.fwsc`, in the run's artifacts; a tag `vX.Y`
makes it a release.

To build locally on Linux x86-64: install the toolchain (`tools/get_toolchain.sh`), clone the AC79 SDK
(`AC79NN_SDK_V1.2.1_2023-12-13`, see fm1-x0x's BUILDING.md), set `JIELI_TOOLCHAIN` and `AC79_SDK`, and
run `python3 tools/build.py`.

What is whose:

- `firmware/hal`, `firmware/loader`, `crt0.S`, `app.ld`, `src/{libc,lcd,gfx,usb,midi_uart,storage,ota}.c`,
  `src/app/{plat.h,panel.c,plat_fm1.c,main_fm1.c}`, `include/fastmath.h`, `tools/{build,fm1pkg_make,lz4blk,
  gen_sysfont,fm1_install}.py`: X0X (fm1-x0x at the commit in `X0X-BASE.txt`), itself a fork of Felucca by
  Hugelton Instruments; GPL-3.0, see `X0X-LICENSING.md`. Changes: the USB names, the storage tag, no sample
  slots, the build script's sources. `main_fm1.c` is kept for reference; ACID-1 does not build it.
- `src/acid1_fm1.c` (the unity build) and `src/app/acid1_main.c` (boot, audio, main loop, adapted from
  X0X's `main_fm1.c`), `include/{math,string}.h`: ACID-1.
- The core (`core/`) is ACID-1's, the same code as the desktop tests and the browser version.

The build checks the image: no soft-double routines (the FPU is single precision), RAM and pool
headroom, no register access outside `hal/`.
