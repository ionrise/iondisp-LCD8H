"""Convert build/ui_*.ppm to PNG and make an overview sheet (build/ui_sheet.png)."""
import sys, glob, os
from PIL import Image
d = sys.argv[1] if len(sys.argv) > 1 else "build"
files = sorted(glob.glob(os.path.join(d, "ui_*.ppm")))
ims = []
for f in files:
    im = Image.open(f); im.save(f[:-4] + ".png"); ims.append(im)
if ims:
    cols = 2; rows = (len(ims) + 1) // 2
    sheet = Image.new("RGB", (cols * 490, rows * 330), (60, 60, 60))
    for i, im in enumerate(ims):
        sheet.paste(im, ((i % cols) * 490 + 5, (i // cols) * 330 + 5))
    sheet.save(os.path.join(d, "ui_sheet.png"))
    print("sheet:", os.path.join(d, "ui_sheet.png"), len(ims), "screens")
