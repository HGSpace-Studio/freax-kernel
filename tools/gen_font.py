#!/usr/bin/env python3
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "usr" / "lib" / "aa_font.h"
FONT = "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc"
SIZE = 30
CJK = (
    "文件编辑终端设置桌面开始菜单退出打开保存关闭搜索网络音频显示系统"
    "时间日期应用游戏办公文档图片音乐视频浏览器下载上传帮助关于返回"
    "刷新复制粘贴删除新建文件夹主目录回收站最近项目此电脑磁盘内存处理器"
    "键盘鼠标触摸板显示器音量亮度电池电源字体语言中文英文简体繁体日文"
    "韩文俄文法文德文西班牙文调试信息错误警告成功失败正在加载完成"
    "自由怪人内核自研版本欢迎使用快捷键窗口任务栏壁纸图标鼠标光标"
    "安静服抗锯齿合成原生编辑器系统务成切列循环总览"
)

points = list(range(32, 127)) + list(range(0xA0, 0x100))
points += list(range(0x391, 0x3CA)) + list(range(0x410, 0x450))
points += [ord(ch) for ch in CJK]
points = sorted(set(points))

font = ImageFont.truetype(FONT, SIZE, index=2)
ascent, descent = font.getmetrics()
line_height = ascent + descent
glyphs = []
bitmap = bytearray()
for cp in points:
    ch = chr(cp)
    img = Image.new("L", (SIZE * 2, SIZE * 2), 0)
    d = ImageDraw.Draw(img)
    d.text((SIZE // 2, SIZE // 2), ch, font=font, fill=255)
    box = img.getbbox()
    if not box:
        glyphs.append((cp, 0, 0, 0, 0, int(font.getlength(ch)), 0))
        continue
    x0, y0, x1, y1 = box
    w = x1 - x0
    h = y1 - y0
    off = len(bitmap)
    crop = img.crop((x0, y0, x1, y1)).tobytes()
    bitmap.extend(crop)
    glyphs.append((cp, w, h, x0 - SIZE // 2, y0 - SIZE // 2,
                   int(font.getlength(ch)), off))

lines = ["#ifndef FREAX_AA_FONT_H", "#define FREAX_AA_FONT_H",
         "#include <freax/types.h>", "",
         "struct aa_glyph { u32 cp; u16 w, h; s16 xoff, yoff; u16 adv; u32 off; };",
         "#define AA_FONT_SIZE %d" % SIZE,
         "#define AA_FONT_LINE %d" % line_height,
         "#define AA_FONT_COUNT %d" % len(glyphs),
         "static const unsigned char aa_font_bitmap[%d] = {" % max(1, len(bitmap))]
for i in range(0, len(bitmap), 24):
    lines.append(",".join(str(b) for b in bitmap[i:i + 24]) + ",")
lines.append("};")
lines.append("static const struct aa_glyph aa_font_glyphs[AA_FONT_COUNT] = {")
for g in glyphs:
    lines.append("{%d,%d,%d,%d,%d,%d,%d}," % g)
lines.append("};")
lines.append("#endif")
OUT.write_text("\n".join(lines) + "\n")
print("glyphs", len(glyphs), "bitmap", len(bitmap), "bytes")
