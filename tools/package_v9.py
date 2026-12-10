#!/usr/bin/env python3
"""Package projeto 116 v9 APK from the v8 stage + the v9 loader.

v9 fix (the v8 hangar freeze): the hangar 3D slot never settles —
HangarAssetController3D::triggerFadeIn returns 0 whenever
VfxProxy::switchShipShader fails, so setAssetLoaded returns 0 and
update() retries at frame rate forever (47x in the first hangar visit,
17x in the frozen one); the slot never completes (no colour, no
GuiUpdateMessage 0x58, no transform attach) and the hangar UI freezes.
Fixed in src/block_c.cpp (InstallHangarTrace): NOP the `bne` after the
switchShipShader result check in triggerFadeIn (fn+0x72: cmp r0,#1 at
+0x70, bne +0x72 -> nop 0xbf00), so the fade-in runs its full success
path even when the shader switch fails and setAssetLoaded completes.
Only the banner (v8->v9) and this 2-byte patch changed; the loader is
otherwise identical to v8.

- Stage: fresh copy of work/v8/stage/ (verified v8 content: 116 dex +
  116 manifest), with lib/armeabi-v7a/libgofm.so replaced by
  out/libgofm.so (v9 loader).
- Entry order = v8 APK namelist; compression method per entry = the
  method that entry had in the ORIGINAL 116 APK (397 STORED / 249
  DEFLATED there); entries not present in the 116 APK (the new 32-bit
  libs) keep the v8 treatment: libgofx.so STORED, everything else
  DEFLATED. Old META-INF signature files excluded (apksigner
  regenerates them).
- Preserves date_time / external_attr of each v8 APK entry.
Usage: python3 work/v9/package_v9.py
Outputs: work/v9/p116-v9-unsigned.apk
"""
import hashlib
import os
import shutil
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
V8_APK = os.path.join(ROOT, "apk", "GOF3_projeto116_v8.apk")
APK116 = "/home/hatch/workspace/user/files/gof3_arm64_116_thra.apk"
APK116_DIR = os.path.join(ROOT, "work", "apk116")
STAGE = os.path.join(ROOT, "work", "v9", "stage")
LOADER = os.path.join(ROOT, "out", "libgofm.so")
OUT = os.path.join(ROOT, "work", "v9", "p116-v9-unsigned.apk")

SKIP = {"META-INF/MANIFEST.MF", "META-INF/P116.SF", "META-INF/P116.RSA",
        "META-INF/ANDROIDD.SF", "META-INF/ANDROIDD.RSA"}
STORED_ALWAYS = {"lib/armeabi-v7a/libgofx.so"}
# files reverted to the 116 versions in v8 (must match the 116 APK bytes)
REVERT_116 = ("classes.dex", "classes2.dex", "AndroidManifest.xml")


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    # 1. verify the 116 files we are about to use are the real 116 bytes
    with zipfile.ZipFile(APK116) as z:
        methods116 = {i.filename: i.compress_type for i in z.infolist()}
        for name in REVERT_116:
            want = z.read(name)
            got = open(os.path.join(APK116_DIR, name), "rb").read()
            assert got == want, "%s in work/apk116 is NOT the 116 APK bytes!" % name
            print("%s: matches 116 APK (%d bytes, SHA %s)"
                  % (name, len(want), hashlib.sha256(want).hexdigest()[:16]))
    print("116 method map: %d entries (%d STORED, %d DEFLATED)"
          % (len(methods116),
             sum(1 for v in methods116.values() if v == zipfile.ZIP_STORED),
             sum(1 for v in methods116.values() if v == zipfile.ZIP_DEFLATED)))
    # the entry that killed v5 — fail loudly if the map does not say STORED
    assert methods116.get("assets/game.jet") == zipfile.ZIP_STORED, \
        "116 APK does not store assets/game.jet?!"

    # 2. stage: v8 stage (116 dex/manifest) + v9 loader
    if os.path.exists(STAGE):
        shutil.rmtree(STAGE)
    shutil.copytree(os.path.join(ROOT, "work", "v8", "stage"), STAGE)
    for name in REVERT_116:
        shutil.copyfile(os.path.join(APK116_DIR, name),
                        os.path.join(STAGE, name))
    shutil.copyfile(LOADER, os.path.join(STAGE, "lib", "armeabi-v7a", "libgofm.so"))
    print("stage ready: 116 dex+manifest, v9 loader (%s)" % sha256(LOADER)[:16])
    for name in REVERT_116:
        print("  stage/%s SHA %s" % (name, sha256(os.path.join(STAGE, name))[:16]))

    # 3. zip: entry order from the v8 APK, methods from the 116 APK
    v8 = zipfile.ZipFile(V8_APK)
    order = v8.namelist()
    infos = {i.filename: i for i in v8.infolist()}
    on_disk = set()
    for root, _, files in os.walk(STAGE):
        for f in files:
            on_disk.add(os.path.relpath(os.path.join(root, f), STAGE).replace(os.sep, "/"))
    missing = [n for n in order if n not in on_disk and n not in SKIP
               and not n.startswith("META-INF/")]
    if missing:
        print("ERRO: entradas da v8 em falta no stage:", missing)
        sys.exit(1)
    extra = on_disk - set(order)
    if extra:
        print("AVISO: ficheiros no stage sem entrada na v8:", sorted(extra))

    if os.path.exists(OUT):
        os.remove(OUT)
    n_stored = n_deflated = n_from116 = 0
    with zipfile.ZipFile(OUT, "w", zipfile.ZIP_DEFLATED) as out:
        for name in order:
            if name in SKIP or name.startswith("META-INF/"):
                continue
            info = infos[name]
            with open(os.path.join(STAGE, name), "rb") as f:
                data = f.read()
            zi = zipfile.ZipInfo(name, date_time=info.date_time)
            zi.external_attr = info.external_attr
            zi.create_system = info.create_system
            if name in methods116:
                zi.compress_type = methods116[name]
                n_from116 += 1
            elif name in STORED_ALWAYS:
                zi.compress_type = zipfile.ZIP_STORED
            else:
                zi.compress_type = zipfile.ZIP_DEFLATED
            out.writestr(zi, data)
            if zi.compress_type == zipfile.ZIP_STORED:
                n_stored += 1
            else:
                n_deflated += 1
    print("unsigned APK: %s (%d bytes, %d STORED, %d DEFLATED, %d methods from 116)"
          % (OUT, os.path.getsize(OUT), n_stored, n_deflated, n_from116))
    with zipfile.ZipFile(OUT) as z:
        gi = z.getinfo("assets/game.jet")
        print("assets/game.jet in v9 APK: compress_type=%d (%s), %d bytes"
              % (gi.compress_type,
                 "STORED" if gi.compress_type == zipfile.ZIP_STORED else "DEFLATED",
                 gi.file_size))
        assert gi.compress_type == zipfile.ZIP_STORED, "game.jet NOT STORED!"
        for name in REVERT_116:
            d = z.read(name)
            want = zipfile.ZipFile(APK116).read(name)
            assert d == want, "%s in v9 APK is NOT the 116 bytes!" % name
            print("%s in v9 APK == 116 APK (%d bytes)" % (name, len(d)))


if __name__ == "__main__":
    main()
