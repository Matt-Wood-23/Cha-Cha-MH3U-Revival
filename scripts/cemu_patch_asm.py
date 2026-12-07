"""Assemble Cemu graphic-pack PowerPC patch files into a Cha-Cha patch-set file.

Supports the Cemu patch dialect used by Loc Lac City (and similar packs):
  - [GroupName] headers filtered by --group-suffix or --module-match
  - .origin = codecave (and .origin = 0xADDR)
  - labels (name:), .align N
  - .int, .uint, .short, .ushort, .byte, .float, .double, .string
  - @ha / @h / @l relocation modifiers
  - import.<rpl>.<symbol> references resolved from config/imports.csv
  - $preset references resolved from rules.txt [Default] and recorded for runtime updates
  - 0xADDR = <instruction or directive> site patches

Usage:
  python scripts/cemu_patch_asm.py --name loclac --pack-dir _loclac/pack \\
      --group-suffix _US_v13 --imports config/imports.csv \\
      --cave-base 0x03200000 --out config/patches/loclac.txt --verify
"""
from __future__ import annotations

import argparse
import csv
import glob
import os
import re
import struct
import sys
import zlib
from dataclasses import dataclass, field


def s16(v: int) -> int:
    v &= 0xFFFF
    return v - 0x10000 if v >= 0x8000 else v


def u16_checked(v: int, signed_ok: bool, ctx: str) -> int:
    if signed_ok:
        if -0x8000 <= v <= 0xFFFF:
            return v & 0xFFFF
    else:
        if 0 <= v <= 0xFFFF:
            return v & 0xFFFF
    raise ValueError(f"{ctx}: 16-bit immediate out of range: {v} (0x{v & 0xFFFFFFFF:X})")


def parse_reg(tok: str, prefix: str, ctx: str) -> int:
    t = tok.strip().lower()
    if t.startswith(prefix):
        n = int(t[len(prefix):], 0)
        if 0 <= n <= 31:
            return n
    raise ValueError(f"{ctx}: expected {prefix}0..{prefix}31, got {tok!r}")


def parse_cr(tok: str, ctx: str) -> int:
    t = tok.strip().lower()
    if t.startswith("cr") and len(t) == 3 and t[2].isdigit():
        n = int(t[2])
        if 0 <= n <= 7:
            return n
    raise ValueError(f"{ctx}: expected cr0..cr7, got {tok!r}")


def split_args(s: str) -> list[str]:
    """Split comma-separated operands while respecting quoted strings and parentheses."""
    out: list[str] = []
    cur: list[str] = []
    depth = 0
    in_str = False
    esc = False
    for ch in s:
        if in_str:
            cur.append(ch)
            if esc:
                esc = False
            elif ch == "\\":
                esc = True
            elif ch == '"':
                in_str = False
            continue
        if ch == '"':
            in_str = True
            cur.append(ch)
        elif ch == "(":
            depth += 1
            cur.append(ch)
        elif ch == ")":
            depth -= 1
            cur.append(ch)
        elif ch == "," and depth == 0:
            out.append("".join(cur).strip())
            cur = []
        else:
            cur.append(ch)
    tail = "".join(cur).strip()
    if tail:
        out.append(tail)
    return out


def strip_comment(line: str) -> str:
    """Strip ';' comments outside of double-quoted strings."""
    in_str = False
    esc = False
    for i, ch in enumerate(line):
        if in_str:
            if esc:
                esc = False
            elif ch == "\\":
                esc = True
            elif ch == '"':
                in_str = False
        elif ch == '"':
            in_str = True
        elif ch == ";":
            return line[:i].strip()
    return line.strip()


def decode_c_string(tok: str, ctx: str) -> bytes:
    tok = tok.strip()
    if len(tok) < 2 or tok[0] != '"' or tok[-1] != '"':
        raise ValueError(f"{ctx}: expected quoted string, got {tok!r}")
    inner = tok[1:-1]
    out = bytearray()
    i = 0
    while i < len(inner):
        if inner[i] == "\\" and i + 1 < len(inner):
            nxt = inner[i + 1]
            if nxt == "n":
                out.append(10); i += 2
            elif nxt == "r":
                out.append(13); i += 2
            elif nxt == "t":
                out.append(9); i += 2
            elif nxt == "0":
                out.append(0); i += 2
            elif nxt == "\\":
                out.append(ord("\\")); i += 2
            elif nxt == '"':
                out.append(ord('"')); i += 2
            elif nxt == "x" and i + 3 < len(inner):
                out.append(int(inner[i + 2 : i + 4], 16)); i += 4
            else:
                out.append(ord(nxt)); i += 2
        else:
            out.extend(inner[i].encode("utf-8"))
            i += 1
    out.append(0)
    return bytes(out)


def load_imports(csv_path: str) -> dict[str, int]:
    """Map 'rpl.symbol' (both with and without '.rpl') -> guest stub address."""
    table: dict[str, int] = {}
    with open(csv_path, newline="", encoding="utf-8") as f:
        for row in csv.DictReader(f):
            rpl = row["rpl"].strip()
            fn = row["function"].strip()
            addr = int(row["address"].strip(), 0)
            rpl_short = rpl[:-4] if rpl.endswith(".rpl") else rpl
            table[f"{rpl_short}.{fn}"] = addr
            table[f"{rpl}.{fn}"] = addr
    return table


def load_imports_from_rpx(rpx_path: str) -> dict[str, int]:
    """Read import stub addresses directly from an ELF/RPX (decompressing sections with SHF_RPL_ZLIB 0x08000000)."""
    with open(rpx_path, "rb") as f:
        raw = f.read()
    e_shoff, = struct.unpack_from(">I", raw, 32)
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from(">HHH", raw, 46)
    secs: list[tuple[tuple[int, ...], bytes]] = []
    for i in range(e_shnum):
        sh = struct.unpack_from(">10I", raw, e_shoff + i * e_shentsize)
        data = b""
        if sh[1] != 8 and sh[5] > 0:
            blob = raw[sh[4] : sh[4] + sh[5]]
            if sh[2] & 0x08000000:
                uncomp_sz, = struct.unpack_from(">I", blob, 0)
                data = zlib.decompress(blob[4:])
                if len(data) != uncomp_sz:
                    raise ValueError(f"{rpx_path}: section {i} decompressed to {len(data)} != {uncomp_sz}")
            else:
                data = blob
        secs.append((sh, data))
    shstr = secs[e_shstrndx][1]

    def cstr(buf: bytes, off: int) -> str:
        end = buf.index(b"\x00", off)
        return buf[off:end].decode("ascii", errors="replace")

    sec_names = [cstr(shstr, sh[0]) for sh, _ in secs]
    symtab = next((d for (sh, d), n in zip(secs, sec_names) if sh[1] == 2), None)
    strtab = next((d for (_, d), n in zip(secs, sec_names) if n == ".strtab"), None)
    if symtab is None or strtab is None:
        raise ValueError(f"{rpx_path}: missing .symtab or .strtab")
    table: dict[str, int] = {}
    for off in range(0, len(symtab), 16):
        st_name, st_value, _, st_info, _, st_shndx = struct.unpack_from(">IIIBBH", symtab, off)
        if st_shndx < len(secs) and (st_info & 0xF) != 3:
            sn = sec_names[st_shndx]
            if sn.startswith(".fimport_") or sn.startswith(".dimport_"):
                rpl = sn[9:]
                fn = cstr(strtab, st_name)
                rpl_short = rpl[:-4] if rpl.endswith(".rpl") else rpl
                table[f"{rpl_short}.{fn}"] = st_value
                table[f"{rpl}.{fn}"] = st_value
    return table


def load_rules_defaults(rules_path: str) -> dict[str, int]:
    defaults: dict[str, int] = {}
    if not rules_path or not os.path.exists(rules_path):
        return defaults
    in_default = False
    with open(rules_path, encoding="utf-8") as f:
        for raw in f:
            line = raw.split("#", 1)[0].split(";", 1)[0].strip()
            if not line:
                continue
            if line.startswith("[") and line.endswith("]"):
                in_default = line[1:-1].strip().lower() == "default"
                continue
            if in_default and "=" in line:
                k, v = line.split("=", 1)
                k = k.strip()
                if k.startswith("$"):
                    defaults[k[1:]] = int(v.strip(), 0)
    return defaults


@dataclass
class ExprResult:
    value: int
    presets: list[str] = field(default_factory=list)
    imports: list[tuple[str, int]] = field(default_factory=list)
    reloc: str | None = None  # None, "ha", "h", "l"


def eval_expr(expr: str, labels: dict[str, int], imports: dict[str, int],
              presets: dict[str, int], ctx: str) -> ExprResult:
    s = expr.strip()
    reloc: str | None = None
    for suf in ("@ha", "@h", "@l"):
        if s.endswith(suf):
            reloc = suf[1:]
            s = s[:-len(suf)].strip()
            break

    used_presets: list[str] = []
    used_imports: list[tuple[str, int]] = []

    # Tokenize identifiers (including dotted import.rpl.sym and $preset), numbers, operators
    token_re = re.compile(
        r"(0x[0-9A-Fa-f]+|0b[01]+|\d+|\$[A-Za-z_][A-Za-z0-9_]*|"
        r"import\.[A-Za-z0-9_.]+|[A-Za-z_][A-Za-z0-9_]*|<<|>>|[+\-*|&^~()])"
    )
    pos = 0
    py_parts: list[str] = []
    while pos < len(s):
        if s[pos].isspace():
            pos += 1
            continue
        m = token_re.match(s, pos)
        if not m:
            raise ValueError(f"{ctx}: unexpected token in expression {expr!r} at {s[pos:]!r}")
        tok = m.group(1)
        pos = m.end()
        if tok.startswith("$"):
            pname = tok[1:]
            used_presets.append(pname)
            py_parts.append(str(presets.get(pname, 0)))
        elif tok.startswith("import."):
            imp_key = tok[len("import."):]
            if imp_key not in imports:
                raise ValueError(f"{ctx}: unknown import {tok!r}")
            addr = imports[imp_key]
            used_imports.append((imp_key, addr))
            py_parts.append(str(addr))
        elif tok[0].isdigit():
            py_parts.append(str(int(tok, 0)))
        elif tok[0].isalpha() or tok[0] == "_":
            if tok not in labels:
                raise ValueError(f"{ctx}: unknown symbol {tok!r} in {expr!r}")
            py_parts.append(str(labels[tok]))
        else:
            py_parts.append(tok)

    val = int(eval(" ".join(py_parts), {"__builtins__": {}}, {}))
    if reloc == "l":
        val = val & 0xFFFF
    elif reloc == "h":
        val = (val >> 16) & 0xFFFF
    elif reloc == "ha":
        val = ((val + 0x8000) >> 16) & 0xFFFF
    return ExprResult(val, used_presets, used_imports, reloc)


def parse_disp_reg(operand: str, ctx: str) -> tuple[str, int]:
    """Parse 'disp(rA)' into (disp_expr, rA)."""
    m = re.match(r"^(.+?)\(\s*([rR]\d+)\s*\)$", operand.strip())
    if not m:
        raise ValueError(f"{ctx}: expected disp(rA), got {operand!r}")
    return m.group(1).strip(), parse_reg(m.group(2), "r", ctx)


# PPC instruction encoders ---------------------------------------------------

D_LOAD_STORE = {
    "lwz": 32, "lwzu": 33, "lbz": 34, "lbzu": 35,
    "stw": 36, "stwu": 37, "stb": 38, "stbu": 39,
    "lhz": 40, "lhzu": 41, "lha": 42, "lhau": 43,
    "sth": 44, "sthu": 45,
}
FP_D_LOAD_STORE = {
    "lfs": 48, "lfsu": 49, "lfd": 50, "lfdu": 51,
    "stfs": 52, "stfsu": 53, "stfd": 54, "stfdu": 55,
}
X_LOAD_STORE = {
    "lwzx": 23, "lwzux": 55, "lbzx": 87, "lbzux": 119,
    "stwx": 151, "stwux": 183, "stbx": 215, "stbux": 247,
    "lhzx": 279, "lhzux": 311, "lhax": 343, "lhaux": 375,
    "sthx": 407, "sthux": 439,
}
FP_X_LOAD_STORE = {
    "lfsx": 535, "lfsux": 567, "lfdx": 599, "lfdux": 631,
    "stfsx": 663, "stfsux": 695, "stfdx": 727, "stfdux": 759,
    "stfiwx": 983,
}
# Conditional branches: (BO, BI_offset_within_cr)
COND_BRANCHES = {
    "blt": (12, 0), "bgt": (12, 1), "beq": (12, 2), "bso": (12, 3), "bun": (12, 3),
    "bge": (4, 0),  "ble": (4, 1),  "bne": (4, 2),  "bns": (4, 3),  "bnu": (4, 3),
}
COND_BLR = {
    "bltlr": (12, 0), "bgtlr": (12, 1), "beqlr": (12, 2), "bsolr": (12, 3),
    "bgelr": (4, 0),  "blelr": (4, 1),  "bnelr": (4, 2),  "bnslr": (4, 3),
}
# Logical/shift X-form: op=31, S in 6..10, A in 11..15, B in 16..20, xo
LOGICAL_X = {
    "and": 28, "andc": 60, "or": 444, "orc": 412,
    "xor": 316, "nor": 124, "nand": 476, "eqv": 284,
    "slw": 24, "srw": 536, "sraw": 792,
}
# Arithmetic X-form: op=31, D in 6..10, A in 11..15, B in 16..20, xo
ARITH_X = {
    "add": 266, "addc": 10, "adde": 138,
    "subf": 40, "subfc": 8, "subfe": 136,
    "mullw": 235, "mulhw": 75, "mulhwu": 11,
    "divw": 491, "divwu": 459,
}
# FP 3-arg (fD, fA, fB): op, xo
FP_AB = {
    "fadds": (59, 21), "fsubs": (59, 20), "fdivs": (59, 18),
    "fadd": (63, 21),  "fsub": (63, 20),  "fdiv": (63, 18),
}
# FP 3-arg (fD, fA, fC): op, xo
FP_AC = {
    "fmuls": (59, 25), "fmul": (63, 25),
}
# FP 4-arg (fD, fA, fC, fB): op, xo
FP_ACB = {
    "fmadds": (59, 29), "fmsubs": (59, 28), "fnmadds": (59, 31), "fnmsubs": (59, 30),
    "fmadd": (63, 29),  "fmsub": (63, 28),  "fnmadd": (63, 31),  "fnmsub": (63, 30),
    "fsel": (63, 23),
}
# FP 2-arg (fD, fB): op, xo
FP_B = {
    "fres": (59, 24), "fsqrts": (59, 22),
    "frsqrte": (63, 26), "frsp": (63, 12), "fmr": (63, 72),
    "fneg": (63, 40), "fabs": (63, 264), "fnabs": (63, 136),
    "fctiw": (63, 14), "fctiwz": (63, 15), "fsqrt": (63, 22),
}


@dataclass
class AsmInsnResult:
    word: int
    presets: list[str] = field(default_factory=list)
    imports: list[tuple[str, int]] = field(default_factory=list)


def assemble_insn(text: str, pc: int, labels: dict[str, int], imports: dict[str, int],
                  presets: dict[str, int], ctx: str) -> AsmInsnResult:
    parts = text.strip().split(None, 1)
    mnem = parts[0].lower()
    ops = split_args(parts[1]) if len(parts) > 1 else []
    rc = 0
    if mnem.endswith(".") and mnem not in ("andi.", "andis.", "addic.", "stwcx."):
        rc = 1
        mnem = mnem[:-1]

    used_presets: list[str] = []
    used_imports: list[tuple[str, int]] = []

    def ev(expr: str) -> int:
        r = eval_expr(expr, labels, imports, presets, ctx)
        used_presets.extend(r.presets)
        used_imports.extend(r.imports)
        return r.value

    def ok(w: int) -> AsmInsnResult:
        return AsmInsnResult(w & 0xFFFFFFFF, used_presets, used_imports)

    # No-operand & simple aliases
    if mnem == "nop":
        return ok(0x60000000)
    if mnem == "blr":
        return ok((19 << 26) | (20 << 21) | (16 << 1))
    if mnem == "blrl":
        return ok((19 << 26) | (20 << 21) | (16 << 1) | 1)
    if mnem == "bctr":
        return ok((19 << 26) | (20 << 21) | (528 << 1))
    if mnem == "bctrl":
        return ok((19 << 26) | (20 << 21) | (528 << 1) | 1)

    if mnem in COND_BLR:
        bo, bi_off = COND_BLR[mnem]
        cr = parse_cr(ops[0], ctx) if ops else 0
        bi = cr * 4 + bi_off
        return ok((19 << 26) | (bo << 21) | (bi << 16) | (16 << 1))

    # Unconditional branch b / bl / ba / bla
    if mnem in ("b", "bl", "ba", "bla"):
        if len(ops) != 1:
            raise ValueError(f"{ctx}: {mnem} expects 1 operand")
        aa = 1 if mnem.endswith("a") else 0
        lk = 1 if "l" in mnem else 0
        target = ev(ops[0])
        disp = target if aa else (target - pc)
        if disp & 3:
            raise ValueError(f"{ctx}: unaligned branch target 0x{target:08X}")
        if not (-0x02000000 <= disp <= 0x01FFFFFC):
            raise ValueError(f"{ctx}: branch out of +/-32 MiB range: pc=0x{pc:08X} target=0x{target:08X}")
        return ok((18 << 26) | (disp & 0x03FFFFFC) | (aa << 1) | lk)

    # Conditional branches
    if mnem in ("bdnz", "bdz") or mnem in COND_BRANCHES:
        if mnem == "bdnz":
            bo, bi, target_expr = 16, 0, ops[0]
        elif mnem == "bdz":
            bo, bi, target_expr = 18, 0, ops[0]
        else:
            bo, bi_off = COND_BRANCHES[mnem]
            if len(ops) == 1:
                cr, target_expr = 0, ops[0]
            elif len(ops) == 2:
                cr, target_expr = parse_cr(ops[0], ctx), ops[1]
            else:
                raise ValueError(f"{ctx}: {mnem} expects 1 or 2 operands")
            bi = cr * 4 + bi_off
        target = ev(target_expr)
        disp = target - pc
        if disp & 3:
            raise ValueError(f"{ctx}: unaligned conditional branch target 0x{target:08X}")
        if not (-0x8000 <= disp <= 0x7FFC):
            raise ValueError(f"{ctx}: conditional branch out of +/-32 KiB range: pc=0x{pc:08X} target=0x{target:08X}")
        return ok((16 << 26) | (bo << 21) | (bi << 16) | (disp & 0xFFFC))

    # Immediate arithmetic
    if mnem == "li":
        d = parse_reg(ops[0], "r", ctx)
        imm = u16_checked(ev(ops[1]), True, ctx)
        return ok((14 << 26) | (d << 21) | imm)
    if mnem == "lis":
        d = parse_reg(ops[0], "r", ctx)
        imm = u16_checked(ev(ops[1]), True, ctx)
        return ok((15 << 26) | (d << 21) | imm)
    if mnem in ("addi", "addis", "subi", "subis", "mulli", "addic", "addic.", "subfic"):
        d = parse_reg(ops[0], "r", ctx)
        a = parse_reg(ops[1], "r", ctx)
        v = ev(ops[2])
        if mnem in ("subi", "subis"):
            v = -v
        imm = u16_checked(v, True, ctx)
        op_map = {"addi": 14, "subi": 14, "addis": 15, "subis": 15, "mulli": 7, "addic": 12, "addic.": 13, "subfic": 8}
        return ok((op_map[mnem] << 26) | (d << 21) | (a << 16) | imm)

    # Logical immediates
    if mnem in ("ori", "oris", "xori", "xoris", "andi.", "andis."):
        a = parse_reg(ops[0], "r", ctx)
        s = parse_reg(ops[1], "r", ctx)
        imm = u16_checked(ev(ops[2]), False, ctx)
        op_map = {"ori": 24, "oris": 25, "xori": 26, "xoris": 27, "andi.": 28, "andis.": 29}
        return ok((op_map[mnem] << 26) | (s << 21) | (a << 16) | imm)

    # Moves & SPR / CR
    if mnem == "mr":
        a = parse_reg(ops[0], "r", ctx)
        s = parse_reg(ops[1], "r", ctx)
        return ok((31 << 26) | (s << 21) | (a << 16) | (s << 11) | (444 << 1) | rc)
    if mnem in ("mflr", "mfctr", "mfxer"):
        d = parse_reg(ops[0], "r", ctx)
        spr = {"mflr": 8, "mfctr": 9, "mfxer": 1}[mnem]
        return ok((31 << 26) | (d << 21) | ((spr & 31) << 16) | (((spr >> 5) & 31) << 11) | (339 << 1))
    if mnem in ("mtlr", "mtctr", "mtxer"):
        s = parse_reg(ops[0], "r", ctx)
        spr = {"mtlr": 8, "mtctr": 9, "mtxer": 1}[mnem]
        return ok((31 << 26) | (s << 21) | ((spr & 31) << 16) | (((spr >> 5) & 31) << 11) | (467 << 1))
    if mnem == "mfcr":
        d = parse_reg(ops[0], "r", ctx)
        return ok((31 << 26) | (d << 21) | (19 << 1))
    if mnem == "mtcrf":
        crm = ev(ops[0]) & 0xFF
        s = parse_reg(ops[1], "r", ctx)
        return ok((31 << 26) | (s << 21) | (crm << 12) | (144 << 1))

    # Compares
    if mnem in ("cmpwi", "cmplwi"):
        if len(ops) == 2:
            cr, a_tok, imm_tok = 0, ops[0], ops[1]
        else:
            cr, a_tok, imm_tok = parse_cr(ops[0], ctx), ops[1], ops[2]
        a = parse_reg(a_tok, "r", ctx)
        imm = u16_checked(ev(imm_tok), mnem == "cmpwi", ctx)
        op = 11 if mnem == "cmpwi" else 10
        return ok((op << 26) | (cr << 23) | (a << 16) | imm)
    if mnem in ("cmpw", "cmplw"):
        if len(ops) == 2:
            cr, a_tok, b_tok = 0, ops[0], ops[1]
        else:
            cr, a_tok, b_tok = parse_cr(ops[0], ctx), ops[1], ops[2]
        a = parse_reg(a_tok, "r", ctx)
        b = parse_reg(b_tok, "r", ctx)
        xo = 0 if mnem == "cmpw" else 32
        return ok((31 << 26) | (cr << 23) | (a << 16) | (b << 11) | (xo << 1))

    # Rotate / shift immediates
    if mnem in ("rlwinm", "rlwimi"):
        a = parse_reg(ops[0], "r", ctx)
        s = parse_reg(ops[1], "r", ctx)
        sh, mb, me = ev(ops[2]) & 31, ev(ops[3]) & 31, ev(ops[4]) & 31
        op = 21 if mnem == "rlwinm" else 20
        return ok((op << 26) | (s << 21) | (a << 16) | (sh << 11) | (mb << 6) | (me << 1) | rc)
    if mnem == "slwi":
        a = parse_reg(ops[0], "r", ctx)
        s = parse_reg(ops[1], "r", ctx)
        n = ev(ops[2])
        if not (0 <= n <= 31):
            raise ValueError(f"{ctx}: slwi shift out of range: {n}")
        return ok((21 << 26) | (s << 21) | (a << 16) | (n << 11) | (0 << 6) | ((31 - n) << 1) | rc)
    if mnem == "srwi":
        a = parse_reg(ops[0], "r", ctx)
        s = parse_reg(ops[1], "r", ctx)
        n = ev(ops[2])
        if not (0 <= n <= 31):
            raise ValueError(f"{ctx}: srwi shift out of range: {n}")
        return ok((21 << 26) | (s << 21) | (a << 16) | (((32 - n) & 31) << 11) | (n << 6) | (31 << 1) | rc)
    if mnem == "clrlwi":
        a = parse_reg(ops[0], "r", ctx)
        s = parse_reg(ops[1], "r", ctx)
        n = ev(ops[2])
        return ok((21 << 26) | (s << 21) | (a << 16) | (0 << 11) | ((n & 31) << 6) | (31 << 1) | rc)
    if mnem == "srawi":
        a = parse_reg(ops[0], "r", ctx)
        s = parse_reg(ops[1], "r", ctx)
        sh = ev(ops[2]) & 31
        return ok((31 << 26) | (s << 21) | (a << 16) | (sh << 11) | (824 << 1) | rc)

    # Arithmetic / logical X-form
    if mnem == "sub":
        d = parse_reg(ops[0], "r", ctx)
        a = parse_reg(ops[1], "r", ctx)
        b = parse_reg(ops[2], "r", ctx)
        return ok((31 << 26) | (d << 21) | (b << 16) | (a << 11) | (40 << 1) | rc)
    if mnem == "neg":
        d = parse_reg(ops[0], "r", ctx)
        a = parse_reg(ops[1], "r", ctx)
        return ok((31 << 26) | (d << 21) | (a << 16) | (104 << 1) | rc)
    if mnem in ("extsb", "extsh", "cntlzw"):
        a = parse_reg(ops[0], "r", ctx)
        s = parse_reg(ops[1], "r", ctx)
        xo = {"extsb": 954, "extsh": 922, "cntlzw": 26}[mnem]
        return ok((31 << 26) | (s << 21) | (a << 16) | (xo << 1) | rc)
    if mnem in ARITH_X:
        d = parse_reg(ops[0], "r", ctx)
        a = parse_reg(ops[1], "r", ctx)
        b = parse_reg(ops[2], "r", ctx)
        return ok((31 << 26) | (d << 21) | (a << 16) | (b << 11) | (ARITH_X[mnem] << 1) | rc)
    if mnem in LOGICAL_X:
        a = parse_reg(ops[0], "r", ctx)
        s = parse_reg(ops[1], "r", ctx)
        b = parse_reg(ops[2], "r", ctx)
        return ok((31 << 26) | (s << 21) | (a << 16) | (b << 11) | (LOGICAL_X[mnem] << 1) | rc)

    # Loads & stores
    if mnem in D_LOAD_STORE:
        d = parse_reg(ops[0], "r", ctx)
        disp_expr, a = parse_disp_reg(ops[1], ctx)
        imm = u16_checked(ev(disp_expr), True, ctx)
        return ok((D_LOAD_STORE[mnem] << 26) | (d << 21) | (a << 16) | imm)
    if mnem in FP_D_LOAD_STORE:
        d = parse_reg(ops[0], "f", ctx)
        disp_expr, a = parse_disp_reg(ops[1], ctx)
        imm = u16_checked(ev(disp_expr), True, ctx)
        return ok((FP_D_LOAD_STORE[mnem] << 26) | (d << 21) | (a << 16) | imm)
    if mnem in X_LOAD_STORE:
        d = parse_reg(ops[0], "r", ctx)
        a = parse_reg(ops[1], "r", ctx)
        b = parse_reg(ops[2], "r", ctx)
        return ok((31 << 26) | (d << 21) | (a << 16) | (b << 11) | (X_LOAD_STORE[mnem] << 1))
    if mnem in FP_X_LOAD_STORE:
        d = parse_reg(ops[0], "f", ctx)
        a = parse_reg(ops[1], "r", ctx)
        b = parse_reg(ops[2], "r", ctx)
        return ok((31 << 26) | (d << 21) | (a << 16) | (b << 11) | (FP_X_LOAD_STORE[mnem] << 1))

    # Floating point math & compare
    if mnem in ("fcmpu", "fcmpo"):
        cr = parse_cr(ops[0], ctx)
        a = parse_reg(ops[1], "f", ctx)
        b = parse_reg(ops[2], "f", ctx)
        xo = 0 if mnem == "fcmpu" else 32
        return ok((63 << 26) | (cr << 23) | (a << 16) | (b << 11) | (xo << 1))
    if mnem in FP_AB:
        op, xo = FP_AB[mnem]
        d = parse_reg(ops[0], "f", ctx)
        a = parse_reg(ops[1], "f", ctx)
        b = parse_reg(ops[2], "f", ctx)
        return ok((op << 26) | (d << 21) | (a << 16) | (b << 11) | (xo << 1) | rc)
    if mnem in FP_AC:
        op, xo = FP_AC[mnem]
        d = parse_reg(ops[0], "f", ctx)
        a = parse_reg(ops[1], "f", ctx)
        c = parse_reg(ops[2], "f", ctx)
        return ok((op << 26) | (d << 21) | (a << 16) | (c << 6) | (xo << 1) | rc)
    if mnem in FP_ACB:
        op, xo = FP_ACB[mnem]
        d = parse_reg(ops[0], "f", ctx)
        a = parse_reg(ops[1], "f", ctx)
        c = parse_reg(ops[2], "f", ctx)
        b = parse_reg(ops[3], "f", ctx)
        return ok((op << 26) | (d << 21) | (a << 16) | (b << 11) | (c << 6) | (xo << 1) | rc)
    if mnem in FP_B:
        op, xo = FP_B[mnem]
        d = parse_reg(ops[0], "f", ctx)
        b = parse_reg(ops[1], "f", ctx)
        return ok((op << 26) | (d << 21) | (b << 11) | (xo << 1) | rc)

    raise ValueError(f"{ctx}: unsupported instruction {text!r}")


@dataclass
class Item:
    kind: str  # "cave_insn", "cave_dir", "cave_align", "site_insn", "site_dir"
    file: str
    line: int
    addr: int
    text: str
    size: int = 0


def directive_size(text: str, ctx: str) -> int:
    parts = text.strip().split(None, 1)
    d = parts[0].lower()
    args = split_args(parts[1]) if len(parts) > 1 else []
    if d in (".uint", ".int", ".float"):
        return 4 * len(args)
    if d in (".ushort", ".short"):
        return 2 * len(args)
    if d == ".byte":
        return len(args)
    if d == ".double":
        return 8 * len(args)
    if d == ".string":
        return sum(len(decode_c_string(a, ctx)) for a in args)
    raise ValueError(f"{ctx}: unsupported directive {text!r}")


def encode_directive(text: str, addr: int, labels: dict[str, int], imports: dict[str, int],
                     presets: dict[str, int], ctx: str) -> tuple[bytes, list[tuple[str, int]], list[tuple[str, int]]]:
    parts = text.strip().split(None, 1)
    d = parts[0].lower()
    args = split_args(parts[1]) if len(parts) > 1 else []
    out = bytearray()
    preset_cells: list[tuple[str, int]] = []
    imp_refs: list[tuple[str, int]] = []
    cur = addr
    for a in args:
        if d in (".uint", ".int"):
            r = eval_expr(a, labels, imports, presets, ctx)
            for p in r.presets:
                preset_cells.append((p, cur))
            imp_refs.extend(r.imports)
            out.extend(struct.pack(">I", r.value & 0xFFFFFFFF))
            cur += 4
        elif d in (".ushort", ".short"):
            r = eval_expr(a, labels, imports, presets, ctx)
            imp_refs.extend(r.imports)
            out.extend(struct.pack(">H", r.value & 0xFFFF))
            cur += 2
        elif d == ".byte":
            r = eval_expr(a, labels, imports, presets, ctx)
            imp_refs.extend(r.imports)
            out.append(r.value & 0xFF)
            cur += 1
        elif d == ".float":
            v = float(a)
            out.extend(struct.pack(">f", v))
            cur += 4
        elif d == ".double":
            v = float(a)
            out.extend(struct.pack(">d", v))
            cur += 8
        elif d == ".string":
            b = decode_c_string(a, ctx)
            out.extend(b)
            cur += len(b)
        else:
            raise ValueError(f"{ctx}: unsupported directive {text!r}")
    return bytes(out), preset_cells, imp_refs


@dataclass
class AssembledPack:
    name: str
    cave_base: int
    cave_bytes: bytearray
    labels: dict[str, int]
    preset_defaults: dict[str, int]
    preset_data: list[tuple[str, int]]
    preset_insns: list[tuple[str, int]]
    imports_used: dict[str, int]
    code_sites: list[tuple[int, int, str]]   # (addr, word, source_comment)
    data_writes: list[tuple[int, int, str]]  # (addr, word, source_comment)
    asm_insns: list[tuple[int, int, str, str]]  # (pc, word, src_text, loc) for Capstone verify


def assemble_pack(name: str, asm_files: list[str], rules_path: str | None,
                  group_suffix: str | None, module_match: int | None,
                  imports: dict[str, int], cave_base: int) -> AssembledPack:
    preset_defaults = load_rules_defaults(rules_path or "")
    labels: dict[str, int] = {}
    items: list[Item] = []

    cave_cur = cave_base
    origin_mode = "none"  # "codecave" or "fixed"
    fixed_cur = 0

    def align_cave(n: int) -> int:
        nonlocal cave_cur
        rem = cave_cur % n
        pad = (n - rem) if rem else 0
        cave_cur += pad
        return pad

    # Pass 1: parse matching groups and assign addresses
    for path in asm_files:
        fname = os.path.basename(path)
        with open(path, encoding="utf-8") as f:
            lines = f.read().splitlines()

        # First scan group headers and their moduleMatches lines
        groups: list[tuple[str, int, int, set[int]]] = []
        cur_name: str | None = None
        cur_start = 0
        cur_mods: set[int] = set()
        for idx, raw in enumerate(lines):
            s = strip_comment(raw)
            if s.startswith("[") and s.endswith("]"):
                if cur_name is not None:
                    groups.append((cur_name, cur_start, idx, cur_mods))
                cur_name = s[1:-1].strip()
                cur_start = idx + 1
                cur_mods = set()
            elif cur_name is not None and s.lower().startswith("modulematches"):
                _, rhs = s.split("=", 1)
                for tok in rhs.split(","):
                    tok = tok.strip()
                    if tok:
                        cur_mods.add(int(tok, 0))
        if cur_name is not None:
            groups.append((cur_name, cur_start, len(lines), cur_mods))

        for gname, gstart, gend, gmods in groups:
            if group_suffix is not None and not gname.endswith(group_suffix):
                continue
            if module_match is not None and module_match not in gmods:
                continue

            origin_mode = "none"
            for idx in range(gstart, gend):
                ln = idx + 1
                ctx = f"{fname}:{ln}"
                s = strip_comment(lines[idx])
                if not s or s.lower().startswith("modulematches"):
                    continue

                # .origin = ...
                m_orig = re.match(r"^\.origin\s*=\s*(.+)$", s, re.IGNORECASE)
                if m_orig:
                    rhs = m_orig.group(1).strip()
                    if rhs.lower() == "codecave":
                        origin_mode = "codecave"
                        pad = align_cave(4)
                        if pad:
                            items.append(Item("cave_align", fname, ln, cave_cur - pad, ".align 4", pad))
                    else:
                        origin_mode = "fixed"
                        fixed_cur = int(rhs, 0)
                    continue

                # Site patch: 0xADDR = ...
                m_site = re.match(r"^(0x[0-9A-Fa-f]+)\s*=\s*(.+)$", s)
                if m_site:
                    addr = int(m_site.group(1), 16)
                    rhs = m_site.group(2).strip()
                    if rhs.startswith("."):
                        sz = directive_size(rhs, ctx)
                        items.append(Item("site_dir", fname, ln, addr, rhs, sz))
                    else:
                        items.append(Item("site_insn", fname, ln, addr, rhs, 4))
                    continue

                # Label:
                if s.endswith(":"):
                    lbl = s[:-1].strip()
                    if not re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", lbl):
                        raise ValueError(f"{ctx}: invalid label {lbl!r}")
                    if lbl in labels:
                        raise ValueError(f"{ctx}: duplicate label {lbl!r}")
                    if origin_mode == "codecave":
                        labels[lbl] = cave_cur
                    elif origin_mode == "fixed":
                        labels[lbl] = fixed_cur
                    else:
                        raise ValueError(f"{ctx}: label {lbl!r} outside .origin")
                    continue

                # .align N
                m_al = re.match(r"^\.align\s+(.+)$", s, re.IGNORECASE)
                if m_al:
                    n = int(m_al.group(1).strip(), 0)
                    if origin_mode == "codecave":
                        pad = align_cave(n)
                        if pad:
                            items.append(Item("cave_align", fname, ln, cave_cur - pad, s, pad))
                    elif origin_mode == "fixed":
                        rem = fixed_cur % n
                        if rem:
                            fixed_cur += n - rem
                    else:
                        raise ValueError(f"{ctx}: .align outside .origin")
                    continue

                # Data directive in current origin
                if s.startswith("."):
                    sz = directive_size(s, ctx)
                    if origin_mode == "codecave":
                        items.append(Item("cave_dir", fname, ln, cave_cur, s, sz))
                        cave_cur += sz
                    elif origin_mode == "fixed":
                        items.append(Item("site_dir", fname, ln, fixed_cur, s, sz))
                        fixed_cur += sz
                    else:
                        raise ValueError(f"{ctx}: directive {s!r} outside .origin")
                    continue

                # Instruction in current origin
                if origin_mode == "codecave":
                    if cave_cur & 3:
                        pad = align_cave(4)
                        items.append(Item("cave_align", fname, ln, cave_cur - pad, ".align 4", pad))
                    items.append(Item("cave_insn", fname, ln, cave_cur, s, 4))
                    cave_cur += 4
                elif origin_mode == "fixed":
                    items.append(Item("site_insn", fname, ln, fixed_cur, s, 4))
                    fixed_cur += 4
                else:
                    raise ValueError(f"{ctx}: instruction {s!r} outside .origin")

    pad = align_cave(4)
    if pad:
        items.append(Item("cave_align", "", 0, cave_cur - pad, ".align 4", pad))

    cave_bytes = bytearray(cave_cur - cave_base)
    preset_data: list[tuple[str, int]] = []
    preset_insns: list[tuple[str, int]] = []
    imports_used: dict[str, int] = {}
    code_sites: list[tuple[int, int, str]] = []
    data_writes: list[tuple[int, int, str]] = []
    asm_insns: list[tuple[int, int, str, str]] = []

    # Pass 2: encode everything
    for it in items:
        ctx = f"{it.file}:{it.line}"
        if it.kind == "cave_align":
            continue
        elif it.kind == "cave_dir":
            raw, pcells, imps = encode_directive(it.text, it.addr, labels, imports, preset_defaults, ctx)
            assert len(raw) == it.size
            off = it.addr - cave_base
            cave_bytes[off : off + len(raw)] = raw
            preset_data.extend(pcells)
            for k, a in imps:
                imports_used[k] = a
        elif it.kind == "cave_insn":
            res = assemble_insn(it.text, it.addr, labels, imports, preset_defaults, ctx)
            off = it.addr - cave_base
            struct.pack_into(">I", cave_bytes, off, res.word)
            for p in res.presets:
                preset_insns.append((p, it.addr))
            for k, a in res.imports:
                imports_used[k] = a
            asm_insns.append((it.addr, res.word, it.text, ctx))
        elif it.kind == "site_insn":
            res = assemble_insn(it.text, it.addr, labels, imports, preset_defaults, ctx)
            for p in res.presets:
                preset_insns.append((p, it.addr))
            for k, a in res.imports:
                imports_used[k] = a
            code_sites.append((it.addr, res.word, f"{ctx} {it.text}"))
            asm_insns.append((it.addr, res.word, it.text, ctx))
        elif it.kind == "site_dir":
            raw, pcells, imps = encode_directive(it.text, it.addr, labels, imports, preset_defaults, ctx)
            for k, a in imps:
                imports_used[k] = a
            if (it.addr & 3) or (len(raw) & 3):
                raise ValueError(f"{ctx}: unaligned site directive at 0x{it.addr:08X} len={len(raw)}")
            for i in range(0, len(raw), 4):
                w = struct.unpack_from(">I", raw, i)[0]
                a = it.addr + i
                if a < 0x10000000:
                    code_sites.append((a, w, f"{ctx} {it.text}"))
                else:
                    data_writes.append((a, w, f"{ctx} {it.text}"))
            preset_data.extend(pcells)

    return AssembledPack(
        name=name,
        cave_base=cave_base,
        cave_bytes=cave_bytes,
        labels=labels,
        preset_defaults=preset_defaults,
        preset_data=preset_data,
        preset_insns=preset_insns,
        imports_used=imports_used,
        code_sites=code_sites,
        data_writes=data_writes,
        asm_insns=asm_insns,
    )


# Capstone instruction-by-instruction verification ---------------------------

def canonical_expected(src_text: str, pc: int, labels: dict[str, int],
                       imports: dict[str, int], presets: dict[str, int]) -> tuple[str, list[str]]:
    """Convert a source PPC instruction with resolved symbols into (mnemonic, [canonical_ops])
    matching Capstone's PPC32 disassembly conventions."""
    parts = src_text.strip().split(None, 1)
    mnem = parts[0].lower()
    ops = split_args(parts[1]) if len(parts) > 1 else []

    def ev(e: str) -> int:
        return eval_expr(e, labels, imports, presets, f"verify@{pc:08X}").value

    def fmt_s16(v: int) -> str:
        sv = s16(v)
        return f"-0x{-sv:x}" if sv < 0 else (f"0x{sv:x}" if sv >= 10 else str(sv))

    def fmt_u16(v: int) -> str:
        uv = v & 0xFFFF
        return f"0x{uv:x}" if uv >= 10 else str(uv)

    if mnem in ("b", "bl"):
        return mnem, [f"0x{ev(ops[0]):x}"]
    if mnem in ("bdnz", "bdz"):
        return mnem, [f"0x{ev(ops[0]):x}"]
    if mnem in COND_BRANCHES:
        if len(ops) == 1:
            return mnem, [f"0x{ev(ops[0]):x}"]
        return mnem, [ops[0].lower(), f"0x{ev(ops[1]):x}"]
    if mnem in ("blr", "bctr", "bctrl") or mnem in COND_BLR:
        return mnem, [o.lower() for o in ops]
    if mnem == "li":
        return "li", [ops[0].lower(), fmt_s16(ev(ops[1]))]
    if mnem == "lis":
        return "lis", [ops[0].lower(), fmt_s16(ev(ops[1]))]
    if mnem in ("addi", "addis", "mulli"):
        return mnem, [ops[0].lower(), ops[1].lower(), fmt_s16(ev(ops[2]))]
    if mnem in ("ori", "oris", "xori", "xoris", "andi.", "andis."):
        return mnem, [ops[0].lower(), ops[1].lower(), fmt_u16(ev(ops[2]))]
    if mnem == "cmpwi":
        if len(ops) == 2:
            return "cmpwi", [ops[0].lower(), fmt_s16(ev(ops[1]))]
        return "cmpwi", [ops[0].lower(), ops[1].lower(), fmt_s16(ev(ops[2]))]
    if mnem == "cmplwi":
        if len(ops) == 2:
            return "cmplwi", [ops[0].lower(), fmt_u16(ev(ops[1]))]
        return "cmplwi", [ops[0].lower(), ops[1].lower(), fmt_u16(ev(ops[2]))]
    if mnem in ("cmpw", "cmplw"):
        return mnem, [o.lower() for o in ops]
    if mnem in D_LOAD_STORE or mnem in FP_D_LOAD_STORE:
        disp_expr, a = parse_disp_reg(ops[1], f"verify@{pc:08X}")
        return mnem, [ops[0].lower(), f"{fmt_s16(ev(disp_expr))}(r{a})"]
    if mnem == "rlwinm":
        return "rlwinm", [ops[0].lower(), ops[1].lower(), str(ev(ops[2])), str(ev(ops[3])), str(ev(ops[4]))]
    if mnem == "slwi":
        return "slwi", [ops[0].lower(), ops[1].lower(), str(ev(ops[2]))]
    if mnem == "fcmpu" and len(ops) == 3:
        return "fcmpu", [ops[0].lower(), ops[1].lower(), ops[2].lower()]
    return mnem, [o.lower() for o in ops]


def normalize_capstone_op(op: str) -> str:
    """Normalize Capstone numeric formatting (e.g. '0x0(r7)' vs '0(r7)', '-0x10(r1)')."""
    op = op.strip().lower()
    m = re.match(r"^(-?0x[0-9a-f]+|-?\d+)\((r\d+)\)$", op)
    if m:
        sv = s16(int(m.group(1), 0))
        d = f"-0x{-sv:x}" if sv < 0 else (f"0x{sv:x}" if sv >= 10 else str(sv))
        return f"{d}({m.group(2)})"
    if re.match(r"^-?0x[0-9a-f]+$", op) or re.match(r"^-?\d+$", op):
        v = int(op, 0)
        return f"-0x{-v:x}" if v < 0 else (f"0x{v:x}" if v >= 10 else str(v))
    return op


def verify_with_capstone(pack: AssembledPack, imports: dict[str, int]) -> None:
    from capstone import Cs, CS_ARCH_PPC, CS_MODE_32, CS_MODE_BIG_ENDIAN

    cs = Cs(CS_ARCH_PPC, CS_MODE_32 | CS_MODE_BIG_ENDIAN)
    mismatches = 0
    for pc, word, src_text, loc in pack.asm_insns:
        raw = struct.pack(">I", word)
        dis = list(cs.disasm(raw, pc))
        if len(dis) != 1:
            print(f"VERIFY FAIL {loc} @ 0x{pc:08X}: word 0x{word:08X} failed to disassemble (src: {src_text})")
            mismatches += 1
            continue
        ins = dis[0]
        got_m = ins.mnemonic.lower()
        got_ops = [normalize_capstone_op(x) for x in ins.op_str.split(",") if x.strip()]
        exp_m, exp_ops = canonical_expected(src_text, pc, pack.labels, imports, pack.preset_defaults)
        exp_ops = [normalize_capstone_op(x) for x in exp_ops]

        # Capstone renders 'addi rD, rA, -imm' as 'subi rD, rA, imm' in some versions,
        # and 'rlwinm rA, rS, n, 0, 31-n' as 'slwi rA, rS, n', etc.
        ok = (got_m == exp_m and got_ops == exp_ops)
        if not ok and exp_m == "addi" and got_m == "subi" and len(exp_ops) == 3 and len(got_ops) == 3:
            if exp_ops[0] == got_ops[0] and exp_ops[1] == got_ops[1] and int(exp_ops[2], 0) == -int(got_ops[2], 0):
                ok = True
        if not ok and exp_m == "cmpwi" and got_m == "cmpwi" and len(exp_ops) == 2 and len(got_ops) == 3 and got_ops[0] == "cr0":
            ok = (exp_ops == got_ops[1:])
        if not ok and exp_m == "cmplwi" and got_m == "cmplwi" and len(exp_ops) == 2 and len(got_ops) == 3 and got_ops[0] == "cr0":
            ok = (exp_ops == got_ops[1:])
        if not ok and exp_m == "fcmpu" and got_m == "fcmpu" and len(exp_ops) == 3 and exp_ops[0] == "cr0" and len(got_ops) == 2:
            ok = (exp_ops[1:] == got_ops)
        if not ok and exp_m == "bdnz" and got_m == "bdnz" and got_ops == exp_ops:
            ok = True
        if not ok and exp_m in ("rlwinm", "slwi") and got_m == "rlwinm":
            # Compare against canonical rlwinm fields
            if exp_m == "slwi":
                n = int(exp_ops[2], 0)
                ok = got_ops == [exp_ops[0], exp_ops[1], normalize_capstone_op(str(n)), "0", normalize_capstone_op(str(31 - n))]

        if not ok:
            print(f"VERIFY MISMATCH {loc} @ 0x{pc:08X}: word=0x{word:08X}")
            print(f"  source:   {src_text}")
            print(f"  expected: {exp_m} {', '.join(exp_ops)}")
            print(f"  capstone: {got_m} {', '.join(got_ops)}")
            mismatches += 1

    if mismatches:
        raise SystemExit(f"Capstone verification FAILED with {mismatches} mismatch(es) out of {len(pack.asm_insns)} instructions.")
    print(f"Capstone verification PASSED: {len(pack.asm_insns)}/{len(pack.asm_insns)} instructions matched exactly.")


def write_patchset(pack: AssembledPack, out_path: str) -> None:
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "w", encoding="utf-8", newline="\n") as f:
        f.write("# Generated by scripts/cemu_patch_asm.py - do not edit.\n")
        f.write(f"name {pack.name}\n")
        f.write(f"cave_base 0x{pack.cave_base:08X}\n")
        f.write(f"cave_size 0x{len(pack.cave_bytes):08X}\n\n")

        f.write("# Preset defaults\n")
        for k, v in sorted(pack.preset_defaults.items()):
            f.write(f"preset_default {k} {v}\n")
        f.write("\n# Preset data cells (guest addresses)\n")
        for p, a in pack.preset_data:
            f.write(f"preset_data {p} 0x{a:08X}\n")
        f.write("\n# Preset instruction immediates (guest PCs)\n")
        for p, a in pack.preset_insns:
            f.write(f"preset_insn {p} 0x{a:08X}\n")

        f.write("\n# Resolved imports\n")
        for k, a in sorted(pack.imports_used.items()):
            f.write(f"import {k} 0x{a:08X}\n")

        f.write("\n# Labels\n")
        for lbl, a in pack.labels.items():
            f.write(f"label {lbl} 0x{a:08X}\n")

        f.write("\n# Cave bytes (32 bytes per line, big-endian guest memory image)\n")
        for off in range(0, len(pack.cave_bytes), 32):
            chunk = pack.cave_bytes[off : off + 32]
            f.write(f"cave_bytes 0x{pack.cave_base + off:08X} {chunk.hex().upper()}\n")

        f.write(f"\n# Patched code sites ({len(pack.code_sites)})\n")
        for a, w, comment in pack.code_sites:
            f.write(f"code 0x{a:08X} 0x{w:08X}  # {comment}\n")

        f.write(f"\n# Patched data writes ({len(pack.data_writes)})\n")
        for a, w, comment in pack.data_writes:
            f.write(f"data 0x{a:08X} 0x{w:08X}  # {comment}\n")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--name", required=True, help="Patch set identifier (e.g. loclac)")
    ap.add_argument("--pack-dir", help="Cemu graphic pack directory containing rules.txt and patch_*.asm")
    ap.add_argument("--files", nargs="*", help="Explicit list of .asm files (overrides --pack-dir glob)")
    ap.add_argument("--rules", help="Path to rules.txt (defaults to <pack-dir>/rules.txt)")
    ap.add_argument("--group-suffix", help="Only assemble groups whose name ends with this suffix (e.g. _US_v13)")
    ap.add_argument("--module-match", help="Only assemble groups whose moduleMatches includes this hex CRC")
    ap.add_argument("--imports", help="Path to config/imports.csv")
    ap.add_argument("--rpx", help="Path to ELF/RPX to read import stub addresses directly (alternative to --imports)")
    ap.add_argument("--cave-base", default="0x03200000", help="Fixed guest base address for codecave (hex)")
    ap.add_argument("--out", required=True, help="Output patch-set text file")
    ap.add_argument("--verify", action="store_true", help="Disassemble every output instruction with Capstone and compare")
    args = ap.parse_args()

    if not args.imports and not args.rpx:
        ap.error("Provide either --imports or --rpx")
    asm_files = list(args.files) if args.files else sorted(glob.glob(os.path.join(args.pack_dir, "patch_*.asm")))
    if not asm_files:
        ap.error("No .asm files found")
    rules_path = args.rules or (os.path.join(args.pack_dir, "rules.txt") if args.pack_dir else None)
    cave_base = int(args.cave_base, 0)
    mod_match = int(args.module_match, 0) if args.module_match else None
    imports = load_imports_from_rpx(args.rpx) if args.rpx else load_imports(args.imports)

    pack = assemble_pack(args.name, asm_files, rules_path, args.group_suffix, mod_match, imports, cave_base)
    print(
        f"Assembled patch set '{pack.name}': cave 0x{pack.cave_base:08X}-0x{pack.cave_base + len(pack.cave_bytes):08X} "
        f"({len(pack.cave_bytes)} bytes), {len(pack.labels)} labels, {len(pack.code_sites)} code sites, "
        f"{len(pack.data_writes)} data writes, {len(pack.preset_data)} preset data cells, "
        f"{len(pack.preset_insns)} preset insn sites, {len(pack.imports_used)} imports"
    )
    if args.verify:
        verify_with_capstone(pack, imports)
    write_patchset(pack, args.out)
    print(f"Wrote {args.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
