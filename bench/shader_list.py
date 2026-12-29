r"""Makes src/shader_list.bin, the shaders and pipelines the port builds while the game starts.

Usage: python bench/shader_list.py <image.bin> <cache folder> [<cache folder>...]
  image.bin: the game's executable as loaded at 0x82000000 (a dump of the running game's memory).
  cache folder: user\cache\shaders\shareable of a copy that was played; several are merged.

The list holds none of the game's shaders: only where each one is in the executable, and the few numbers the
game changes in it to match the layout of its models.
  u32 shaders, u32 pipelines
  per shader: u32 offset in the image, u32 dwords | pixel << 31, u64 hash, u32 changes, then u32 dword, u32 value each
  the header and entries of ReXGlue's 445007EA.rtv.d3d12.xpso
"""
import struct
import sys
from collections import Counter

ENTRY = 72  # sizeof(PipelineStoredDescription)


def shaders(path):
    data, at, found = open(path, "rb").read(), 8, {}
    while at + 12 <= len(data):
        key, n = struct.unpack_from("<QI", data, at)
        size = (n & 0x7FFFFFFF) * 4
        if at + 12 + size > len(data):
            break
        found[key] = (n, data[at + 12:at + 12 + size])
        at += 12 + size
    return found


def locate(image, where, code):
    """The place in the image that differs least from code, and the dwords that differ."""
    if (at := image.find(code)) >= 0 and at % 4 == 0:
        return at, []
    words = struct.unpack(f"<{len(code) // 4}I", code)
    votes = Counter(p - i for i, w in enumerate(words) if len(where.get(w, ())) < 400 for p in where.get(w, ()))
    best = None
    for start, _ in votes.most_common(30):
        if start < 0 or start * 4 + len(code) > len(image):
            continue
        there = struct.unpack_from(f"<{len(words)}I", image, start * 4)
        changes = [(i, w) for i, (w, t) in enumerate(zip(words, there)) if w != t]
        if best is None or len(changes) < len(best[1]):
            best = start * 4, changes
    return best


def main(image_path, folders):
    code, entries, header = {}, {}, None
    for folder in folders:
        code |= shaders(f"{folder}/445007EA.xsh")
        data = open(f"{folder}/445007EA.rtv.d3d12.xpso", "rb").read()
        assert header in (None, data[:12]), f"{folder}: another version of ReXGlue"
        header = data[:12]
        for at in range(12, len(data) - ENTRY + 1, ENTRY):
            entries.setdefault(data[at:at + 8], data[at:at + ENTRY])
    image, where, wanted = open(image_path, "rb").read(), {}, {w for _, c in code.values()
                                                              for w in struct.unpack(f"<{len(c) // 4}I", c)}
    for i, (w,) in enumerate(struct.iter_unpack("<I", image[:len(image) // 4 * 4])):
        if w in wanted:
            where.setdefault(w, []).append(i)
    out, left_out = {}, []
    for key, (n, c) in code.items():
        place = locate(image, where, c)
        # Too different: not made from a shader of the executable. Listing it would be copying it.
        if place is None or len(place[1]) * 4 > len(c) * 0.45:
            left_out.append(f"{key:016X}")
            continue
        out[key] = struct.pack("<IIQI", place[0], n, key, len(place[1])) + b"".join(
            struct.pack("<II", *change) for change in place[1])
    kept = [e for e in entries.values()
            if all(k == 0 or k in out for k in (struct.unpack_from("<Q", e, 8)[0], struct.unpack_from("<Q", e, 24)[0]))]
    with open("src/shader_list.bin", "wb") as f:
        f.write(struct.pack("<II", len(out), len(kept)) + b"".join(out.values()) + header + b"".join(kept))
    print(f"{len(out)} of {len(code)} shaders, {len(kept)} of {len(entries)} pipelines; left out: {left_out}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2:])
