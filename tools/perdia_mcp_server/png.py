"""perdia_mcp_server/png.py: a picture made small enough to send: read a PNG, shrink it, write it compressed.

The engine writes its pictures uncompressed (core/png_write.h: stored deflate blocks, filter 0, RGB), about
6 MB at 1920 x 1080. An answer carries a picture as base64 text, so the server sends a copy instead: read
(8 bits a channel, RGB or RGBA, any of the five row filters, not interlaced), shrunk by a whole factor
(each pixel the average of a k x k box) until its longer side is at most 'longest', and written again with
zlib's best compression. The full picture stays on disk and the answer names its path. Standard library only.
"""
import struct
import zlib

SIGNATURE = b"\x89PNG\r\n\x1a\n"


def read(path):
    """(width, height, channels, rows): rows is a list of bytes, 'channels' bytes a pixel. ValueError if unread."""
    data = open(path, "rb").read()
    if not data.startswith(SIGNATURE):
        raise ValueError(f"{path} is not a PNG")
    pos, idat, head = 8, [], None
    while pos + 8 <= len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        if kind == b"IHDR":
            head = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat.append(body)
        elif kind == b"IEND":
            break
        pos += 12 + length
    if head is None:
        raise ValueError(f"{path} has no IHDR")
    width, height, depth, colour, _, _, interlace = head
    if depth != 8 or colour not in (2, 6) or interlace != 0:
        raise ValueError(f"{path}: only 8-bit RGB or RGBA, not interlaced, is read here")
    channels = 3 if colour == 2 else 4
    raw = zlib.decompress(b"".join(idat))
    stride = width * channels
    rows, prev = [], bytes(stride)
    for y in range(height):
        start = y * (stride + 1)
        kind, line = raw[start], bytearray(raw[start + 1:start + 1 + stride])
        if kind == 1:
            for i in range(channels, stride):
                line[i] = (line[i] + line[i - channels]) & 255
        elif kind == 2:
            line = bytearray((a + b) & 255 for a, b in zip(line, prev))
        elif kind == 3:
            for i in range(stride):
                left = line[i - channels] if i >= channels else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 255
        elif kind == 4:
            for i in range(stride):
                a = line[i - channels] if i >= channels else 0
                b, c = prev[i], prev[i - channels] if i >= channels else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        elif kind != 0:
            raise ValueError(f"{path}: unknown row filter {kind}")
        rows.append(bytes(line))
        prev = rows[-1]
    return width, height, channels, rows


def shrink(width, height, channels, rows, longest):
    """The picture as RGB, each side divided by the least whole k that brings the longer one to <= longest."""
    k = max(1, -(-max(width, height) // max(1, longest)))
    if k == 1 and channels == 3:
        return width, height, rows
    w, h = width // k, height // k
    out = []
    for y in range(h):
        sums = [0] * (w * 3)
        for row in rows[y * k:(y + 1) * k]:
            for x in range(w):
                base = x * k * channels
                for dx in range(k):
                    p = base + dx * channels
                    sums[x * 3] += row[p]
                    sums[x * 3 + 1] += row[p + 1]
                    sums[x * 3 + 2] += row[p + 2]
        n = k * k
        out.append(bytes(s // n for s in sums))
    return w, h, out


def write_bytes(width, height, rows):
    """An RGB picture as PNG bytes: filter 0 rows, zlib level 9."""
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)
    raw = b"".join(b"\x00" + r for r in rows)
    return (SIGNATURE + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def small_copy(path, longest):
    """(png bytes, width, height, original width, original height) of the picture at 'path', made small."""
    width, height, channels, rows = read(path)
    w, h, small = shrink(width, height, channels, rows, longest)
    return write_bytes(w, h, small), w, h, width, height
