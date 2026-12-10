#!/usr/bin/env python3
"""Sim for projeto 116 loader (src/loader_p116.cpp + block_*.cpp).

Checks, against the PRISTINE 32-bit game lib from the 116 APK:
  1. SYMBOLS: every mangled name passed to resolve_sym2() exists in the
     game lib's dynamic symbol table (function or data object, st_value != 0).
  2. HOOKS: every install_hook_stub / install_hook_stub_10 /
     install_hook_arm / check_hook / check_hook_10 call site in the
     block files resolves its target to an address in the game lib, and:
       - install_hook_stub / install_hook_arm targets are 0 mod 4,
       - install_hook_stub_10 targets are 2 mod 4,
       - the expected prologue bytes (the kHead array passed to
         check_hook/check_hook_10, or the head array passed to
         install_hook_arm) match the bytes in the pristine .so.
     Targets are resolved by data-flow: the latest assignment to the
     target variable BEFORE the call site (handles `& ~1` Thumb-bit
     clearing, `var = other_var`, and `var = base + const`).
  3. FIXED OFFSETS: every gofm(0x...) offset is inside the .so file.
  4. NATIVES (v4): the loader's natives_table.inc has 79 entries,
     identical to the bridge's table, and every Java_* symbol resolves
     in the game lib or the fmod/fmodstudio libs from the 116 APK.

A site that cannot be resolved statically is reported UNRESOLVED (not
passed silently). Exit code 0 only when there are 0 FAIL and 0 UNRESOLVED.

Usage: python3 sim_p116.py [game_lib] [src_dir]
Defaults: work/apk116/lib/arm64-v8a/libgofm_arm32.so and src/
"""
import re
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent  # new-project/
GAME = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "work/apk116/lib/arm64-v8a/libgofm_arm32.so"
SRC = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / "src"

fails, passes, unresolved = [], [], []


def ok(msg):
    passes.append(msg)


def fail(msg):
    fails.append(msg)


def unres(msg):
    unresolved.append(msg)


# ---------------------------------------------------------------- ELF
def read_dynsym(path):
    out = subprocess.run(["readelf", "--dyn-syms", "-W", str(path)],
                         capture_output=True, text=True, check=True).stdout
    syms = {}
    for line in out.splitlines():
        m = re.match(r"\s*\d+:\s+([0-9a-f]+)\s+\d+\s+(\w+)\s+\w+\s+\w+\s+\w+\s+(\S+)", line)
        if not m:
            continue
        val = int(m.group(1), 16)
        typ = m.group(2)
        name = m.group(3)
        if name and name != "0":
            syms[name] = (val, typ)
    return syms


def phdrs(path):
    out = subprocess.run(["readelf", "-l", "-W", str(path)],
                         capture_output=True, text=True, check=True).stdout
    segs = []
    for line in out.splitlines():
        m = re.match(r"\s+LOAD\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)", line)
        if m:
            off, va, _, filesz, _ = (int(x, 16) for x in m.groups())
            segs.append((off, va, filesz))
    return segs


def va_to_off(va, segs):
    for off, vaddr, filesz in segs:
        if vaddr <= va < vaddr + filesz:
            return off + (va - vaddr)
    return None


# ---------------------------------------------------------------- source
def join_strings(text):
    """Join adjacent C++ string literals: "AAA" "BBB" -> "AAABBB"."""
    pat = re.compile(r'"([^"\\]*)"\s*"([^"\\]*)"')
    # repeat until fixpoint (handles 3+ parts)
    while True:
        t2 = pat.sub(lambda m: '"%s%s"' % (m.group(1), m.group(2)), text)
        if t2 == text:
            return text
        text = t2


MANGLED = re.compile(r'resolve_sym2\(\s*"([^"]+)"\s*\)')
GOFM = re.compile(r'gofm\(\s*(0x[0-9a-fA-F]+|\d+)\s*\)')
# integer consts: constexpr/const ... NAME = 0x..; (also static)
CONSTDEF = re.compile(
    r'(?:static\s+|constexpr\s+|const\s+)+(?:uint32_t|uintptr_t|int|unsigned|uint16_t)\s+'
    r'([A-Za-z_][A-Za-z0-9_]*)\s*=\s*(0x[0-9a-fA-F]+|\d+)\s*;')
# var = resolve_sym2("...") [& ~1]
ASSIGN_SYM = re.compile(
    r'([A-Za-z_][A-Za-z0-9_]*)\s*=\s*resolve_sym2\(\s*"([^"]+)"\s*\)'
    r'\s*(?:&\s*~\s*1\s*u?)?')
# var = other_var [& ~1]
ASSIGN_VAR = re.compile(
    r'([A-Za-z_][A-Za-z0-9_]*)\s*=\s*([A-Za-z_][A-Za-z0-9_]*)\s*(?:&\s*~\s*1\s*u?)?\s*;')
# var = base + const   (const = literal or identifier)
ASSIGN_ADD = re.compile(
    r'([A-Za-z_][A-Za-z0-9_]*)\s*=\s*([A-Za-z_][A-Za-z0-9_]*)\s*\+\s*'
    r'(0x[0-9a-fA-F]+|\d+|[A-Za-z_][A-Za-z0-9_]*)\s*;')
ARR = re.compile(
    r'(?:static\s+)?const\s+uint(16|32)_t\s+([A-Za-z_][A-Za-z0-9_]*)\s*'
    r'\[\s*\d*\s*\]\s*=\s*\{([^}]*)\};')
HOOK = re.compile(
    r'(install_hook_stub_10|install_hook_stub|install_hook_arm|'
    r'check_hook_10|check_hook)\s*\(')
# Helper wrappers that install hooks via a (fn, prologue) pair:
#   name -> (target kind, target arg, prologue arg, n: int or "arg2")
#   target kind "addr" = an address expression; "symbol" = a mangled-name
#   string (BdWrap resolves it itself).
HELPERS = {
    "TutWrap": ("addr", 0, 1, 4),
    "TutProbe": ("addr", 0, 1, "arg2"),
    "HangarProbe": ("addr", 0, 1, "arg2"),
    "BdWrap": ("symbol", 0, 1, 4),
}
HELPER_DEF = re.compile(
    r'(WrapThumb|ProbeThumb|BdWrap)\s*\([^;{]*\)\s*\n?\s*\{')
HELPER_CALL = re.compile(r'\b(TutWrap|TutProbe|HangarProbe|BdWrap)\s*\(')


def strip_strings_comments(text):
    """Remove // comments, /* */ comments and string/char literals.
    Every removed character is replaced by a space (newlines kept), so
    positions in the result match positions in the original text."""
    chars = list(text)
    i = 0
    n = len(text)
    while i < n:
        c = text[i]
        if c == "/" and i + 1 < n and text[i + 1] == "/":
            j = text.find("\n", i)
            if j == -1:
                j = n
            for k in range(i, j):
                chars[k] = " "
            i = j
        elif c == "/" and i + 1 < n and text[i + 1] == "*":
            j = text.find("*/", i + 2)
            if j == -1:
                j = n - 2
            for k in range(i, j + 2):
                if chars[k] != "\n":
                    chars[k] = " "
            i = j + 2
        elif c == '"':
            j = i + 1
            while j < n and text[j] != '"':
                if text[j] == "\\":
                    j += 1
                j += 1
            for k in range(i, min(j + 1, n)):
                if chars[k] != "\n":
                    chars[k] = " "
            i = min(j + 1, n)
        elif c == "'":
            j = i + 1
            while j < n and text[j] != "'":
                if text[j] == "\\":
                    j += 1
                j += 1
            for k in range(i, min(j + 1, n)):
                if chars[k] != "\n":
                    chars[k] = " "
            i = min(j + 1, n)
        else:
            i += 1
    return "".join(chars)


def func_spans(text):
    """(start, end) spans of the WrapThumb/ProbeThumb/BdWrap definitions."""
    clean = strip_strings_comments(text)
    spans = []
    for m in HELPER_DEF.finditer(clean):
        brace = clean.find("{", m.start())
        if brace == -1:
            continue
        depth = 0
        i = brace
        while i < len(clean):
            if clean[i] == "{":
                depth += 1
            elif clean[i] == "}":
                depth -= 1
                if depth == 0:
                    spans.append((m.start(), i + 1))
                    break
            i += 1
    return spans


def split_args(snippet):
    """Split the argument list of a call starting at snippet[0]=='('."""
    depth = 0
    args = []
    cur = ""
    i = 1
    while i < len(snippet):
        c = snippet[i]
        if c == "(":
            depth += 1
            cur += c
        elif c == ")":
            if depth == 0:
                args.append(cur)
                return args
            depth -= 1
            cur += c
        elif c == "," and depth == 0:
            args.append(cur)
            cur = ""
        else:
            cur += c
        i += 1
    return args


def parse_numbers(s):
    out = []
    for tok in s.split(","):
        tok = tok.strip()
        if not tok:
            continue
        try:
            out.append(int(tok, 0))
        except ValueError:
            out.append(None)
    return out


def main():
    data = Path(GAME).read_bytes()
    segs = phdrs(GAME)
    dynsym = read_dynsym(GAME)
    print(f"game lib: {GAME} ({len(data)} bytes, {len(dynsym)} dynsyms)")

    files = sorted(SRC.glob("block_*.cpp"))
    loader = SRC / "loader_p116.cpp"
    all_files = files + ([loader] if loader.exists() else [])
    src_text = {}
    for f in all_files:
        src_text[f.name] = join_strings(f.read_text(errors="replace"))

    # ---- 1. symbols ----
    all_mangled = set()
    for text in src_text.values():
        for m in MANGLED.finditer(text):
            all_mangled.add(m.group(1))
    print(f"\n[1] symbols: {len(all_mangled)} distinct mangled names in resolve_sym2()")
    missing = 0
    for name in sorted(all_mangled):
        if name not in dynsym:
            fail(f"SYMBOL missing from game dynsym: {name}")
            missing += 1
        else:
            val, typ = dynsym[name]
            if val == 0:
                fail(f"SYMBOL has st_value 0: {name}")
                missing += 1
            elif typ not in ("FUNC", "NOTYPE", "GNU_IFUNC", "OBJECT"):
                fail(f"SYMBOL unexpected type {typ}: {name}")
                missing += 1
            else:
                ok(f"SYMBOL {name} = 0x{val:x} ({typ})")
    print(f"    pass {len(all_mangled) - missing}, fail {missing}")

    # ---- per-file: consts, arrays, assignments (position-ordered) ----
    consts = {}    # (file, name) -> int
    # arrays are function-scoped (several `kHead` per file with different
    # values) — keep them as a position-ordered list per file and resolve
    # the LATEST definition before the use site, like assignments.
    arrays = {}    # file -> list of (pos, name, width, [ints])
    assigns = {}   # file -> list of (pos, var, kind, payload)
    for fname, text in src_text.items():
        consts_f = {}
        for m in CONSTDEF.finditer(text):
            consts_f[m.group(1)] = int(m.group(2), 0)
        for k, v in consts_f.items():
            consts[(fname, k)] = v
        arrs = []
        for m in ARR.finditer(text):
            arrs.append((m.start(), m.group(2), int(m.group(1)), parse_numbers(m.group(3))))
        arrs.sort(key=lambda t: t[0])
        arrays[fname] = arrs
        lst = []
        for m in ASSIGN_SYM.finditer(text):
            var, name = m.group(1), m.group(2)
            # the `& ~1` Thumb-bit clear may be consumed by the match or
            # sit just after it (possibly on the next line) — check both
            window = text[m.start():m.end() + 20]
            clear = bool(re.search(r'&\s*~\s*1', window))
            lst.append((m.start(), var, "sym", (name, clear)))
        for m in ASSIGN_VAR.finditer(text):
            # skip the ones already captured as ASSIGN_SYM (they contain resolve_sym2, not a bare var)
            if "resolve_sym2" in text[max(0, m.start() - 5):m.end()]:
                continue
            var, other = m.group(1), m.group(2)
            window = text[m.start():m.end() + 20]
            clear = bool(re.search(r'&\s*~\s*1', window))
            # avoid matching the var name of a declaration like "uintptr_t x = y" where y is a type — only if other is a known var is it resolved later
            lst.append((m.start(), var, "var", (other, clear)))
        for m in ASSIGN_ADD.finditer(text):
            var, base, c = m.group(1), m.group(2), m.group(3)
            lst.append((m.start(), var, "add", (base, c)))
        lst.sort(key=lambda t: t[0])
        assigns[fname] = lst

    def resolve_array(fname, name, before_pos):
        """Latest array definition with this name before before_pos."""
        best = None
        for pos, n, width, vals in arrays.get(fname, []):
            if n == name and pos < before_pos:
                best = (width, vals)
        return best

    def resolve_var(fname, var, before_pos, depth=0):
        """Latest assignment to var before before_pos; returns VA or None."""
        if depth > 4:
            return None
        best = None
        for pos, v, kind, payload in assigns.get(fname, []):
            if v == var and pos < before_pos:
                best = (pos, kind, payload)
        if best is None:
            return None
        _, kind, payload = best
        if kind == "sym":
            name, clear = payload
            if name not in dynsym:
                return None
            va = dynsym[name][0]
            return va & ~1 if clear else va
        if kind == "var":
            other, clear = payload
            va = resolve_var(fname, other, best[0], depth + 1)
            if va is None:
                return None
            return va & ~1 if clear else va
        if kind == "add":
            base, c = payload
            va = resolve_var(fname, base, best[0], depth + 1)
            if va is None:
                return None
            if re.fullmatch(r"0x[0-9a-fA-F]+|\d+", c):
                off = int(c, 0)
            elif (fname, c) in consts:
                off = consts[(fname, c)]
            else:
                return None
            return va + off
        return None

    # ---- 2. hook sites (block files only) ----
    print("\n[2] hook sites (alignment + prologue bytes)")
    n_hook = n_ok = 0
    helper_spans = {fname: func_spans(text) for fname, text in src_text.items()}

    def inside_helper(fname, pos):
        return any(a <= pos < b for a, b in helper_spans.get(fname, []))

    def verify_target(fname, target_expr, pos, kind, prologue_arg, n_half):
        """Resolve target_expr to a VA, check alignment (8-byte hook: 0 mod 4)
        and, if prologue_arg names an array, the first n_half halfwords."""
        nonlocal n_ok
        va = None
        how = ""
        mm = MANGLED.search(target_expr)
        gm = GOFM.search(target_expr)
        if mm:
            if mm.group(1) in dynsym:
                va = dynsym[mm.group(1)][0]
                how = f"resolve_sym2({mm.group(1)[:40]}...)"
            else:
                fail(f"HOOK {kind} target symbol missing: {mm.group(1)} ({fname})")
                return
        elif gm:
            va = int(gm.group(1), 0)
            how = f"gofm({gm.group(1)})"
        elif re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", target_expr):
            va = resolve_var(fname, target_expr, pos)
            how = f"var {target_expr}"
            if va is None:
                unres(f"HOOK {kind} target var not resolved: {target_expr} ({fname})")
                return
        elif re.fullmatch(r"0x[0-9a-fA-F]+", target_expr):
            va = int(target_expr, 0)
            how = "literal"
        else:
            vm = re.match(r"\(?([A-Za-z_][A-Za-z0-9_]*)", target_expr)
            if vm:
                va = resolve_var(fname, vm.group(1), pos)
                how = f"var-expr {target_expr}"
            if va is None:
                unres(f"HOOK {kind} target expr not resolved: {target_expr} ({fname})")
                return
        # the call site itself may clear the Thumb bit (`& ~1`)
        if re.search(r'&\s*~\s*1', target_expr):
            va &= ~1
        if (va & 3) != 0:
            fail(f"HOOK {kind} target 0x{va:x} is {va & 3} mod 4, want 0 ({fname}, {how})")
            return
        if prologue_arg is not None:
            r = resolve_array(fname, prologue_arg.strip(), pos)
            if r is None:
                unres(f"HOOK {kind} expected-bytes array not found: {prologue_arg} ({fname}, target 0x{va:x})")
                return
            width, expect = r
            if width != 16:
                unres(f"HOOK {kind} prologue array not uint16_t: {prologue_arg} ({fname})")
                return
            if n_half is not None:
                expect = expect[:n_half]
            off = va_to_off(va, segs)
            if off is None:
                fail(f"HOOK {kind} target 0x{va:x} outside LOAD segments ({fname})")
                return
            got = [struct.unpack_from("<H", data, off + 2 * j)[0]
                   for j, e in enumerate(expect) if e is not None]
            if len(got) != len(expect) or any(e is None for e in expect):
                unres(f"HOOK {kind} expected bytes not literal: target 0x{va:x} ({fname})")
                return
            if got != expect:
                fail(f"HOOK {kind} prologue mismatch at 0x{va:x} ({fname}): "
                     f"expected {[hex(x) for x in expect]}, got {[hex(x) for x in got]}")
                return
        n_ok += 1
        ok(f"HOOK {kind} target 0x{va:x} ({va & 3} mod 4, {how}) [{fname}]"
           + (" prologue OK" if prologue_arg is not None else ""))

    for f in files:
        fname = f.name
        text = src_text[fname]
        for m in HOOK.finditer(text):
            kind = m.group(1)
            start = m.start()
            if inside_helper(fname, start):
                continue  # verified via the helper's call sites, below
            paren = text.find("(", start)
            args = split_args(text[paren:paren + 500])
            if not args:
                continue
            target_expr = args[0].strip()
            n_hook += 1
            va = None
            how = ""
            mm = MANGLED.search(target_expr)
            gm = GOFM.search(target_expr)
            if mm:
                if mm.group(1) in dynsym:
                    va = dynsym[mm.group(1)][0]
                    how = f"resolve_sym2({mm.group(1)[:40]}...)"
                else:
                    fail(f"HOOK {kind} target symbol missing: {mm.group(1)} ({fname})")
                    continue
            elif gm:
                va = int(gm.group(1), 0)
                how = f"gofm({gm.group(1)})"
            elif re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", target_expr):
                va = resolve_var(fname, target_expr, start)
                how = f"var {target_expr}"
                if va is None:
                    unres(f"HOOK {kind} target var not resolved: {target_expr} ({fname})")
                    continue
            elif re.fullmatch(r"0x[0-9a-fA-F]+", target_expr):
                va = int(target_expr, 0)
                how = "literal"
            else:
                vm = re.match(r"\(?([A-Za-z_][A-Za-z0-9_]*)", target_expr)
                if vm:
                    va = resolve_var(fname, vm.group(1), start)
                    how = f"var-expr {target_expr}"
                if va is None:
                    unres(f"HOOK {kind} target expr not resolved: {target_expr} ({fname})")
                    continue
            want = 0 if kind in ("install_hook_stub", "install_hook_arm", "check_hook") else 2
            if (va & 3) != want:
                fail(f"HOOK {kind} target 0x{va:x} is {va & 3} mod 4, want {want} ({fname}, {how})")
                continue
            expect = None
            width = 2
            if kind in ("check_hook", "check_hook_10") and len(args) >= 2:
                arr = args[1].strip()
                r = resolve_array(fname, arr, start)
                if r is not None:
                    width, expect = r
                else:
                    unres(f"HOOK {kind} expected-bytes array not found: {arr} ({fname}, target 0x{va:x})")
            elif kind == "install_hook_arm" and len(args) >= 2:
                arr = args[1].strip()
                r = resolve_array(fname, arr, start)
                if r is not None:
                    width, expect = r
                else:
                    unres(f"HOOK {kind} head array not found: {arr} ({fname}, target 0x{va:x})")
            if expect is not None:
                off = va_to_off(va, segs)
                if off is None:
                    fail(f"HOOK {kind} target 0x{va:x} outside LOAD segments ({fname})")
                    continue
                got = []
                bad = False
                step = 2 if width == 16 else 4
                for j, e in enumerate(expect):
                    if e is None:
                        bad = True
                        break
                    if width == 16:
                        got.append(struct.unpack_from("<H", data, off + 2 * j)[0])
                    else:
                        got.append(struct.unpack_from("<I", data, off + 4 * j)[0])
                if bad:
                    unres(f"HOOK {kind} expected bytes not literal: target 0x{va:x} ({fname})")
                    continue
                if got != expect:
                    fail(f"HOOK {kind} prologue mismatch at 0x{va:x} ({fname}): "
                         f"expected {[hex(x) for x in expect]}, got {[hex(x) for x in got]}")
                    continue
            n_ok += 1
            ok(f"HOOK {kind} target 0x{va:x} ({va & 3} mod 4, {how}) [{fname}]"
               + (" prologue OK" if expect is not None else ""))
    print(f"    hook sites: {n_hook}, ok {n_ok}")

    # ---- 2b. helper-wrapper call sites (TutWrap/TutProbe/HangarProbe/BdWrap) ----
    print("\n[2b] helper-wrapper call sites")
    n_help = 0
    for f in files:
        fname = f.name
        text = src_text[fname]
        for m in HELPER_CALL.finditer(text):
            name = m.group(1)
            start = m.start()
            paren = text.find("(", start)
            # skip the helper's own DEFINITION (next non-ws char after the
            # matching close paren is '{', not ';' / ')' / ',')
            depth = 0
            j = paren
            end = -1
            while j < len(text):
                if text[j] == "(":
                    depth += 1
                elif text[j] == ")":
                    depth -= 1
                    if depth == 0:
                        end = j + 1
                        break
                j += 1
            if end == -1:
                continue
            k = end
            while k < len(text) and text[k] in " \t\r\n":
                k += 1
            if k < len(text) and text[k] == "{":
                continue  # a definition, not a call
            args = split_args(text[paren:paren + 600])
            if not args:
                continue
            tkind, ti, pi, nspec = HELPERS[name]
            if len(args) <= max(ti, pi):
                continue
            n_hook += 1
            n_help += 1
            target_expr = args[ti].strip()
            prologue_arg = args[pi].strip()
            n_half = None
            if nspec == "arg2":
                try:
                    n_half = int(args[2].strip(), 0)
                except ValueError:
                    n_half = None
            else:
                n_half = nspec
            if tkind == "symbol":
                # BdWrap: first arg is a mangled-name string literal; the
                # helper clears the Thumb bit itself (resolve_sym2 & ~1u).
                sm = re.search(r'"([^"]+)"', target_expr)
                if not sm or sm.group(1) not in dynsym:
                    fail(f"HELPER {name} symbol missing: {target_expr} ({fname})")
                    continue
                va = dynsym[sm.group(1)][0] & ~1
                if (va & 3) != 0:
                    fail(f"HELPER {name} target 0x{va:x} is {va & 3} mod 4, want 0 ({fname})")
                    continue
                r = resolve_array(fname, prologue_arg.strip(), start)
                if r is None:
                    unres(f"HELPER {name} prologue array not found: {prologue_arg} ({fname}, target 0x{va:x})")
                    continue
                width, expect = r
                if width != 16:
                    unres(f"HELPER {name} prologue array not uint16_t: {prologue_arg} ({fname})")
                    continue
                expect = expect[:n_half] if n_half is not None else expect
                off = va_to_off(va, segs)
                if off is None:
                    fail(f"HELPER {name} target 0x{va:x} outside LOAD segments ({fname})")
                    continue
                got = [struct.unpack_from("<H", data, off + 2 * j)[0]
                       for j, e in enumerate(expect) if e is not None]
                if len(got) != len(expect) or any(e is None for e in expect):
                    unres(f"HELPER {name} expected bytes not literal: target 0x{va:x} ({fname})")
                    continue
                if got != expect:
                    fail(f"HELPER {name} prologue mismatch at 0x{va:x} ({fname}): "
                         f"expected {[hex(x) for x in expect]}, got {[hex(x) for x in got]}")
                    continue
                n_ok += 1
                ok(f"HELPER {name} target 0x{va:x} (0 mod 4) [{fname}] prologue OK")
            else:
                verify_target(fname, target_expr, start,
                              f"helper:{name}", prologue_arg, n_half)
    print(f"    helper call sites: {n_help}")

    # ---- 3. fixed offsets ----
    print("\n[3] fixed gofm() offsets")
    offs = set()
    for text in src_text.values():
        for m in GOFM.finditer(text):
            offs.add(int(m.group(1), 0))
    bad = 0
    for off in sorted(offs):
        if off >= len(data):
            fail(f"OFFSET gofm(0x{off:x}) outside file ({len(data)} bytes)")
            bad += 1
        else:
            ok(f"OFFSET gofm(0x{off:x}) inside file")
    print(f"    offsets: {len(offs)}, outside file: {bad}")

    # ---- 4. exported natives (v3: register_exported_natives) ----
    print("\n[4] exported natives (register_exported_natives)")
    bridge_inc = Path("/home/hatch/workspace/gof3-apk-analysis/bridge-source-116/src/natives_table.inc")
    loader_inc = SRC / "natives_table.inc"
    if not loader_inc.exists():
        fail("NATIVES src/natives_table.inc missing")
    else:
        lt = loader_inc.read_text(errors="replace")
        entries = re.findall(r'\{\s*"([^"]+)",\s*"([^"]+)",\s*"([^"]+)",\s*"(Java_[^"]+)"\s*\}', lt)
        if len(entries) != 79:
            fail(f"NATIVES table has {len(entries)} entries, expected 79")
        if len({e[3] for e in entries}) != len(entries):
            fail("NATIVES table has duplicate symbols")
        if bridge_inc.exists():
            if bridge_inc.read_bytes() != loader_inc.read_bytes():
                fail("NATIVES loader table differs from bridge natives_table.inc")
            else:
                ok("NATIVES loader table identical to bridge natives_table.inc")
        fmod = GAME.parent / "libfmod_arm32.so"
        fmodstudio = GAME.parent / "libfmodstudio_arm32.so"
        extra = {}
        for p in (fmod, fmodstudio):
            if p.exists():
                extra[p.name] = read_dynsym(p)
        n_ok = 0
        for cls, name, sig, sym in entries:
            where = None
            if sym in dynsym:
                where = GAME.name
            else:
                for lname, ds in extra.items():
                    if sym in ds:
                        where = lname
                        break
            if where is None:
                fail(f"NATIVE {sym} not exported by game/fmod/fmodstudio")
            else:
                n_ok += 1
                ok(f"NATIVE {sym} in {where}")
        print(f"    natives: {len(entries)}, resolved: {n_ok}")
        for w in ("nativeSetDataPaths", "nativeHandleKeyboardInput"):
            if not any(e[1] == w for e in entries):
                fail(f"NATIVES wrapped method {w} missing from table")
            else:
                ok(f"NATIVES wrapped method {w} present")
        built = ROOT / "out" / "libgofm.so"
        if built.exists():
            blob = built.read_bytes()
            for s in (b"registered %d native methods", b"projeto 116 loader v9"):
                if s in blob:
                    ok(f"LOADER contains {s!r}")
                else:
                    fail(f"LOADER missing {s!r}")
        else:
            print("    (out/libgofm.so not built yet — loader string check skipped)")

    # ---- summary ----
    print("\n===== SUMMARY =====")
    print(f"PASS: {len(passes)}")
    print(f"FAIL: {len(fails)}")
    for x in fails:
        print(f"  FAIL {x}")
    print(f"UNRESOLVED: {len(unresolved)}")
    for x in unresolved:
        print(f"  UNRESOLVED {x}")
    return 1 if (fails or unresolved) else 0


if __name__ == "__main__":
    sys.exit(main())
