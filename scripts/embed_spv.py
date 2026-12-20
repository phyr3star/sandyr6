#!/usr/bin/env python3
"""Convert a compiled SPIR-V binary (.spv) into a C++ uint32_t array header."""
import struct
import sys

def main() -> int:
    if len(sys.argv) != 4:
        sys.stderr.write("Usage: embed_spv.py <input.spv> <output.hpp> <symbol>\n")
        return 2
    in_path, out_path, sym = sys.argv[1], sys.argv[2], sys.argv[3]
    data = open(in_path, "rb").read()
    if len(data) == 0 or (len(data) % 4) != 0:
        sys.stderr.write(f"Invalid SPIR-V size: {len(data)}\n")
        return 1
    words = struct.unpack(f"<{len(data) // 4}I", data)
    lines = [
        "#pragma once",
        "#include <cstddef>",
        "#include <cstdint>",
        "namespace sandyr6::gpu_spv {",
        f"inline constexpr uint32_t {sym}[] = {{",
    ]
    for i in range(0, len(words), 8):
        chunk = ", ".join(f"0x{w:08x}u" for w in words[i:i + 8])
        lines.append(f"    {chunk},")
    lines.append("};")
    lines.append(f"inline constexpr std::size_t {sym}_size = sizeof({sym});")
    lines.append("} // namespace sandyr6::gpu_spv\n")
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
    return 0

if __name__ == "__main__":
    sys.exit(main())
