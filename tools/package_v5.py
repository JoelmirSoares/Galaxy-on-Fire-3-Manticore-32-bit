#!/usr/bin/env python3
"""Package projeto 116 v5 APK from the v4 stage + the new v5 loader +
the bridge OFFLINE AndroidManifest.xml.

- Stage: fresh copy of work/v4/stage/ (verified v4 content: offline dex,
  116 resources, game data), with lib/armeabi-v7a/libgofm.so replaced by
  out/libgofm.so (v5 loader) and AndroidManifest.xml replaced by the
  offline manifest from bridge-source-116/extras/base_clean_delta.zip.
  Why the manifest swap: v4 kept the 116 manifest, which declares 35
  SDK components (Firebase/Facebook/Adjust/GMS/Fyber/Chartboost/Tapjoy/
  Unity/AppLovin) whose classes the offline dex does not contain; the
  app crashed at startup on FirebaseInitProvider. The bridge's offline
  manifest declares only the game's own 7 components, all present in
  the offline dex; its other attributes (version, package, sdk,
  permissions, application icon/label/theme, FileProvider) are
  identical to the 116 manifest, and the 5 resource ids it references
  all resolve in the 116 resources.arsc (kept unchanged).
- Entry order = v4 APK namelist; libgofx.so STORED (like v1-v4),
  everything else DEFLATED. Old META-INF signature files excluded
  (apksigner regenerates them).
- Preserves date_time / external_attr of each v4 APK entry.
Usage: python3 work/v5/package_v5.py
Outputs: work/v5/p116-v5-unsigned.apk
"""
import hashlib
import os
import shutil
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
V4_APK = os.path.join(ROOT, "apk", "GOF3_projeto116_v4.apk")
STAGE = os.path.join(ROOT, "work", "v5", "stage")
LOADER = os.path.join(ROOT, "out", "libgofm.so")
DELTA = os.path.join(
    ROOT, "..", "bridge-source-116", "extras", "base_clean_delta.zip")
OUT = os.path.join(ROOT, "work", "v5", "p116-v5-unsigned.apk")

SKIP = {"META-INF/MANIFEST.MF", "META-INF/P116.SF", "META-INF/P116.RSA",
        "META-INF/ANDROIDD.SF", "META-INF/ANDROIDD.RSA"}
STORED = {"lib/armeabi-v7a/libgofx.so"}


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    if os.path.exists(STAGE):
        shutil.rmtree(STAGE)
    shutil.copytree(os.path.join(ROOT, "work", "v4", "stage"), STAGE)
    shutil.copyfile(LOADER, os.path.join(STAGE, "lib", "armeabi-v7a", "libgofm.so"))
    print("stage ready: v5 loader in place (%s)" % sha256(LOADER)[:16])
    with zipfile.ZipFile(DELTA) as z:
        data = z.read("AndroidManifest.xml")
        with open(os.path.join(STAGE, "AndroidManifest.xml"), "wb") as f:
            f.write(data)
        print("stage ready: AndroidManifest.xml replaced by offline manifest "
              "(%d bytes, SHA %s)" % (len(data),
                                      hashlib.sha256(data).hexdigest()[:16]))
        # sanity: offline dex still in place from the v4 stage
        for name in ("classes.dex", "classes2.dex"):
            p = os.path.join(STAGE, name)
            print("stage check: %s %d bytes SHA %s"
                  % (name, os.path.getsize(p), sha256(p)[:16]))

    v4 = zipfile.ZipFile(V4_APK)
    order = v4.namelist()
    infos = {i.filename: i for i in v4.infolist()}
    on_disk = set()
    for root, _, files in os.walk(STAGE):
        for f in files:
            on_disk.add(os.path.relpath(os.path.join(root, f), STAGE).replace(os.sep, "/"))
    missing = [n for n in order if n not in on_disk and n not in SKIP
               and not n.startswith("META-INF/")]
    if missing:
        print("ERRO: entradas da v4 em falta no stage:", missing)
        sys.exit(1)
    extra = on_disk - set(order)
    if extra:
        print("AVISO: ficheiros no stage sem entrada na v4:", sorted(extra))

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
    print("unsigned APK: %s (%d bytes, %d STORED, %d DEFLATED)"
          % (OUT, os.path.getsize(OUT), n_stored, n_deflated))


if __name__ == "__main__":
    main()
