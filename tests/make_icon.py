# Generates setup/app.ico (gradient rounded square + magnifier), no dependencies.
import struct, zlib, math, sys
def render(N):
    S = 4  # supersampling
    px = bytearray()
    r = 0.24 * N; m = 0.06 * N
    c0 = (0x5b, 0x7c, 0xfa); c1 = (0xf5, 0x5b, 0x9a)
    cx, cy, rad, ring = 0.43 * N, 0.43 * N, 0.19 * N, 0.075 * N
    for y in range(N):
        px.append(0)
        for x in range(N):
            acc = [0, 0, 0, 0]
            for sy in range(S):
                for sx in range(S):
                    fx = x + (sx + .5) / S; fy = y + (sy + .5) / S
                    # rounded rect
                    dx = max(m + r - fx, 0, fx - (N - m - r)); dy = max(m + r - fy, 0, fy - (N - m - r))
                    if dx * dx + dy * dy > r * r: continue
                    t = (fx + fy) / (2 * N)
                    col = [c0[i] + (c1[i] - c0[i]) * t for i in range(3)]
                    d = math.hypot(fx - cx, fy - cy)
                    white = abs(d - rad) < ring / 2
                    # handle
                    hx0, hy0, hx1, hy1 = cx + rad * .72, cy + rad * .72, 0.74 * N, 0.74 * N
                    vx, vy = hx1 - hx0, hy1 - hy0
                    tt = max(0, min(1, ((fx - hx0) * vx + (fy - hy0) * vy) / (vx * vx + vy * vy)))
                    if math.hypot(fx - (hx0 + vx * tt), fy - (hy0 + vy * tt)) < ring * .62: white = True
                    if white: col = [255, 255, 255]
                    acc[0] += col[0]; acc[1] += col[1]; acc[2] += col[2]; acc[3] += 255
            n = S * S
            a = acc[3] / n
            if a: px += bytes([int(acc[0] / (acc[3] / 255)), int(acc[1] / (acc[3] / 255)), int(acc[2] / (acc[3] / 255)), int(a)])
            else: px += b"\0\0\0\0"
    def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", N, N, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(bytes(px), 9)) + chunk(b"IEND", b"")
sizes = [16, 24, 32, 48, 64, 128, 256]
imgs = [render(n) for n in sizes]
out = struct.pack("<HHH", 0, 1, len(sizes)); off = 6 + 16 * len(sizes)
for n, d in zip(sizes, imgs):
    out += struct.pack("<BBBBHHII", n % 256, n % 256, 0, 0, 1, 32, len(d), off); off += len(d)
open(sys.argv[1], "wb").write(out + b"".join(imgs))
open(sys.argv[1].replace(".ico", "256.png"), "wb").write(imgs[-1])
