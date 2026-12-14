#!/usr/bin/env python3
"""Generate icon.ico for LiteWall using only the Python standard library."""
import struct, zlib, sys

def render(size):
    ss = 4 if size <= 64 else 2
    W = size * ss
    m, rad = 0.04 * W, 0.205 * W            # margin, corner radius
    tri = [(0.371 * W, 0.283 * W), (0.371 * W, 0.717 * W), (0.752 * W, 0.5 * W)]
    def in_rr(x, y):
        x0, y0, x1, y1 = m, m, W - m, W - m
        if x < x0 or x > x1 or y < y0 or y > y1: return False
        cx = min(max(x, x0 + rad), x1 - rad); cy = min(max(y, y0 + rad), y1 - rad)
        return (x - cx) ** 2 + (y - cy) ** 2 <= rad * rad
    def in_tri(x, y):
        (ax, ay), (bx, by), (cx, cy) = tri
        d1 = (x - bx) * (ay - by) - (ax - bx) * (y - by)
        d2 = (x - cx) * (by - cy) - (bx - cx) * (y - cy)
        d3 = (x - ax) * (cy - ay) - (cx - ax) * (y - ay)
        return not ((d1 < 0 or d2 < 0 or d3 < 0) and (d1 > 0 or d2 > 0 or d3 > 0))
    rows = []
    for py in range(size):
        row = bytearray([0])
        for px in range(size):
            r = g = b = a = 0
            for sy in range(ss):
                for sx in range(ss):
                    x = px * ss + sx + 0.5; y = py * ss + sy + 0.5
                    if not in_rr(x, y): continue
                    if in_tri(x, y): cr, cg, cb = 255, 255, 255
                    else:
                        t = y / W
                        cr, cg, cb = int(34 + (18 - 34) * t), int(140 + (88 - 140) * t), int(235 + (190 - 235) * t)
                    r += cr; g += cg; b += cb; a += 1
            n = ss * ss
            if a: row += bytes((r // a, g // a, b // a, a * 255 // n))
            else: row += bytes((0, 0, 0, 0))
        rows.append(bytes(row))
    return b"".join(rows)

def png(size):
    raw = render(size)
    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))

def build(path="icon.ico", sizes=(16, 32, 48, 256)):
    blobs = [png(s) for s in sizes]
    out = struct.pack("<HHH", 0, 1, len(sizes)); off = 6 + 16 * len(sizes)
    for s, b in zip(sizes, blobs):
        out += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(b), off); off += len(b)
    open(path, "wb").write(out + b"".join(blobs))
    return len(out) + sum(len(b) for b in blobs)

if __name__ == "__main__":
    print(build(sys.argv[1] if len(sys.argv) > 1 else "icon.ico"))
