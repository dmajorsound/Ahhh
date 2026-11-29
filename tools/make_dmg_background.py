#!/usr/bin/env python3
"""Redraws the footer line of the macOS disk image background.

    python3 tools/make_dmg_background.py

The two pictures installer/mac_dmg/background.png (640 x 420) and background@2x.png (1280 x 840) are the window
background of the .dmg. Everything above the footer (name, logo, the numbered steps) stays exactly as it is in the
files; only the gray footer line at the bottom is cleared and written again, with the text in FOOTER below.
Change FOOTER, run the script, look at both pictures, commit them.

Font: IBM Plex Sans Regular (installer/mac_dmg/fonts, SIL Open Font License) - the font of the rest of the picture.
A footer that is wider than the picture is wrapped at a word; the lines then sit a little higher so that the block
keeps its distance from the lower edge.
Needs Pillow (pip install pillow).
"""
import os
from PIL import Image, ImageDraw, ImageFont

FOOTER = ("Quit your DAW first. The installer is not signed by Apple, so macOS blocks it the first time "
          "– step 2 lets it through.")

HERE = os.path.dirname(os.path.abspath(__file__))
DMG = os.path.join(HERE, "..", "installer", "mac_dmg")
FONT = os.path.join(DMG, "fonts", "IBMPlexSans-Regular.ttf")
COLOR = (85, 85, 88)          # the gray of the footer
WHITE = (255, 255, 255)

# per picture: file, font size, left edge, top of a single footer line, line step, where the footer area starts
# (everything from there down is cleared), right edge the text must not pass. Measured from the 1.4.0 pictures.
PICTURES = [
    ("background.png",    11, 24, 387, 18, 370, 616),
    ("background@2x.png", 23, 48, 773, 36, 740, 1232),
]


def wrap(text, font, width):
    """Splits text into lines no wider than width (in pixels), breaking at spaces."""
    lines, cur = [], ""
    for word in text.split(" "):
        test = (cur + " " + word).strip()
        if cur and font.getlength(test) > width:
            lines.append(cur)
            cur = word
        else:
            cur = test
    lines.append(cur)
    return lines


def main():
    for name, size, left, top, step, clear_from, right in PICTURES:
        path = os.path.join(DMG, name)
        im = Image.open(path).convert("RGB")
        draw = ImageDraw.Draw(im)
        draw.rectangle([0, clear_from, im.width, im.height], fill=WHITE)      # the old footer goes
        font = ImageFont.truetype(FONT, size)
        lines = wrap(FOOTER, font, right - left)
        y = top - (len(lines) - 1) * step // 2                                 # more lines: the block moves up
        for line in lines:
            draw.text((left, y), line, font=font, fill=COLOR)
            y += step
        im.save(path, optimize=True)
        print("%s: %d x %d, footer in %d line(s)" % (name, im.width, im.height, len(lines)))


if __name__ == "__main__":
    main()
