#!/usr/bin/env python3
"""Package projeto 116 v3 APK from the v2 stage + the new v3 loader.

- Stage: fresh copy of work/v2/stage/ (verified v2 content), with
  lib/armeabi-v7a/libgofm.so replaced by out/libgofm.so (v3 loader).
- Entry order = v2 APK namelist; libgofx.so STORED (like v1/v2),
  everything else DEFLATED. Old META-INF signature files excluded
  (apksigner regenerates them).
- Preserves date_time / external_attr of each v2 APK entry.
Usage: python3 work/v3/package_v3.py
Outputs: work/v3/p116-v3-unsigned.apk
"""
import os
import shutil
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
V2_APK = os.path.join(ROOT, "apk", "GOF3_projeto116_v2.apk")
STAGE = os.path.join(ROOT, "work", "v3", "stage")
LOADER = os.path.join(ROOT, "out", "libgofm.so")
OUT = os.path.join(ROOT, "work", "v3", "p116-v3-unsigned.apk")

SKIP = {"META-INF/MANIFEST.MF", "META-INF/P116.SF", "META-INF/P116.RSA",
        "META-INF/ANDROIDD.SF", "META-INF/ANDROIDD.RSA"}
STORED = {"lib/armeabi-v7a/libgofx.so"}


def main():
    if os.path.exists(STAGE):
        shutil.rmtree(STAGE)
    shutil.copytree(os.path.join(ROOT, "work", "v2", "stage"), STAGE)
    shutil.copyfile(LOADER, os.path.join(STAGE, "lib", "armeabi-v7a", "libgofm.so"))
    print("stage ready: v3 loader in place")

    v2 = zipfile.ZipFile(V2_APK)
    order = v2.namelist()
    infos = {i.filename: i for i in v2.infolist()}
    on_disk = set()
    for root, _, files in os.walk(STAGE):
        for f in files:
            on_disk.add(os.path.relpath(os.path.join(root, f), STAGE).replace(os.sep, "/"))
    missing = [n for n in order if n not in on_disk and n not in SKIP
               and not n.startswith("META-INF/")]
    if missing:
        print("ERRO: entradas da v2 em falta no stage:", missing)
        sys.exit(1)
    extra = on_disk - set(order)
    if extra:
        print("AVISO: ficheiros no stage sem entrada na v2:", sorted(extra))

    if os.path.exists(OUT):
        os.remove(OUT)
    n_stored = n_deflated = 0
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
            zi.compress_type = (zipfile.ZIP_STORED if name in STORED
                                else zipfile.ZIP_DEFLATED)
            out.writestr(zi, data)
            if zi.compress_type == zipfile.ZIP_STORED:
                n_stored += 1
            else:
                n_deflated += 1
    print("repack OK: %d stored, %d deflated -> %s" % (n_stored, n_deflated, OUT))


if __name__ == "__main__":
    main()
