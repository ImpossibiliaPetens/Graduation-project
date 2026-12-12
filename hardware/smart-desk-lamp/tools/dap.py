"""Minimal SWD access to an STM32F1 through a CMSIS-DAP (HID) probe.

Connecting and reading leave the target running. Only the callers that write
(tools/flash.py) halt, reset or change it.
"""
import struct

import hid

VID, PID = 0x0D28, 0x0204

DP_IDCODE_R, DP_ABORT_W, DP_CTRL_W, DP_CTRL_R, DP_SELECT_W = 0x02, 0x00, 0x04, 0x06, 0x08
AP_CSW_W, AP_TAR_W, AP_DRW_W, AP_DRW_R = 0x01, 0x05, 0x0D, 0x0F

CSW_HALFWORD = 0x23000001
CSW_WORD = 0x23000002
CSW_WORD_INCREMENT = 0x23000012


class Target:
    def __enter__(self):
        self.dev = hid.device()
        self.dev.open(VID, PID)
        self._command(0x02, 1)                               # connect, SWD
        self._command(0x11, *struct.pack("<I", 2_000_000))   # clock
        self._command(0x04, 0, 100, 0, 0, 0)
        self._command(0x13, 0)
        for bits, data in ((56, [0xFF] * 7), (16, [0x9E, 0xE7]),
                           (56, [0xFF] * 7), (8, [0x00])):
            self._command(0x12, bits, *data)
        self.dpidr = self._transfer(DP_IDCODE_R)
        self._transfer(DP_ABORT_W, 0x1E)
        self._transfer(DP_SELECT_W, 0)
        self._transfer(DP_CTRL_W, 0x50000000)
        self._transfer(DP_CTRL_R)
        return self

    def __exit__(self, *exc):
        try:
            self._transfer(DP_CTRL_W, 0)
            self._command(0x03)
        finally:
            self.dev.close()

    def _command(self, *payload):
        data = bytes(payload)
        self.dev.write(b"\x00" + data.ljust(64, b"\x00"))
        reply = bytes(self.dev.read(64, 2000))
        if not reply or reply[0] != data[0]:
            raise RuntimeError(f"probe did not answer command 0x{data[0]:02X}")
        return reply

    def _transfer(self, request, value=None):
        extra = b"" if value is None else struct.pack("<I", value)
        reply = self._command(0x05, 0, 1, request, *extra)
        if reply[1] != 1 or reply[2] != 1:
            raise RuntimeError(f"target not responding (SWD ACK = {reply[2]})")
        return struct.unpack_from("<I", reply, 3)[0] if request & 0x02 else None

    def read32(self, address):
        self._transfer(AP_CSW_W, CSW_WORD)
        self._transfer(AP_TAR_W, address)
        return self._transfer(AP_DRW_R)

    def write32(self, address, value):
        self._transfer(AP_CSW_W, CSW_WORD)
        self._transfer(AP_TAR_W, address)
        self._transfer(AP_DRW_W, value)

    def write_halfwords(self, address, data):
        """16-bit writes, as STM32F1 flash programming requires.

        The range must not cross a 1 KB boundary. Erased values are skipped.
        """
        self._transfer(AP_CSW_W, CSW_HALFWORD)
        for offset in range(0, len(data), 2):
            half = struct.unpack_from("<H", data, offset)[0]
            if half == 0xFFFF:
                continue
            current = address + offset
            self._transfer(AP_TAR_W, current)
            self._transfer(AP_DRW_W, half << (8 * (current & 2)))   # byte lane

    def read_bytes(self, address, length):
        """Word-aligned bulk read; TAR is reloaded at every 1 KB boundary."""
        self._transfer(AP_CSW_W, CSW_WORD_INCREMENT)
        out = bytearray()
        while len(out) < length:
            current = address + len(out)
            if len(out) == 0 or current % 1024 == 0:
                self._transfer(AP_TAR_W, current)
            words = min(14, (1024 - current % 1024) // 4, (length - len(out) + 3) // 4)
            reply = self._command(0x06, 0, words, 0, AP_DRW_R)
            if reply[1] != words or reply[3] != 1:
                raise RuntimeError(f"block read failed at 0x{current:08X}")
            out += reply[4:4 + 4 * words]
        return bytes(out[:length])
