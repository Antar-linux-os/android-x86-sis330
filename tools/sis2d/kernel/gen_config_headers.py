#!/usr/bin/env python3
"""Write autoconf.h and auto.conf from a .config without running Kconfig.

For machines with no bison/flex, where `make syncconfig` cannot run.

Usage: gen_config_headers.py <outdir> <path-to-.config>
"""
import os
import sys


def main():
    outdir, cfg = sys.argv[1], sys.argv[2]
    defines, autos = [], []
    for line in open(cfg):
        line = line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, val = line.split("=", 1)
        if not key.startswith("CONFIG_"):
            continue
        if val == "y":
            defines.append("#define %s 1" % key)
            autos.append("%s=y" % key)
        elif val == "m":
            defines.append("#define %s_MODULE 1" % key)
            autos.append("%s=m" % key)
        else:
            defines.append("#define %s %s" % (key, val))
            autos.append("%s=%s" % (key, val))
    os.makedirs(os.path.join(outdir, "include/generated"), exist_ok=True)
    os.makedirs(os.path.join(outdir, "include/config"), exist_ok=True)
    with open(os.path.join(outdir, "include/generated/autoconf.h"), "w") as f:
        f.write("/* generated */\n" + "\n".join(defines) + "\n")
    with open(os.path.join(outdir, "include/config/auto.conf"), "w") as f:
        f.write("\n".join(autos) + "\n")
    # keep make from re-running syncconfig
    with open(os.path.join(outdir, "include/config/auto.conf.cmd"), "w") as f:
        f.write("include/config/auto.conf: ;\n")
    open(os.path.join(outdir, "include/config/tristate.conf"), "w").close()
    print("%d defines" % len(defines))


main()
