"""Back up the whole 64 KB flash, reading it twice to make sure both passes agree."""
import hashlib
import pathlib
import struct
import sys

from dap import Target

BASE, SIZE = 0x08000000, 64 * 1024

path = pathlib.Path(sys.argv[1])
if path.exists():
    sys.exit(f"refusing to overwrite existing backup: {path}")

with Target() as target:
    first = target.read_bytes(BASE, SIZE)
    second = target.read_bytes(BASE, SIZE)

if first != second:
    sys.exit("two reads differ - backup NOT saved, check the SWD wiring")

path.parent.mkdir(parents=True, exist_ok=True)
path.write_bytes(first)

stack, reset = struct.unpack_from("<II", first)
print(f"saved   : {path.name} ({len(first)} bytes)")
print(f"used    : {len(first.rstrip(bytes([0xFF])))} bytes")
print(f"vectors : SP=0x{stack:08X} reset=0x{reset:08X}")
print(f"sha256  : {hashlib.sha256(first).hexdigest()}")
