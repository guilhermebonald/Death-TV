"""Turns the BMP screens into PNG files and labelled contact sheets."""
import sys
from pathlib import Path

from PIL import Image, ImageDraw

src = Path(sys.argv[1])
dst = Path(sys.argv[2])
dst.mkdir(parents=True, exist_ok=True)
scale = 2
cols = 3
per_sheet = 12
pad = 14
label_h = 18

files = sorted(src.glob("*.bmp"))
shots = []
for f in files:
    im = Image.open(f).convert("RGB")
    big = im.resize((im.width * 3, im.height * 3), Image.NEAREST)
    big.save(dst / (f.stem + ".png"))
    shots.append((f.stem, im.resize((im.width * scale, im.height * scale), Image.NEAREST)))

w = 240 * scale
h = 135 * scale
for n in range(0, len(shots), per_sheet):
    part = shots[n:n + per_sheet]
    rows = (len(part) + cols - 1) // cols
    sheet = Image.new("RGB", (pad + cols * (w + pad), pad + rows * (h + label_h + pad)), (238, 238, 240))
    draw = ImageDraw.Draw(sheet)
    for i, (name, im) in enumerate(part):
        x = pad + (i % cols) * (w + pad)
        y = pad + (i // cols) * (h + label_h + pad)
        draw.text((x, y), name, fill=(40, 40, 48))
        sheet.paste(im, (x, y + label_h))
    out = dst / ("folha-%d.png" % (n // per_sheet + 1))
    sheet.save(out)
    print(out, len(part))
