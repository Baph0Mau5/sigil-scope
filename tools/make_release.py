#!/usr/bin/env python3
"""Package built sigil-scope images for a release and for the Sigil web flasher.

    tools/make_release.py [--build DIR] --out DIR

Takes every build/<board>/ that has a flash_args and writes:
  <out>/sigil-scope/<board>/{bootloader,partition-table,app}.bin   the images, at the offsets in the manifest
  <out>/sigil-scope/<board>/sigil-scope-<board>-merged.bin          one image for esptool write-flash 0x0
  <out>/sigil-scope-manifest.json   entries with "firmware": "sigil-scope", in the flasher's format
                                    (sigil-sense/flasher/add_scope.py merges them into the site)
  <out>/sigil-scope-firmware.zip    all of the above, for the GitHub release
  <out>/SHA256SUMS.txt
"""
import argparse, hashlib, json, os, shutil, subprocess, sys, zipfile
from datetime import datetime, timezone

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.dirname(HERE)
NAMES = {"bootloader": "bootloader.bin", "partition": "partition-table.bin", "app": "app.bin"}
# What people see in the flasher.
BOARDS = {
    "xiao-esp32s3-sense": ("Seeed XIAO ESP32S3 Sense (cell towers)", "SD in the Sense board's slot; GPS on D7/D6"),
    "xiao-esp32s3": ("Seeed XIAO ESP32S3 (cell towers)", "SD breakout on D2 (SPI D8-D10); GPS on D7/D6"),
    "esp32s3": ("Any ESP32-S3 with PSRAM (cell towers)", "SD on SPI 12/11/13, CS 14; GPS on 18/17 (DevKitC-1 N8R8 layout)"),
    "lilygo-t-deck-plus": ("LilyGo T-Deck Plus (cell towers)", "built-in GPS and SD; its SX1262 and screen stay off"),
    "lilygo-t-watch-ultra": ("LilyGo T-Watch Ultra (cell towers)", "built-in GPS and SD; its SX1262 and screen stay off"),
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", default=os.path.join(TOP, "build"))
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    version = open(os.path.join(TOP, "VERSION")).read().strip()
    if os.path.exists(a.out):
        shutil.rmtree(a.out)
    os.makedirs(os.path.join(a.out, "sigil-scope"))
    entries, missing = [], []
    for bid, (name, notes) in BOARDS.items():
        bd = os.path.join(a.build, bid)
        fa = os.path.join(bd, "flash_args")
        if not os.path.exists(fa):
            missing.append(bid); continue
        words = open(fa).read().split()
        flash = {"mode": words[words.index("--flash-mode") + 1], "freq": words[words.index("--flash-freq") + 1],
                 "size": words[words.index("--flash-size") + 1]}
        pairs = [w for w in words if not w.startswith("--")][3:]
        od = os.path.join(a.out, "sigil-scope", bid)
        os.makedirs(od)
        files, merge_args = [], []
        for addr, rel in zip(pairs[0::2], pairs[1::2]):
            kind = "bootloader" if "bootloader" in rel else "partition" if "partition" in rel else "app"
            data = open(os.path.join(bd, rel), "rb").read()
            open(os.path.join(od, NAMES[kind]), "wb").write(data)
            files.append({"address": int(addr, 16), "path": f"sigil-scope/{bid}/{NAMES[kind]}", "kind": kind,
                          "size": len(data), "sha256": hashlib.sha256(data).hexdigest()})
            merge_args += [addr, os.path.join(od, NAMES[kind])]
        files.sort(key=lambda f: f["address"])
        merged = os.path.join(od, f"sigil-scope-{bid}-merged.bin")
        subprocess.run([sys.executable, "-m", "esptool", "--chip", "esp32s3", "merge-bin", "-o", merged,
                        "--flash-mode", flash["mode"], "--flash-freq", flash["freq"], "--flash-size", flash["size"]] + merge_args,
                       check=True, stdout=subprocess.DEVNULL)
        entries.append({"id": f"scope-{bid}", "firmware": "sigil-scope", "scope": bid, "hardware": [bid],
                        "name": name, "chip": "esp32s3", "console": "usbjtag", "notes": notes, "version": version,
                        "psram": True, "flash": flash, "files": files})
    if missing:
        sys.exit(f"not built: {', '.join(missing)} (./build.sh all)")
    man = {"version": version, "built": datetime.now(timezone.utc).isoformat(timespec="seconds"), "boards": entries}
    json.dump(man, open(os.path.join(a.out, "sigil-scope-manifest.json"), "w"), indent=1)
    # The licence and where the source is: anyone handing these images out (the web flasher too) passes them on.
    shutil.copy(os.path.join(TOP, "LICENSE"), os.path.join(a.out, "sigil-scope", "LICENSE"))
    commit = subprocess.run(["git", "-C", TOP, "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip() or "unknown"
    open(os.path.join(a.out, "sigil-scope", "SOURCE.txt"), "w").write(
        f"sigil-scope {version} (AGPL-3.0-or-later, see LICENSE)\nSource: https://github.com/Baph0Mau5/sigil-scope\n"
        f"Commit: {commit}\nBuilt on NoModem (AGPL-3.0) and esp-sdr (GPL-3.0-or-later): see third_party/ in the source.\n")
    with zipfile.ZipFile(os.path.join(a.out, "sigil-scope-firmware.zip"), "w", zipfile.ZIP_DEFLATED) as z:
        z.write(os.path.join(a.out, "sigil-scope-manifest.json"), "sigil-scope-manifest.json")
        for root, _, names in os.walk(os.path.join(a.out, "sigil-scope")):
            for n in sorted(names):
                if n.endswith("-merged.bin"): continue   # the flasher writes the parts; merged images ship beside the zip
                p = os.path.join(root, n)
                z.write(p, os.path.relpath(p, a.out))
    # Merged images beside the zip too, for people who flash with esptool.
    for bid in BOARDS:
        shutil.copy(os.path.join(a.out, "sigil-scope", bid, f"sigil-scope-{bid}-merged.bin"), a.out)
    with open(os.path.join(a.out, "SHA256SUMS.txt"), "w") as s:
        for n in sorted(os.listdir(a.out)):
            p = os.path.join(a.out, n)
            if os.path.isfile(p) and n != "SHA256SUMS.txt":
                s.write(f"{hashlib.sha256(open(p, 'rb').read()).hexdigest()}  {n}\n")
    print(f"sigil-scope {version}: {len(entries)} boards packaged into {a.out}")


if __name__ == "__main__":
    main()
