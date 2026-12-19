#!/usr/bin/env python3
"""Verify every source file and AI map stays within the dual 2B-8k / 3B-16k token budgets.

Conservative code tokenizer estimate (~3.3 bytes/token):
- Source files (.cpp/.hpp/.kt/.c/.h/.inc): <= 2,500 est. tokens (~8,250 B)
  -> Fits single-file + Tier-1 map + prompt + full-file rewrite inside 8,192 tokens (2B 8k)
  -> Fits 3-4 files + Tier-1/Tier-2 maps + multi-file edits inside 16,384 tokens (3B 16k)
- Tier-1 Master Map (docs/AI_MAP.md):      <= 900 est. tokens (~2,970 B)
- Tier-2 Subsystem Maps (docs/maps/*.md):  <= 1,400 est. tokens (~4,620 B)
"""
import os
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
EXTS = (".cpp", ".hpp", ".kt", ".c", ".h", ".inc")
SKIP_DIRS = {"build", "build-host", ".git", ".gradle", ".cxx", ".kotlin"}
MAX_SRC_TOKENS = int(sys.argv[1]) if len(sys.argv) > 1 else 2500
MAX_MAP_T1_TOKENS = 900
MAX_MAP_T2_TOKENS = 1400
BYTES_PER_TOKEN = 3.3

def est_tokens(path: str) -> tuple[int, int, int]:
    data = open(path, "rb").read()
    lines = data.count(b"\n") + 1
    return int(len(data) / BYTES_PER_TOKEN), lines, len(data)

def main() -> int:
    rows = []
    for dp, dn, fns in os.walk(ROOT):
        dn[:] = [d for d in dn if d not in SKIP_DIRS]
        for fn in fns:
            if fn.endswith(EXTS):
                p = os.path.join(dp, fn)
                tok, ln, b = est_tokens(p)
                rows.append((tok, ln, b, os.path.relpath(p, ROOT)))
    rows.sort(reverse=True)
    over = [r for r in rows if r[0] > MAX_SRC_TOKENS]
    print(f"Scanned {len(rows)} source files | Max budget: {MAX_SRC_TOKENS} est tokens (~{int(MAX_SRC_TOKENS*BYTES_PER_TOKEN)} B)")
    if rows:
        print(f"Largest source file: {rows[0][0]} tok ({rows[0][1]} ln, {rows[0][2]} B) -> {rows[0][3]}")

    map_failures = []
    t1 = os.path.join(ROOT, "docs/AI_MAP.md")
    if os.path.exists(t1):
        tok, ln, b = est_tokens(t1)
        print(f"Tier-1 Map (docs/AI_MAP.md): {tok} / {MAX_MAP_T1_TOKENS} est tokens ({ln} ln, {b} B)")
        if tok > MAX_MAP_T1_TOKENS:
            map_failures.append((tok, MAX_MAP_T1_TOKENS, "docs/AI_MAP.md"))

    maps_dir = os.path.join(ROOT, "docs/maps")
    if os.path.isdir(maps_dir):
        for fn in sorted(os.listdir(maps_dir)):
            if fn.endswith(".md"):
                p = os.path.join(maps_dir, fn)
                tok, ln, b = est_tokens(p)
                rel = os.path.relpath(p, ROOT)
                print(f"Tier-2 Map ({rel}): {tok} / {MAX_MAP_T2_TOKENS} est tokens ({ln} ln, {b} B)")
                if tok > MAX_MAP_T2_TOKENS:
                    map_failures.append((tok, MAX_MAP_T2_TOKENS, rel))

    if over:
        print(f"OVER SOURCE BUDGET ({len(over)} files):")
        for tok, ln, b, rel in over[:40]:
            print(f"  {tok:5d} tok | {ln:4d} ln | {b:6d} B | {rel}")
        if len(over) > 40:
            print(f"  ... and {len(over) - 40} more")
    if map_failures:
        print("OVER MAP BUDGET:")
        for tok, lim, rel in map_failures:
            print(f"  {tok:5d} / {lim} tok | {rel}")

    if over or map_failures:
        return 1
    print("PASS: All source files and AI maps are within the dual 2B-8k / 3B-16k budgets!")
    return 0

if __name__ == "__main__":
    sys.exit(main())
