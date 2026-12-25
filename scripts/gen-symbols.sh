#!/usr/bin/env bash
# ============================================================================
# AEOS - Abdalla's Educational Operating System
# File: scripts/gen-symbols.sh
# Description: Write the table of function names of include/aeos/symbols.h as C,
#              sorted by address, from a linked kernel
#
# Usage: scripts/gen-symbols.sh <input.elf> <output.c>
# ============================================================================

set -euo pipefail

if [[ $# -ne 2 ]]; then
    echo "usage: $0 <input.elf> <output.c>" >&2
    exit 1
fi

INPUT=$1
OUTPUT=$2
NM=${NM:-aarch64-linux-gnu-nm}

if [[ ! -f $INPUT ]]; then
    echo "$0: input ELF '$INPUT' not found" >&2
    exit 1
fi

if ! command -v "$NM" >/dev/null 2>&1; then
    echo "$0: '$NM' not on PATH (set NM= to override)" >&2
    exit 1
fi

mkdir -p "$(dirname "$OUTPUT")"

# T, t and W are functions. $x and $d are marks the assembler leaves between code
# and data.
TMP=$(mktemp)
trap 'rm -f "$TMP"' EXIT

"$NM" -n "$INPUT" \
    | awk '($2 == "T" || $2 == "t" || $2 == "W") && substr($3, 1, 1) != "$" {
        print $1, $3
    }' > "$TMP"

COUNT=$(wc -l < "$TMP" | tr -d ' ')

{
    echo '/* ============================================================================'
    echo ' * AEOS - Abdalla'\''s Educational Operating System'
    echo " * File: $OUTPUT"
    echo " * Description: Auto-generated symbol table for in-kernel backtrace."
    echo " *              Generated from $INPUT by scripts/gen-symbols.sh."
    echo ' *              DO NOT EDIT BY HAND - this file is regenerated on every build.'
    echo ' * ============================================================================ */'
    echo
    echo '#include <aeos/symbols.h>'
    echo
    echo 'const symbol_entry_t aeos_symbols[] = {'
    while read -r addr name; do
        printf '    { 0x%sULL, "%s" },\n' "$addr" "$name"
    done < "$TMP"
    echo '};'
    echo
    echo "const uint32_t aeos_symbols_count = ${COUNT}u;"
} > "$OUTPUT"
