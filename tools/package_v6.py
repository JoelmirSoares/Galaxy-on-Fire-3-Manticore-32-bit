#!/usr/bin/env python3
"""Package projeto 116 v6 APK from the v5 stage + the new v6 loader.

v6 fix (the v5 crash): assets/game.jet MUST be STORED (ZIP method 0),
exactly as in the original 116 APK. The game's APK TIN reader
(ae::resource::android::makeAPKTinFile, AndroidAPKTinFile.cpp) opens the
APK with miniz, locates "assets/game.jet", and asserts
fileStat.m_uncomp_size == fileStat.m_comp_size (AndroidAPKTinFile.cpp:97)
before handing the entry's raw byte range to makeTinFile as a TIN
archive. package_v5.py deflated EVERYTHING except libgofx.so, so in v5
game.jet was DEFLATED (28,321,725 B compressed vs 46,770,643 B stored);
the TIN parse over deflated bytes yields no /data.pdb, and
DataController::init aborts at DataController.cpp:336 ("No such file:
 /data.pdb") — the v5 tombstone. The OBB was never the problem (intact
on the phone); no hook is needed, only correct packaging.

- Stage: fresh copy of work/v5/stage/ (verified v5 content: offline dex,
  offline manifest, 116 resources, game data), with
  lib/armeabi-v7a/libgofm.so replaced by out/libgofm.so (v6 loader).
- Entry order = v5 APK namelist; compression method per entry = the
  method that entry had in the ORIGINAL 116 APK (397 STORED / 249
  DEFLATED there); entries not present in the 116 APK (the new 32-bit
  libs, the offline dex) keep the v5 treatment: libgofx.so STORED,
  everything else DEFLATED. Old META-INF signature files excluded
  (apksigner regenerates them).
- Preserves date_time / external_attr of each v5 APK entry.
Usage: python3 work/v6/package_v6.py
Outputs: work/v6/p116-v6-unsigned.apk
"""
import hashlib
import os
import shutil
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
V5_APK = os.path.join(ROOT, "apk", "GOF3_projeto116_v5.apk")
APK116 = "/home/hatch/workspace/user/files/gof3_arm64_116_thra.apk"
STAGE = os.path.join(ROOT, "work", "v6", "stage")
LOADER = os.path.join(ROOT, "out", "libgofm.so")
OUT = os.path.join(ROOT, "work", "v6", "p116-v6-unsigned.apk")

SKIP = {"META-INF/MANIFEST.MF", "META-INF/P116.SF", "META-INF/P116.RSA",
        "META-INF/ANDROIDD.SF", "META-INF/ANDROIDD.RSA"}
STORED_ALWAYS = {"lib/armeabi-v7a/libgofx.so"}


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    if os.path.exists(STAGE):
        shutil.rmtree(STAGE)
    shutil.copytree(os.path.join(ROOT, "work", "v5", "stage"), STAGE)
    shutil.copyfile(LOADER, os.path.join(STAGE, "lib", "armeabi-v7a", "libgofm.so"))
    print("stage ready: v6 loader in place (%s)" % sha256(LOADER)[:16])

    with zipfile.ZipFile(APK116) as z:
        methods116 = {i.filename: i.compress_type for i in z.infolist()}
    print("116 method map: %d entries (%d STORED, %d DEFLATED)"
          % (len(methods116),
             sum(1 for v in methods116.values() if v == zipfile.ZIP_STORED),
             sum(1 for v in methods116.values() if v == zipfile.ZIP_DEFLATED)))
    # the entry that killed v5 — fail loudly if the map does not say STORED
    assert methods116.get("assets/game.jet") == zipfile.ZIP_STORED, \
        "116 APK does not store assets/game.jet?!"

    v5 = zipfile.ZipFile(V5_APK)
    order = v5.namelist()
    infos = {i.filename: i for i in v5.infolist()}
    on_disk = set()
    for root, _, files in os.walk(STAGE):
        for f in files:
            on_disk.add(os.path.relpath(os.path.join(root, f), STAGE).replace(os.sep, "/"))
    missing = [n for n in order if n not in on_disk and n not in SKIP
               and not n.startswith("META-INF/")]
    if missing:
        print("ERRO: entradas da v5 em falta no stage:", missing)
        sys.exit(1)
    extra = on_disk - set(order)
    if extra:
        print("AVISO: ficheiros no stage sem entrada na v5:", sorted(extra))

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
        print("assets/game.jet in v6 APK: compress_type=%d (%s), %d bytes"
              % (gi.compress_type,
                 "STORED" if gi.compress_type == zipfile.ZIP_STORED else "DEFLATED",
                 gi.file_size))
        assert gi.compress_type == zipfile.ZIP_STORED, "game.jet NOT STORED!"


if __name__ == "__main__":
    main()
