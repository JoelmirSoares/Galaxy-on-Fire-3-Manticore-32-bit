#!/usr/bin/env python3
"""Package projeto 116 v7 APK from the v6 stage + the 116 dex/manifest.

v7 fix (the v6 crash): the offline dex has NO Firebase/GMS/Facebook
classes (1,754 classes, zero "firebase" types), but the game calls them
every frame from InitializeOnlineServices::update:
  update -> PushNotificationWrapper::registerForRemoteNotifications
       -> (tail call, veneer 0x16c6ba4 -> PLT 0xdda128)
       -> JniHelper::callStaticVoidVoidMethod(
              "com/dsfishlabs/gofmanticore/ManticoreFirebaseInstanceIDService",
              "r")
       -> FindClass -> NULL (class not in offline dex)
       -> GetStaticMethodID(NULL, ...) -> JNI DETECTED ERROR abort.
The same tail-call pattern applies to GooglePlayGamesWrapper::
requestAuthentication (GMS) and FacebookWrapper::initialize (Facebook),
both called from the same update() right after, so stubbing one call
would only move the crash to the next. The offline dex was a wrong turn:
the v3 DataController crash was the DEFLATED game.jet (fixed in v6 by
STORED packaging), not the Adjust SDK (its Logger.Assert only logs).
The bridge APK ships the INTACT 116 dex + 116 manifest and works, so
v7 goes back to them.

- Stage: fresh copy of work/v6/stage/ (verified v6 content), with
  classes.dex / classes2.dex / AndroidManifest.xml replaced by the
  116 versions (byte-identical to the original 116 APK, verified by
  SHA-256 before packaging), and lib/armeabi-v7a/libgofm.so replaced
  by out/libgofm.so (v7 loader).
- Entry order = v6 APK namelist; compression method per entry = the
  method that entry had in the ORIGINAL 116 APK (397 STORED / 249
  DEFLATED there); entries not present in the 116 APK (the new 32-bit
  libs) keep the v6 treatment: libgofx.so STORED, everything else
  DEFLATED. Old META-INF signature files excluded (apksigner
  regenerates them).
- Preserves date_time / external_attr of each v6 APK entry.
Usage: python3 work/v7/package_v7.py
Outputs: work/v7/p116-v7-unsigned.apk
"""
import hashlib
import os
import shutil
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
V6_APK = os.path.join(ROOT, "apk", "GOF3_projeto116_v6.apk")
APK116 = "/home/hatch/workspace/user/files/gof3_arm64_116_thra.apk"
APK116_DIR = os.path.join(ROOT, "work", "apk116")
STAGE = os.path.join(ROOT, "work", "v7", "stage")
LOADER = os.path.join(ROOT, "out", "libgofm.so")
OUT = os.path.join(ROOT, "work", "v7", "p116-v7-unsigned.apk")

SKIP = {"META-INF/MANIFEST.MF", "META-INF/P116.SF", "META-INF/P116.RSA",
        "META-INF/ANDROIDD.SF", "META-INF/ANDROIDD.RSA"}
STORED_ALWAYS = {"lib/armeabi-v7a/libgofx.so"}
# files reverted to the 116 versions in v7 (must match the 116 APK bytes)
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

    # 2. stage: v6 stage + 116 dex/manifest + v7 loader
    if os.path.exists(STAGE):
        shutil.rmtree(STAGE)
    shutil.copytree(os.path.join(ROOT, "work", "v6", "stage"), STAGE)
    for name in REVERT_116:
        shutil.copyfile(os.path.join(APK116_DIR, name),
                        os.path.join(STAGE, name))
    shutil.copyfile(LOADER, os.path.join(STAGE, "lib", "armeabi-v7a", "libgofm.so"))
    print("stage ready: 116 dex+manifest, v7 loader (%s)" % sha256(LOADER)[:16])
    for name in REVERT_116:
        print("  stage/%s SHA %s" % (name, sha256(os.path.join(STAGE, name))[:16]))

    # 3. zip: entry order from the v6 APK, methods from the 116 APK
    v6 = zipfile.ZipFile(V6_APK)
    order = v6.namelist()
    infos = {i.filename: i for i in v6.infolist()}
    on_disk = set()
    for root, _, files in os.walk(STAGE):
        for f in files:
            on_disk.add(os.path.relpath(os.path.join(root, f), STAGE).replace(os.sep, "/"))
    missing = [n for n in order if n not in on_disk and n not in SKIP
               and not n.startswith("META-INF/")]
    if missing:
        print("ERRO: entradas da v6 em falta no stage:", missing)
        sys.exit(1)
    extra = on_disk - set(order)
    if extra:
        print("AVISO: ficheiros no stage sem entrada na v6:", sorted(extra))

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
        print("assets/game.jet in v7 APK: compress_type=%d (%s), %d bytes"
              % (gi.compress_type,
                 "STORED" if gi.compress_type == zipfile.ZIP_STORED else "DEFLATED",
                 gi.file_size))
        assert gi.compress_type == zipfile.ZIP_STORED, "game.jet NOT STORED!"
        for name in REVERT_116:
            d = z.read(name)
            want = zipfile.ZipFile(APK116).read(name)
            assert d == want, "%s in v7 APK is NOT the 116 bytes!" % name
            print("%s in v7 APK == 116 APK (%d bytes)" % (name, len(d)))


if __name__ == "__main__":
    main()
