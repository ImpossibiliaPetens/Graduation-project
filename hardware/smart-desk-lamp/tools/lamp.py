"""Read the lamp firmware's status, or inject a command as if it had been spoken.

    python tools/lamp.py         show status
    python tools/lamp.py 2       send command 2 (read mode), then show status
    python tools/lamp.py 100     serial port self test

Commands: 1 night, 2 read, 3 light, 4 test reminder, 5 off, 6 auto, 7 stop music
"""
import struct
import sys
import time

from dap import Target

FIELDS = ("magic uptime_ms crystal_ok oled_address mode source duty adc reading_ms "
          "alarm voice_frames last_command rx_bytes tx_messages key1_presses "
          "key2_presses selftest command").split()
BASE = 0x20000000


def read(target):
    values = struct.unpack(f"<{len(FIELDS)}I", target.read_bytes(BASE, 4 * len(FIELDS)))
    if values[0] != 0x504D414C:
        sys.exit("lamp firmware is not running")
    return dict(zip(FIELDS, values))


if __name__ == "__main__":
    with Target() as target:
        if len(sys.argv) > 1:
            read(target)
            target.write32(BASE + 4 * FIELDS.index("command"), int(sys.argv[1]))
            time.sleep(1)
        state = read(target)
    for name in FIELDS[1:-1]:
        print(f"{name:13}: {state[name]}")
