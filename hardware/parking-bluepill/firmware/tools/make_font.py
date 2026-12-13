"""从 Windows 宋体生成屏幕用到的 12x12 汉字点阵 (XBM 格式) -> src/font_cn.h
屏幕上要加新汉字时,把字加到 CHARS 里再运行一次: python tools/make_font.py"""
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

CHARS = "车位空闲有标定中故障道闸抬起落下手动开关按松次光气正常预热报警放行"
font = ImageFont.truetype(r"C:\Windows\Fonts\simsun.ttc", 12)

lines = [
    "// 由 tools/make_font.py 生成,不要手改",
    "#pragma once",
    "#include <stdint.h>",
    "struct CnGlyph { uint16_t code; uint8_t bits[24]; };",
    "static const CnGlyph CN_GLYPHS[] = {",
]
for ch in CHARS:
    img = Image.new("1", (12, 12), 0)
    draw = ImageDraw.Draw(img)
    draw.fontmode = "1"  # 不做抗锯齿
    draw.text((0, 0), ch, font=font, fill=1)
    data = []
    for y in range(12):
        row = sum(1 << x for x in range(12) if img.getpixel((x, y)))
        data += [row & 0xFF, row >> 8]  # XBM: 低位在左
    lines.append(f"    {{0x{ord(ch):04X}, {{{', '.join(f'0x{b:02X}' for b in data)}}}}},  // {ch}")
lines.append("};")
out = Path(__file__).resolve().parent.parent / "src" / "font_cn.h"
out.write_text("\n".join(lines) + "\n", encoding="utf-8")
print(len(CHARS), "glyphs ->", out.name)
