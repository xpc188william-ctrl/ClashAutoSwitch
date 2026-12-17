#!/usr/bin/env python3
"""Capture a screenshot of the ClashAutoSwitch window using Win32 GDI (no external packages)."""
import ctypes
import ctypes.wintypes as wt
import struct
import sys
import time
import zlib

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [
        ("biSize", wt.DWORD), ("biWidth", wt.LONG), ("biHeight", wt.LONG),
        ("biPlanes", wt.WORD), ("biBitCount", wt.WORD), ("biCompression", wt.DWORD),
        ("biSizeImage", wt.DWORD), ("biXPelsPerMeter", wt.LONG), ("biYPelsPerMeter", wt.LONG),
        ("biClrUsed", wt.DWORD), ("biClrImportant", wt.DWORD),
    ]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER), ("bmiColors", wt.DWORD * 3)]


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "shot.bmp"
    title = sys.argv[2] if len(sys.argv) > 2 else None
    user32.SetProcessDPIAware()
    user32.FindWindowW.restype = wt.HWND
    user32.FindWindowW.argtypes = [wt.LPCWSTR, wt.LPCWSTR]
    hwnd = user32.FindWindowW("ClashAutoSwitchMainWnd", None)
    if not hwnd:
        print("window not found")
        return 1
    user32.ShowWindow(hwnd, 5)
    user32.SetForegroundWindow(hwnd)
    time.sleep(0.5)
    r = wt.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    w, h = r.right - r.left, r.bottom - r.top
    sdc = user32.GetDC(0)
    mdc = gdi32.CreateCompatibleDC(sdc)
    bmp = gdi32.CreateCompatibleBitmap(sdc, w, h)
    gdi32.SelectObject(mdc, bmp)
    gdi32.BitBlt(mdc, 0, 0, w, h, sdc, r.left, r.top, 0x00CC0020 | 0x40000000)

    bi = BITMAPINFO()
    bi.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bi.bmiHeader.biWidth = w
    bi.bmiHeader.biHeight = -h
    bi.bmiHeader.biPlanes = 1
    bi.bmiHeader.biBitCount = 32
    bi.bmiHeader.biCompression = 0
    buf = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(mdc, bmp, 0, h, buf, ctypes.byref(bi), 0)

    row = w * 4
    if out.lower().endswith(".png"):
        def chunk(tag, data):
            c = struct.pack(">I", len(data)) + tag + data
            return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
        raw = bytearray()
        for y in range(h):
            raw.append(0)
            src = buf.raw[y * row:(y + 1) * row]
            for x in range(w):
                b, g, r_, a = src[x * 4:x * 4 + 4]
                raw.extend((r_, g, b))
        png = b"\x89PNG\r\n\x1a\n"
        png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
        png += chunk(b"IDAT", zlib.compress(bytes(raw), 6))
        png += chunk(b"IEND", b"")
        with open(out, "wb") as f:
            f.write(png)
    else:
        with open(out, "wb") as f:
            f.write(b"BM")
            f.write(struct.pack("<IHHI", 14 + 40 + row * h, 0, 0, 14 + 40))
            f.write(struct.pack("<IiiHHIIiiII", 40, w, h, 1, 32, 0, row * h, 0, 0, 0, 0))
            for y in range(h - 1, -1, -1):
                f.write(buf.raw[y * row:(y + 1) * row])
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mdc)
    user32.ReleaseDC(0, sdc)
    print("saved", out, w, h)
    return 0


if __name__ == "__main__":
    sys.exit(main())
