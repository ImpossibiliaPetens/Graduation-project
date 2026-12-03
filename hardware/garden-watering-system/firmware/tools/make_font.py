#!/usr/bin/env python3
"""生成 OLED 用的精简中文字库 src/font_garden_cn12.h。

只收 main.cpp 里 "OLED 中文界面 BEGIN/END" 两行标记之间用到的汉字和符号,
再加上全部 ASCII, 这样字库只有几 KB, STM32F103C8T6 的 64KB Flash 放得下。
改了界面文字(加了新汉字)后要重新运行一次。

需要:
  1. u8g2 的 bdfconv 工具: https://github.com/olikraus/u8g2/tree/master/tools/font/bdfconv
     (Linux/macOS 下进目录 make 或 gcc -O2 -o bdfconv *.c; Windows 有现成的 bdfconv.exe)
  2. 文泉驿 12 点阵 BDF: u8g2 仓库 tools/font/bdf/wenquanyi_9pt.bdf

用法:
  python tools/make_font.py --bdfconv path/to/bdfconv --bdf path/to/wenquanyi_9pt.bdf
"""
import argparse, os, re, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "src")
NAME = "font_garden_cn12"


def collect_chars(main_cpp):
    text = open(main_cpp, encoding="utf-8").read()
    m = re.search(r"OLED 中文界面 BEGIN.*?\n(.*?)// ===== OLED 中文界面 END", text, re.S)
    if not m:
        sys.exit("main.cpp 里找不到 OLED 中文界面 BEGIN/END 标记")
    body = m.group(1)
    # 只看字符串里的内容, 注释里的汉字不收
    strings = re.findall(r'"((?:[^"\\]|\\.)*)"', body)
    chars = {c for s in strings for c in s if ord(c) > 126}
    return sorted(chars, key=ord)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bdfconv", required=True)
    ap.add_argument("--bdf", required=True)
    a = ap.parse_args()

    chars = collect_chars(os.path.join(SRC, "main.cpp"))
    print(f"界面用到 {len(chars)} 个非 ASCII 字符:", "".join(chars))
    mapping = "32-126," + ",".join(str(ord(c)) for c in chars)

    with tempfile.TemporaryDirectory() as td:
        out_c = os.path.join(td, "font.c")
        subprocess.run([a.bdfconv, "-f", "1", "-m", mapping, "-n", NAME, "-o", out_c, a.bdf], check=True)
        body = open(out_c, encoding="latin1").read()

    hdr = os.path.join(SRC, NAME + ".h")
    with open(hdr, "w", encoding="utf-8") as f:
        f.write("// 自动生成, 不要手改: python tools/make_font.py (见文件头说明)\n")
        f.write("// 文泉驿 12 点阵 (wenquanyi_9pt.bdf, GPL 字体, 随 u8g2 发布) 的子集\n")
        f.write("// 包含字符: ASCII + " + "".join(chars) + "\n")
        f.write("#pragma once\n#include <U8g2lib.h>\n\n")
        f.write(body)
    print("已生成", os.path.relpath(hdr))


if __name__ == "__main__":
    main()
