#!/usr/bin/env python3
"""Extract the three AudioWorklet processors from the Electron Elephant's
index.html into plain JS modules the Node shim can load.

The Electron app is a COMPARISON REFERENCE for the port. Nothing in the
plugin reads these files; only the parity harness does."""
import re, sys, pathlib
src = pathlib.Path(sys.argv[1]).read_text(encoding="utf-8")
out = pathlib.Path(sys.argv[2]); out.mkdir(parents=True, exist_ok=True)
for name, var in [("oscillator", "workletCode"), ("filter", "filterCode"), ("reverb", "reverbCode")]:
    m = re.search(r"const %s = `\n(.*?)\n`;" % var, src, re.S)
    if not m: sys.exit("could not find " + var)
    code = m.group(1)
    (out / f"{name}.js").write_text(code, encoding="utf-8")
    print(f"{name}.js: {len(code.splitlines())} lines")
