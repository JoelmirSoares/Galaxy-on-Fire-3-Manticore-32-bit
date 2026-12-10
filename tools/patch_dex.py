#!/usr/bin/env python3
"""
patch_dex_v3.py — Candidate 2 for the 116 native v3.

Restores the two NOP'd-out loadLibrary invokes in
MainActivity.loadNativeLibraries() by binary patching classes.dex.

Original code (per STOP-REPORT-V3.md, verified by baksmali 3.0.3):
  try { loadLibrary("fmodL"); } catch (UnsatisfiedLinkError) { loadLibrary("fmod"); }
  loadLibrary("gofm");
The bridge project replaced each invoke-static (3 code units = 6 bytes)
with 3 NOPs (opcode 0x00, 6 bytes of 0x00).

This script:
  1. Parses the dex (string_ids / type_ids / proto_ids / method_ids).
  2. Finds string indices for "fmodL", "fmod", "gofm".
  3. Finds the method ref for Ljava/lang/System;->loadLibrary(Ljava/lang/String;)V.
  4. Extracts the exact 6-byte encoding of the existing invoke-static for
     "gofm" (same method, same register v0) — that encoding is reused.
  5. Locates the two NOP blocks (const-string "fmodL" + 6x 0x00, and
     const-string "fmod" + 6x 0x00); each must occur EXACTLY ONCE in the
     dex, in the order fmodL-block < fmod-block < gofm-invoke, close
     together. Otherwise STOP.
  6. Replaces both 6-byte NOP runs with the invoke-static bytes.
  7. Recomputes the dex SHA-1 signature and Adler32 checksum.
  8. Writes the patched dex and prints a full byte-diff proof.

Same-size replacement: no code offset, try/catch range, or debug info
changes. Nothing else in the dex is touched.
"""
import hashlib
import struct
import sys
import zlib

IN_DEX = "classes.dex"
OUT_DEX = "classes_patched.dex"


def u32(b, o):
    return struct.unpack_from("<I", b, o)[0]


def u16(b, o):
    return struct.unpack_from("<H", b, o)[0]


def read_uleb128(b, o):
    result = 0
    shift = 0
    while True:
        byte = b[o]
        o += 1
        result |= (byte & 0x7F) << shift
        if not (byte & 0x80):
            break
        shift += 7
    return result, o


def main():
    with open(IN_DEX, "rb") as f:
        dex = bytearray(f.read())
    print(f"dex size: {len(dex)} bytes")
    assert dex[0:4] == b"dex\n", "not a dex file"

    string_ids_size = u32(dex, 56)
    string_ids_off = u32(dex, 60)
    type_ids_size = u32(dex, 64)
    type_ids_off = u32(dex, 68)
    proto_ids_size = u32(dex, 72)
    proto_ids_off = u32(dex, 76)
    method_ids_size = u32(dex, 88)
    method_ids_off = u32(dex, 92)

    # --- strings ---
    strings = []
    for i in range(string_ids_size):
        off = u32(dex, string_ids_off + 4 * i)
        _ln, p = read_uleb128(dex, off)
        end = dex.index(b"\x00", p)
        strings.append(dex[p:end].decode("utf-8", "surrogateescape"))

    def str_idx(s):
        try:
            return strings.index(s)
        except ValueError:
            raise SystemExit(f"STOP: string {s!r} not found in dex")

    idx_fmodL = str_idx("fmodL")
    idx_fmod = str_idx("fmod")
    idx_gofm = str_idx("gofm")
    print(f"string indices: fmodL={idx_fmodL} fmod={idx_fmod} gofm={idx_gofm}")

    # --- types ---
    types = [strings[u32(dex, type_ids_off + 4 * i)] for i in range(type_ids_size)]

    def type_idx(t):
        return types.index(t)

    # --- protos: find (Ljava/lang/String;)V ---
    proto_target = None
    for i in range(proto_ids_size):
        p = proto_ids_off + 12 * i
        ret = types[u32(dex, p + 4)]
        params_off = u32(dex, p + 8)
        params = []
        if params_off:
            n = u32(dex, params_off)
            params = [types[u16(dex, params_off + 4 + 2 * j)] for j in range(n)]
        if ret == "V" and params == ["Ljava/lang/String;"]:
            proto_target = i
            break
    assert proto_target is not None, "STOP: proto (String;)V not found"

    # --- method ref: Ljava/lang/System;->loadLibrary(Ljava/lang/String;)V ---
    cls_system = type_idx("Ljava/lang/System;")
    name_load = str_idx("loadLibrary")
    loadlib_idx = None
    for i in range(method_ids_size):
        p = method_ids_off + 8 * i
        if u16(dex, p) == cls_system and u16(dex, p + 2) == proto_target \
                and u32(dex, p + 4) == name_load:
            loadlib_idx = i
            break
    assert loadlib_idx is not None, "STOP: System.loadLibrary method ref not found"
    print(f"System.loadLibrary method_idx = {loadlib_idx} (0x{loadlib_idx:04x})")

    # --- locate the existing "gofm" invoke-static, extract its 6 bytes ---
    # const-string v0, "gofm"  = 1a 00 <idx lo> <idx hi>
    pat_gofm_str = bytes([0x1A, 0x00, idx_gofm & 0xFF, (idx_gofm >> 8) & 0xFF])
    gofm_str_hits = []
    start = 0
    while True:
        j = dex.find(pat_gofm_str, start)
        if j < 0:
            break
        gofm_str_hits.append(j)
        start = j + 1
    print(f"const-string 'gofm' occurrences in dex: {len(gofm_str_hits)}")
    invoke_bytes = None
    gofm_invoke_off = None
    for j in gofm_str_hits:
        # invoke-static should follow within ~8 bytes (possible .line is
        # debug info only, not in insns; next insn is the invoke)
        k = j + 4
        if dex[k] == 0x71 and dex[k + 1] == 0x10:
            midx = dex[k + 2] | (dex[k + 3] << 8)
            if midx == loadlib_idx and dex[k + 4] == 0x00 and dex[k + 5] == 0x00:
                invoke_bytes = bytes(dex[k:k + 6])
                gofm_invoke_off = k
                break
    assert invoke_bytes is not None, (
        "STOP: existing invoke-static for 'gofm' not found — cannot reuse encoding")
    print(f"existing invoke-static bytes for 'gofm' at file offset "
          f"0x{gofm_invoke_off:x}: {invoke_bytes.hex(' ')}")

    # --- locate the two NOP blocks ---
    def find_nop_block(str_index, label):
        pat = bytes([0x1A, 0x00, str_index & 0xFF, (str_index >> 8) & 0xFF,
                     0x00, 0x00, 0x00, 0x00, 0x00, 0x00])
        hits = []
        start = 0
        while True:
            j = dex.find(pat, start)
            if j < 0:
                break
            hits.append(j)
            start = j + 1
        assert len(hits) == 1, (
            f"STOP: const-string {label!r} + 6 NOP bytes occurs "
            f"{len(hits)} times (expected exactly 1)")
        return hits[0] + 4  # offset of the NOP run itself

    off_fmodL_nops = find_nop_block(idx_fmodL, "fmodL")
    off_fmod_nops = find_nop_block(idx_fmod, "fmod")
    print(f"NOP block after 'fmodL' at file offset 0x{off_fmodL_nops:x}")
    print(f"NOP block after 'fmod'  at file offset 0x{off_fmod_nops:x}")

    # sanity: order and proximity — all three inside one small method
    assert off_fmodL_nops < off_fmod_nops < gofm_invoke_off, (
        "STOP: blocks not in expected order fmodL < fmod < gofm")
    assert gofm_invoke_off - off_fmodL_nops < 128, (
        "STOP: blocks too far apart — not the same method")
    print("order + proximity OK (same method, <128 bytes apart)")

    # --- patch: replace both 6-byte NOP runs with the invoke-static ---
    for off in (off_fmodL_nops, off_fmod_nops):
        assert dex[off:off + 6] == b"\x00" * 6, f"STOP: bytes at 0x{off:x} not NOPs"
        dex[off:off + 6] = invoke_bytes

    # --- fix dex signature (SHA-1 over bytes[32:]) and checksum (adler32 over bytes[12:]) ---
    sig = hashlib.sha1(bytes(dex[32:])).digest()
    dex[12:32] = sig
    chk = zlib.adler32(bytes(dex[12:])) & 0xFFFFFFFF
    struct.pack_into("<I", dex, 8, chk)
    print(f"new dex signature: {sig.hex()}")
    print(f"new dex checksum: 0x{chk:08x}")

    with open(OUT_DEX, "wb") as f:
        f.write(dex)

    # --- byte-diff proof vs the original dex ---
    with open(IN_DEX, "rb") as f:
        orig = f.read()
    diffs = [i for i in range(len(orig)) if orig[i] != dex[i]]
    print(f"byte diff patched vs original classes.dex: {len(diffs)} byte(s)")
    print(f"  (20 signature bytes + 4 checksum bytes = 24 header bytes are "
          f"expected to change)")
    body_diffs = [i for i in diffs if i >= 32]
    print(f"  body diffs (offset >= 32): {len(body_diffs)}")
    for i in body_diffs:
        print(f"    file offset 0x{i:07x}: 0x{orig[i]:02x} -> 0x{dex[i]:02x}")
    # The invoke encoding is 71 10 a4 f9 00 00: its last two bytes are 0x00,
    # identical to the NOP bytes they replace, so only 8 of the 12 bytes
    # actually change value. The check is: every body diff lies inside one
    # of the two 6-byte NOP runs, and both runs now hold the invoke bytes.
    allowed = set(range(off_fmodL_nops, off_fmodL_nops + 6)) | \
        set(range(off_fmod_nops, off_fmod_nops + 6))
    assert set(body_diffs) <= allowed, (
        "STOP: body diff outside the two 6-byte NOP runs")
    assert bytes(dex[off_fmodL_nops:off_fmodL_nops + 6]) == invoke_bytes, \
        "STOP: fmodL run does not hold the invoke bytes"
    assert bytes(dex[off_fmod_nops:off_fmod_nops + 6]) == invoke_bytes, \
        "STOP: fmod run does not hold the invoke bytes"
    print("PATCH OK: only the two 6-byte NOP runs changed in the dex body")


if __name__ == "__main__":
    main()
