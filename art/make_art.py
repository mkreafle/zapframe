#!/usr/bin/env python3
"""Draws Zapframe's Steam library artwork into this folder. Needs Pillow."""
import os, random
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONT = os.path.join(HERE, "../assets/GoogleSansFlex.ttf")
SURFACE, HIGH, SECONDARY = (17, 20, 24), (39, 42, 47), (59, 72, 88)
PRIMARY, TEXT, OUTLINE = (160, 202, 253), (225, 226, 232), (141, 145, 153)
S = 2  # supersampling


def font(px, weight=600):
    f = ImageFont.truetype(FONT, px)
    f.set_variation_by_axes([{b"Weight": weight, b"Optical Size": 72, b"Width": 100}.get(a["name"], a["default"])
                             for a in f.get_variation_axes()])
    return f


def guide(w, h, row, seed, lit):
    """A programme guide running off every edge; `lit` = (row, x0, x1) as fractions is the show that is on."""
    im = Image.new("RGB", (w, h), SURFACE)
    d = ImageDraw.Draw(im)
    rnd, gap = random.Random(seed), row // 9
    show = lambda x0, x1, y, c: d.rounded_rectangle((x0, y, x1, y + row - gap), row // 4, c)
    length = lambda: rnd.randint(int(row * 1.3), int(row * 4.2))
    tone = lambda: SECONDARY if rnd.random() < .28 else HIGH
    for r in range(h // row + 2):
        y, x = r * row - row // 3, -rnd.randint(0, row * 2)
        if r == lit[0]:  # the lit show first, then its neighbours outwards from it
            left, x = int(lit[1] * w), int(lit[2] * w) + gap
            show(left, x - gap, y, PRIMARY)
            while left > 0:
                n = length()
                show(left - n, left - gap, y, tone())
                left -= n
        while x < w:
            n = length()
            show(x, x + n - gap, y, tone())
            x += n
    return im


def shade(im, box, strength):
    """Darkens towards `box` so the mark on top stays readable."""
    m = Image.new("L", im.size, 0)
    ImageDraw.Draw(m).rounded_rectangle(box, 80, fill=strength)
    m = m.filter(ImageFilter.GaussianBlur(im.size[0] // 16))
    im.paste(Image.new("RGB", im.size, SURFACE), (0, 0), m)


def tv(im, x, y, u):
    """The app icon's television, u pixels wide."""
    d, k = ImageDraw.Draw(im), u / 112
    p = lambda a, b: (x + (a - 8) * k, y + (b - 8) * k)
    pts = [p(42, 12), p(64, 34), p(86, 12)]
    d.line(pts, OUTLINE, int(7 * k), joint="curve")
    for c in (pts[0], pts[2]):
        d.ellipse((c[0] - 3.5 * k, c[1] - 3.5 * k, c[0] + 3.5 * k, c[1] + 3.5 * k), OUTLINE)
    d.rounded_rectangle((*p(8, 32), *p(120, 112)), 18 * k, SECONDARY)
    d.rounded_rectangle((*p(18, 42), *p(110, 102)), 10 * k, SURFACE)
    d.polygon([p(70, 46), p(46, 76), p(61, 76), p(56, 98), p(82, 66), p(66, 66)], PRIMARY)


def word(im, cx, y, px, anchor="mm"):
    ImageDraw.Draw(im).text((cx, y), "Zapframe", TEXT, font(px), anchor=anchor)


def save(im, name, w, h):
    im.resize((w, h), Image.LANCZOS).save(os.path.join(HERE, name), optimize=True)


w, h = 600 * S, 900 * S
im = guide(w, h, 100 * S, 4, (7, .18, .82)); shade(im, (40 * S, 170 * S, w - 40 * S, 640 * S), 245)
tv(im, w // 2 - 150 * S, 190 * S, 300 * S); word(im, w // 2, 560 * S, 112 * S); save(im, "portrait.png", 600, 900)

w, h = 920 * S, 430 * S
im = guide(w, h, 82 * S, 9, (4, .52, .86)); shade(im, (20 * S, 70 * S, w - 20 * S, 290 * S), 245)
tv(im, 125 * S, 120 * S, 180 * S); word(im, 335 * S, 212 * S, 100 * S, "lm"); save(im, "wide.png", 920, 430)
save(im.crop((78 * S, 0, 842 * S, h)), "../firetv/app/src/main/res/drawable-xhdpi/banner.png", 640, 360)

w, h = 1920 * S, 620 * S
save(guide(w, h, 104 * S, 21, (2, .55, .78)), "hero.png", 1920, 620)

im = Image.new("RGBA", (1500 * S, 330 * S), (0, 0, 0, 0))
tv(im, 10 * S, 25 * S, 300 * S); word(im, 360 * S, 170 * S, 210 * S, "lm")
im = im.crop(im.getbbox()); save(im, "logo.png", im.width // S, im.height // S)

im = Image.new("RGBA", (256 * S, 256 * S), (0, 0, 0, 0))
tv(im, 12 * S, 18 * S, 232 * S); save(im, "icon.png", 256, 256)
