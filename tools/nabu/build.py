"""tools/nabu/build.py -- the Royal Game of Ur for the NABU PC (z88dk +nabu,
sccz80, as the Adam build). No make needed:

    python tools/nabu/build.py        build/nabu/ur.nabu (a copy in c:\\nabu\\local, if it exists)
    LOCAL_DIR=dir                     the copy goes there instead
    XFLAGS=-D...                      more compiler flags

src/common is every platform's game; src/nabu the Adam's screen and sounds
(the same TMS9918A; the SN76489's writes played on the AY by sn.c), the
NABU's input and start-up (nabu.c, nabu_hw.asm), and online play over a TCP
socket the NABU Internet Adapter makes (rn.c, NABU_TCP_NETWORK).
src/nabu/main.c and sound.c are made from src/adam's by port_main.py.
"""
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
Z88DK = os.environ.get("Z88DK_DIR", "c:\\z88dk\\")
B = os.path.join(ROOT, "build", "nabu")
MAX_NABU = 60401


def run(cmd):
    print("  " + cmd[-1])
    r = subprocess.run(cmd, cwd=ROOT)
    if r.returncode:
        sys.exit("build.py: failed: " + " ".join(cmd))


def main():
    os.environ["ZCCCFG"] = os.path.join(Z88DK, "lib", "config") + os.sep
    os.environ["PATH"] = os.path.join(Z88DK, "bin") + os.pathsep + os.environ["PATH"]
    cflags = ["+nabu", "-vn", "-Isrc/common", "-Isrc/net", "-Isrc/nabu", "-Isrc/nabu/include",
              "-DNABU_TCP_NETWORK"] + os.environ.get("XFLAGS", "").split()
    shutil.rmtree(B, ignore_errors=True)
    os.makedirs(B)
    objs = []
    for d in ("src/common", "src/nabu"):
        for f in sorted(os.listdir(os.path.join(ROOT, d))):
            if not f.endswith((".c", ".asm")):
                continue
            s = d + "/" + f
            o = os.path.join(B, s.replace("/", "_").rsplit(".", 1)[0] + ".o")
            cmd = ["zcc"] + cflags + ["-c", "-o", o, s]
            if s.endswith(".asm"):
                cmd[1:1] = ["-Ca-Isrc/nabu"]
            run(cmd)
            objs.append(o)
    out = os.path.join(B, "fujinet-ur.nabu")
    run(["zcc", "+nabu", "-vn", "-m", "-pragma-define:CRT_INITIALIZE_BSS=1", "-create-app"] + objs + ["-o", out])
    size = os.path.getsize(out)
    print("fujinet-ur.nabu: %d bytes" % size)
    if size > MAX_NABU:
        sys.exit("build.py: over the %d bytes a .nabu can be" % MAX_NABU)
    local = os.environ.get("LOCAL_DIR", r"c:\nabu\local")
    if os.path.isdir(local):
        shutil.copyfile(out, os.path.join(local, "fujinet-ur.nabu"))
        print("Copied to " + local)


if __name__ == "__main__":
    main()
