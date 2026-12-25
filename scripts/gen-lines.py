#!/usr/bin/env python3
# ============================================================================
# AEOS - Abdalla's Educational Operating System
# File: scripts/gen-lines.py
# Description: Write the address to file:line table of include/aeos/lines.h as C,
#              from the debug info of a linked kernel
#
# Usage: python3 scripts/gen-lines.py <input.elf> <output.c>
#
# `qemu -kernel` doesn't load the debug info, so the kernel can't look there
# itself when it crashes.
# ============================================================================

import subprocess
import sys
import os

# Where linker.ld puts the kernel. An entry holds the distance from here.
TEXT_BASE = 0x40000000

# The largest line number and file name offset that fit in an entry
U16_MAX = 0xFFFF


def die(msg):
    sys.stderr.write("gen-lines.py: " + msg + "\n")
    sys.exit(1)


def main():
    if len(sys.argv) != 3:
        sys.stderr.write("usage: %s <input.elf> <output.c>\n" % sys.argv[0])
        sys.exit(1)

    input_elf = sys.argv[1]
    output_c = sys.argv[2]
    readelf = os.environ.get("READELF", "aarch64-linux-gnu-readelf")

    if not os.path.isfile(input_elf):
        die("input ELF '%s' not found" % input_elf)

    try:
        proc = subprocess.run(
            [readelf, "--debug-dump=decodedline", input_elf],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            check=True,
        )
    except FileNotFoundError:
        die("'%s' not on PATH (set READELF= to override)" % readelf)
    except subprocess.CalledProcessError as exc:
        sys.stderr.write(exc.stderr.decode("utf-8", "replace"))
        die("'%s --debug-dump=decodedline' failed" % readelf)

    text = proc.stdout.decode("utf-8", "replace")

    # A row is "file line address ...". The headers have no address, and the row
    # that ends a sequence has "-" for its line.
    rows = []  # (address, file, line)
    for raw in text.splitlines():
        tokens = raw.split()
        if len(tokens) < 3:
            continue
        addr_idx = -1
        for i, tok in enumerate(tokens):
            if tok.startswith("0x") and is_hex(tok[2:]):
                addr_idx = i
                break
        if addr_idx < 2:
            continue
        line_tok = tokens[addr_idx - 1]
        file_tok = tokens[addr_idx - 2]
        if not line_tok.isdigit():
            continue
        address = int(tokens[addr_idx], 16)
        line = int(line_tok)
        rows.append((address, file_tok, line))

    if not rows:
        die("no decoded line rows parsed from '%s' (no DWARF line info?)" % input_elf)

    rows.sort(key=lambda r: r[0])

    # The kernel looks for the last entry at or before an address, so only the
    # addresses where the file or the line changes are needed.
    collapsed = []
    prev = None  # (file, line)
    for address, fname, line in rows:
        cur = (fname, line)
        if cur != prev:
            collapsed.append((address, fname, line))
            prev = cur

    # The file names one after another, each ending in a zero byte. An entry holds
    # where its name starts.
    pool = bytearray()
    file_off = {}
    for _, fname, _ in collapsed:
        if fname not in file_off:
            file_off[fname] = len(pool)
            pool.extend(fname.encode("utf-8"))
            pool.append(0)

    max_line = max(line for _, _, line in collapsed)
    if max_line > U16_MAX:
        die("max source line %d exceeds u16 (%d); widen aeos_line_entry_t.line"
            % (max_line, U16_MAX))
    if len(pool) > U16_MAX:
        die("file-name pool is %d bytes, exceeds u16 file_off range (%d); "
            "widen aeos_line_entry_t.file_off" % (len(pool), U16_MAX))
    for address, fname, line in collapsed:
        if address < TEXT_BASE:
            die("address 0x%x is below TEXT_BASE 0x%x (%s:%d); cannot offset"
                % (address, TEXT_BASE, fname, line))
        if address - TEXT_BASE > 0xFFFFFFFF:
            die("addr_off for 0x%x exceeds u32" % address)

    write_output(output_c, input_elf, collapsed, file_off, pool)


def is_hex(s):
    if not s:
        return False
    for ch in s:
        if ch not in "0123456789abcdefABCDEF":
            return False
    return True


def write_output(output_c, input_elf, entries, file_off, pool):
    out_dir = os.path.dirname(output_c)
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)

    lines = []
    lines.append("/* ============================================================================")
    lines.append(" * AEOS - Abdalla's Educational Operating System")
    lines.append(" * File: %s" % output_c)
    lines.append(" * Description: Auto-generated addr->file:line table for in-kernel backtrace.")
    lines.append(" *              Generated from %s by scripts/gen-lines.py." % input_elf)
    lines.append(" *              DO NOT EDIT BY HAND - this file is regenerated on every build.")
    lines.append(" * ============================================================================ */")
    lines.append("")
    lines.append("#include <aeos/lines.h>")
    lines.append("")
    lines.append("const aeos_line_entry_t aeos_lines[] = {")
    for address, fname, line in entries:
        addr_off = address - TEXT_BASE
        lines.append("    { 0x%xu, %uu, %uu }," % (addr_off, file_off[fname], line))
    lines.append("};")
    lines.append("")
    lines.append("const uint32_t aeos_lines_count = %uu;" % len(entries))
    lines.append("")
    lines.append("const char aeos_line_files[] = {")
    row = "   "
    for i, b in enumerate(pool):
        row += " %d," % b
        if (i + 1) % 16 == 0:
            lines.append(row)
            row = "   "
    if row.strip():
        lines.append(row)
    lines.append("};")
    lines.append("")

    with open(output_c, "w", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


if __name__ == "__main__":
    main()
