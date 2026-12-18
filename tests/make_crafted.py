"""Writes hostile and unusual inputs for tests/parsertest.cpp into tests/crafted/.

  loop.tar       a header whose size field wraps the read offset back to 0 (used to hang)
  wrap.exe       a PE header offset near 4 GB that wraps the bounds check (used to crash)
  hugecd.zip     an end-of-central-directory record claiming a 4 GB directory
  zip64.zip      a valid ZIP64 archive: must list hello.txt and dir/world.txt
  prefixed.zip   a valid archive with junk in front (self-extractor style): must list a.txt
"""
import io, os, struct, zipfile

out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "crafted")
os.makedirs(out, exist_ok=True)

def write(name, data):
    with open(os.path.join(out, name), "wb") as f:
        f.write(data)

# tar: type 'x' (skipped, so the entry cap never triggers), base-256 size = 2**64 - 512
hdr = bytearray(512)
hdr[0:4] = b"evil"
hdr[124:136] = b"\x80" + b"\x00" * 3 + struct.pack(">Q", 2**64 - 512)
hdr[156] = ord("x")
hdr[257:262] = b"ustar"
write("loop.tar", bytes(hdr) + b"\x00" * 1024)

pe = bytearray(4096)
pe[0:2] = b"MZ"
pe[0x3C:0x40] = struct.pack("<I", 0xFFFFFF90)
write("wrap.exe", bytes(pe))

eocd = struct.pack("<4sHHHHIIH", b"PK\x05\x06", 0, 0, 1, 1, 0xFFFFFFF0, 0, 0)
write("hugecd.zip", b"PK\x03\x04" + b"\x00" * 64 + eocd)

buf = io.BytesIO()
with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
    for name in ("hello.txt", "dir/world.txt"):
        with z.open(zipfile.ZipInfo(name), "w", force_zip64=True) as f:
            f.write(b"hello " * 100)
data = bytearray(buf.getvalue())
# Force a ZIP64 end-of-central-directory record: Python only writes one when the counts overflow.
eo = data.rfind(b"PK\x05\x06")
disk, cd_disk, n_disk, n_total, cd_size, cd_off, clen = struct.unpack("<HHHHIIH", data[eo + 4:eo + 22])
z64 = struct.pack("<4sQHHIIQQQQ", b"PK\x06\x06", 44, 45, 45, 0, 0, n_disk, n_total, cd_size, cd_off)
loc = struct.pack("<4sIQI", b"PK\x06\x07", 0, eo, 1)
new_eocd = struct.pack("<4sHHHHIIH", b"PK\x05\x06", 0, 0, 0xFFFF, 0xFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0)
write("zip64.zip", bytes(data[:eo]) + z64 + loc + new_eocd)

buf = io.BytesIO()
with zipfile.ZipFile(buf, "w") as z:
    z.writestr("a.txt", "a")
write("prefixed.zip", b"MZ" + b"\x90" * 5000 + buf.getvalue())
print("wrote", sorted(os.listdir(out)))
