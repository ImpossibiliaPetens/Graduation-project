"""Program an STM32F103 over SWD, without using the DAPLink USB drive.

    python tools/flash.py IMAGE.bin

Erases only the 1 KB pages the image covers, programs, verifies, then resets.
"""
import pathlib
import struct
import sys
import time

from dap import Target

FLASH_BASE, FLASH_LIMIT, PAGE = 0x08000000, 64 * 1024, 1024
KEYR, SR, CR, AR = 0x40022004, 0x4002200C, 0x40022010, 0x40022014
PG, PER, STRT, LOCK = 1 << 0, 1 << 1, 1 << 6, 1 << 7
BSY, ERRORS, CLEAR_FLAGS = 1 << 0, (1 << 2) | (1 << 4), (1 << 2) | (1 << 4) | (1 << 5)
DHCSR, DEMCR, AIRCR = 0xE000EDF0, 0xE000EDFC, 0xE000ED0C
SYSTEM_RESET = 0x05FA0004


def wait_ready(target):
    deadline = time.monotonic() + 2
    while (status := target.read32(SR)) & BSY:
        if time.monotonic() > deadline:
            raise RuntimeError("flash stayed busy")
    if status & ERRORS:
        raise RuntimeError(f"flash error, FLASH_SR = 0x{status:08X}")


def reset_and_halt(target):
    target.write32(DHCSR, 0xA05F0001)          # enable debug
    target.write32(DEMCR, 1)                   # stop at the reset vector
    target.write32(AIRCR, SYSTEM_RESET)
    time.sleep(0.1)
    if not target.read32(DHCSR) & (1 << 17):
        raise RuntimeError("core did not halt after reset")


def reset_and_run(target):
    target.write32(DEMCR, 0)
    target.write32(DHCSR, 0xA05F0000)          # leave debug mode
    target.write32(AIRCR, SYSTEM_RESET)
    time.sleep(0.2)


def main():
    image = pathlib.Path(sys.argv[1]).read_bytes()
    if not 8 <= len(image) <= FLASH_LIMIT:
        sys.exit("image size is out of range")
    stack, entry = struct.unpack_from("<II", image)
    if not (0x20000000 < stack <= 0x20005000 and FLASH_BASE < entry < FLASH_BASE + len(image)):
        sys.exit("this does not look like an STM32F103 image")
    image += b"\xff" * (-len(image) % 2)

    with Target() as target:
        reset_and_halt(target)
        target.write32(KEYR, 0x45670123)
        target.write32(KEYR, 0xCDEF89AB)
        if target.read32(CR) & LOCK:
            raise RuntimeError("flash did not unlock")
        target.write32(SR, CLEAR_FLAGS)

        for offset in range(0, len(image), PAGE):
            target.write32(CR, PER)
            target.write32(AR, FLASH_BASE + offset)
            target.write32(CR, PER | STRT)
            wait_ready(target)
            target.write32(CR, PG)
            target.write_halfwords(FLASH_BASE + offset, image[offset:offset + PAGE])
            wait_ready(target)
            target.write32(CR, 0)
            print(f"page {offset // PAGE + 1}/{(len(image) + PAGE - 1) // PAGE}", flush=True)

        target.write32(CR, LOCK)
        if target.read_bytes(FLASH_BASE, len(image)) != image:
            raise RuntimeError("verify FAILED, core left halted")
        print(f"verified {len(image)} bytes")
        reset_and_run(target)


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError) as error:
        sys.exit(f"ERROR: {error}")
