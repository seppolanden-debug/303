#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Make ACID-1's installer site (GitHub Pages: https://seppolanden-debug.github.io/303/):

  index.html                  the web installer (web/install/installer.html with fm1pkg.js, fm1ota.js,
                              acid1file.js, fm1proj.js (the patterns to a file and back) and the
                              package's metadata inlined; Chrome or Edge, Web MIDI)
  firmware/acid1-VERSION.fwsc the package it writes; also a plain download
  load.html                   the load meter: the FM-1's load and profile over USB (web/install/load.html with
                              fm1load.js inlined)
  play/                       the browser version (web/index.html and web/acid1-engine.js; run web/build.sh first)

  tools/make_installer.py PACKAGE.fwsc VERSION OUT_DIR

(X0X's tools/make_pages.py and Felucca's web/make_site.py, cut down to the installer.)"""
import json
import re
import shutil
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]
WEB = SRC / "web" / "install"
BLOCKS, BLK, KEEP = 20, 0x30, 0x2F


def strip_module(src):
    src = re.sub(r"^export\s+", "", src, flags=re.M)
    return re.sub(r"^import .*?;\n", "", src, flags=re.M)


def product_of(raw):
    """the package identity: one marker byte after each of the first 20 blocks (fm1pkg.js productOf)"""
    return "".join(chr((m - i - 1) & 0xFF) for i in range(BLOCKS) if (m := raw[i * BLK + KEEP]) != 0x7D)


def main(pkg, version, out):
    pkg, out = Path(pkg), Path(out)
    raw = pkg.read_bytes()
    product = product_of(raw)
    if not product.startswith("FM-1_"):
        raise SystemExit(f"{pkg}: identity {product!r} is not an FM-1 package")
    safe = re.sub(r"[^A-Za-z0-9.-]+", "-", version).strip("-")
    name = f"acid1-{safe}.fwsc"
    if out.exists():
        shutil.rmtree(out)
    (out / "firmware").mkdir(parents=True)
    shutil.copyfile(pkg, out / "firmware" / name)
    lib = strip_module((WEB / "fm1pkg.js").read_text(encoding="utf-8")) + "\n" + \
        strip_module((WEB / "fm1ota.js").read_text(encoding="utf-8")) + "\n" + \
        (WEB.parent / "acid1file.js").read_text(encoding="utf-8") + "\n" + \
        strip_module((WEB / "fm1proj.js").read_text(encoding="utf-8"))
    page = (WEB / "installer.html").read_text(encoding="utf-8")
    meta = json.dumps({"version": version, "product": product, "pkg": "firmware/" + name})
    for mark in ("/*LIB*/", "/*META*/"):
        if page.count(mark) != 1:
            raise SystemExit(f"installer.html must contain {mark} once")
    (out / "index.html").write_text(page.replace("/*LIB*/", lib).replace("/*META*/", meta), encoding="utf-8")
    load = (WEB / "load.html").read_text(encoding="utf-8")
    if load.count("/*LIB*/") != 1:
        raise SystemExit("load.html must contain /*LIB*/ once")
    (out / "load.html").write_text(load.replace("/*LIB*/", strip_module((WEB / "fm1load.js").read_text(encoding="utf-8"))),
                                   encoding="utf-8")
    engine = SRC / "web" / "acid1-engine.js"
    if not engine.exists():
        raise SystemExit("web/acid1-engine.js is missing: run web/build.sh first")
    (out / "play").mkdir()
    shutil.copyfile(SRC / "web" / "index.html", out / "play" / "index.html")
    shutil.copyfile(engine, out / "play" / "acid1-engine.js")
    (out / ".nojekyll").write_text("")
    print(f"installer: {out / 'index.html'} for {name} ({len(raw)} B, identity {product})")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    sys.exit(main(*sys.argv[1:]))
