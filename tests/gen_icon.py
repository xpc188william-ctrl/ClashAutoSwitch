#!/usr/bin/env python3
"""Generate a clean speedometer app icon (ICO with PNG-compressed images)."""
import math
import struct
import zlib
import os


def write_png(path, width, height, rgba):
    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    raw = bytearray()
    stride = width * 4
    for y in range(height):
        raw.append(0)
        raw.extend(rgba[y * stride:(y + 1) * stride])
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    return png


def lerp(a, b, t):
    return a + (b - a) * t


def render(size):
    ss = 4 if size <= 64 else 2
    W = size * ss
    buf = bytearray(W * W * 4)
    # gradient endpoints (top-left -> bottom-right)
    c1 = (59, 130, 246)   # #3B82F6
    c2 = (29, 78, 216)    # #1D48D8
    # geometry in normalized coords
    cx, cy = 0.5, 0.57
    arc_r = 0.265
    arc_w = 0.040
    hub_r = 0.070
    needle_w = 0.036
    nx, ny = 0.70, 0.34  # needle tip
    # needle direction and perpendicular
    dx, dy = nx - cx, ny - cy
    dl = math.hypot(dx, dy)
    ux, uy = dx / dl, dy / dl
    px, py = -uy, ux
    # rounded rect radius
    rad = 0.225

    def in_round_rect(x, y):
        if x < 0 or x > 1 or y < 0 or y > 1:
            return False
        if rad <= x <= 1 - rad or rad <= y <= 1 - rad:
            return True
        qx = min(max(x, rad), 1 - rad)
        qy = min(max(y, rad), 1 - rad)
        return (x - qx) ** 2 + (y - qy) ** 2 <= rad * rad

    for pyi in range(W):
        y = (pyi + 0.5) / W
        for pxi in range(W):
            x = (pxi + 0.5) / W
            if not in_round_rect(x, y):
                continue
            t = (x + y) * 0.5
            r = int(round(lerp(c1[0], c2[0], t)))
            g = int(round(lerp(c1[1], c2[1], t)))
            b = int(round(lerp(c1[2], c2[2], t)))
            a = 255
            # subtle top highlight
            if y < 0.5:
                hl = (0.5 - y) * 0.12
                r = int(min(255, r + 255 * hl))
                g = int(min(255, g + 255 * hl))
                b = int(min(255, b + 255 * hl))

            # gauge arc: angles measured from positive x axis, screen y down
            vx, vy = x - cx, y - cy
            dist = math.hypot(vx, vy)
            ang = math.degrees(math.atan2(vy, vx))  # -180..180
            # sweep from 140 deg (lower-left) clockwise through bottom/top? We want gauge open at bottom.
            # Arc spanning 220 degrees: from 160 deg to 380 deg (i.e., 20 deg) going through 180, 270, 360.
            a2 = ang if ang >= 0 else ang + 360
            if a2 < 160:
                a2 += 360
            on_arc = (160 <= a2 <= 380) and (abs(dist - arc_r) <= arc_w)
            if on_arc:
                r, g, b = 255, 255, 255

            # needle as capsule from center to tip
            tx = x - cx
            ty = y - cy
            proj = tx * ux + ty * uy
            perp = abs(tx * px + ty * py)
            seg_len = dl
            if -needle_w <= proj <= seg_len + needle_w:
                clamped = min(max(proj, 0.0), seg_len)
                ex = tx - ux * clamped
                ey = ty - uy * clamped
                if math.hypot(ex, ey) <= needle_w:
                    r, g, b = 255, 255, 255

            # hub
            if dist <= hub_r:
                r, g, b = 255, 255, 255
            if dist <= hub_r * 0.44:
                r, g, b = 37, 99, 235

            idx = (pyi * W + pxi) * 4
            buf[idx:idx + 4] = bytes((r, g, b, a))

    # downsample
    out = bytearray(size * size * 4)
    for oy in range(size):
        for ox in range(size):
            rs = gs = bs = as_ = 0
            for j in range(ss):
                row = (oy * ss + j) * W
                for i in range(ss):
                    idx = (row + ox * ss + i) * 4
                    rs += buf[idx]
                    gs += buf[idx + 1]
                    bs += buf[idx + 2]
                    as_ += buf[idx + 3]
            n = ss * ss
            idx = (oy * size + ox) * 4
            out[idx:idx + 4] = bytes((rs // n, gs // n, bs // n, as_ // n))
    return bytes(out)


def main():
    sizes = [16, 24, 32, 48, 64, 128, 256]
    images = []
    for s in sizes:
        rgba = render(s)
        png = write_png(None, s, s, rgba)
        images.append((s, png))
    header = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    entries = b""
    data = b""
    for s, png in images:
        w = 0 if s == 256 else s
        h = 0 if s == 256 else s
        entries += struct.pack("<BBBBHHII", w, h, 0, 0, 1, 32, len(png), offset)
        offset += len(png)
        data += png
    out_path = os.path.join(os.path.dirname(__file__), "..", "src", "app.ico")
    with open(out_path, "wb") as f:
        f.write(header + entries + data)
    print("wrote", os.path.abspath(out_path), len(header + entries + data), "bytes")


if __name__ == "__main__":
    main()
