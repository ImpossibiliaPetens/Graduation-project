#!/usr/bin/env python3
"""抓取 花园浇水 串口日志并保存成文件。

用法:
    pip install pyserial
    python tools/log_capture.py COM5            # Windows
    python tools/log_capture.py /dev/ttyUSB0    # Linux
    python tools/log_capture.py /dev/cu.usbserial-xxxx --baud 115200

- 日志按行写入 logs/garden_YYYYmmdd_HHMMSS.log,每行前面加电脑时间。
- 运行中在终端输入命令并回车即可发给开发板(help / status / dump / level i / water / auto on|off / set dry 30 ...)。
- Ctrl+C 退出。
"""
import argparse, datetime, os, sys, threading
import serial

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--dir", default="logs")
    a = ap.parse_args()

    os.makedirs(a.dir, exist_ok=True)
    name = datetime.datetime.now().strftime("garden_%Y%m%d_%H%M%S.log")
    path = os.path.join(a.dir, name)
    ser = serial.Serial(a.port, a.baud, timeout=0.2)
    print(f"[capture] {a.port} @ {a.baud} -> {path}  (Ctrl+C 退出,输入命令回车发送)")

    def sender():
        for line in sys.stdin:
            ser.write((line.strip() + "\n").encode())
    threading.Thread(target=sender, daemon=True).start()

    with open(path, "a", encoding="utf-8", buffering=1) as f:
        try:
            while True:
                raw = ser.readline()
                if not raw:
                    continue
                text = raw.decode("utf-8", errors="replace").rstrip("\r\n")
                stamp = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S.%f")[:-3]
                out = f"{stamp} | {text}"
                print(out)
                f.write(out + "\n")
        except KeyboardInterrupt:
            print("\n[capture] 已保存:", path)

if __name__ == "__main__":
    main()
