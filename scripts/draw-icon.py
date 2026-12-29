#!/usr/bin/env python3
"""draw-icon.py: draws the icon, an axe made of the pixels of an old screen. It is white, and the edge of its blade has the colors of the looks.
Writes resources/icons/*.png and resources/axeterm.icns, so run it again when a look gets another color. Needs numpy and Pillow."""
import io, pathlib, re, struct
from multiprocessing import Pool
import numpy as np
from PIL import Image, ImageFilter

ROOT = pathlib.Path(__file__).resolve().parent.parent
LOOKS = ("amber", "green", "ibm-3278", "neon-cyan", "deep-blue", "ghost", "plasma")  # from left to right. The others write in white or black

# Half the width of every row, how many pixels the edge is thick, and how many columns of it each look has. A small icon has a shape of its own,
# so that a pixel of the axe is always a whole number of pixels on the screen.
LARGE = (4, 7, 9, 11, 10, 10, 9, 8, 8, 7, 6, 6, 5, 4, 4, 3, 5, 11, 11, 11), 3, (3, 3, 3, 4, 3, 3, 3)
MEDIUM = (4, 6, 8, 7, 6, 6, 5, 4, 4, 3, 2, 2, 4, 8, 8, 8), 2, (2, 2, 2, 4, 2, 2, 2)
SMALL = (3, 5, 6, 5, 4, 4, 3, 2, 3, 6, 6), 2, (1, 2, 2, 2, 2, 2, 1)
# The size of the picture: the shape, and how large each of its pixels is
ICONS = {16: (SMALL, 1), 24: (MEDIUM, 1), 32: (LARGE, 1), 48: (MEDIUM, 2), 64: (LARGE, 2), 96: (MEDIUM, 4), 128: (LARGE, 4), 256: (LARGE, 8), 512: (LARGE, 16)}
# On a Mac every icon has the same margin around it: 100 of 1024
MAC = {32: (MEDIUM, 1), 64: (MEDIUM, 2), 128: (LARGE, 3), 256: (LARGE, 6), 512: (LARGE, 13), 1024: (LARGE, 26)}
GLOW = (.34, 7), (.46, 18), (.52, 42), (.50, 100)  # how much light reaches how far, on 1024 pixels


def colors():
    """What the looks write in, from where they are defined"""
    text = (ROOT / "src/config.cpp").read_text()
    found = [re.search(r'\{"%s", "[^"]*", \{\{"text-color", S\("#(\w{6})"\)' % name, text)[1] for name in LOOKS]
    return [[int(c[i:i + 2], 16) / 255 for i in (0, 2, 4)] for c in found] + [[1, 1, 1]]


def axe(shape):
    """Which of the colors every pixel has, the last one is white, and -1 where there is none"""
    rows, edge, columns = shape
    half = max(rows)
    look = [i for i, n in enumerate(columns) for _ in range(n)]
    there = np.array([[abs(x + .5 - half) < w for x in range(2 * half)] for w in rows])
    top = there.argmax(0)
    return np.array([[-1 if not there[y, x] else look[x] if y < top[x] + edge else len(columns) for x in range(2 * half)] for y in range(len(rows))])


def tile(size):
    """How much of every point belongs to the black square with round corners"""
    r, k = 229.07 / 1024, 34.82 / 1024
    t = np.linspace(0, 1, 500)
    curve = lambda a, b, c, d: (1 - t) ** 3 * a + 3 * (1 - t) ** 2 * t * b + 3 * (1 - t) * t * t * c + t ** 3 * d
    x, y = curve(1 - r, 1 - k, 1, 1), curve(0, 0, k, r)  # one corner, the others are its mirror images
    fine = 8
    away = np.abs((np.arange(size * fine) + .5) / (size * fine) - .5)
    return (.5 - away[:, None] >= np.interp(.5 + away, x, y)).reshape(size, fine, size, fine).mean((1, 3))


def draw(size, shape, pixel, margin=0):
    wide = size - 2 * margin
    fine = 2 if wide <= 256 else 1  # drawn larger: the dark lines between the pixels are thin
    n, cell = wide * fine, pixel * fine
    picture, white = axe(shape), len(shape[2])
    height, width = picture.shape
    left, top = (wide - width * pixel) // 2 * fine, (wide - height * pixel) // 2 * fine
    light = np.zeros((n, n, 3))
    gap = cell * .05
    palette = colors()
    for (y, x), c in np.ndenumerate(picture):
        if c >= 0:
            light[round(top + y * cell + gap):round(top + (y + 1) * cell - gap), round(left + x * cell + gap):round(left + (x + 1) * cell - gap)] = palette[c]
    lit = light.max(2, keepdims=True) > 0
    # The glow: colors shine as much as white does, though they are darker. Nothing gets brighter from it than half.
    source = light * np.where(light.min(2, keepdims=True) < .99, 1.7, 1)
    m = n + n // 2
    fy, fx = np.fft.fftfreq(m)[:, None], np.fft.rfftfreq(m)[None]
    spread = 1.35 * sum(much * np.exp(-2 * (np.pi * far * n / 1024) ** 2 * (fx * fx + fy * fy)) for much, far in GLOW)
    glow = np.stack([np.fft.irfft2(np.fft.rfft2(source[..., i], (m, m)) * spread, (m, m))[:n, :n] for i in range(3)], 2).clip(0)
    rgb = np.where(lit, light, .5 * (1 - np.exp(-glow / .5)))
    rgb = rgb.reshape(wide, fine, wide, fine, 3).mean((1, 3))
    # A fine line around the tile, or it would be lost on a black desktop
    a = tile(wide)
    soft = np.asarray(Image.fromarray((a * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(wide / 1024 * 3 + .3)), float) / 255
    line = ((a - soft) * 4).clip(0, 1)[..., None] * .14
    rgb = rgb * (1 - line) + line
    out = Image.new("RGBA", (size, size))
    out.paste(Image.fromarray((np.dstack([rgb.clip(0, 1), a]) * 255 + .5).astype(np.uint8), "RGBA"), (margin, margin))
    return out


def job(what):
    size, mac = what
    file = io.BytesIO()
    (draw(size, *MAC[size], round(size * 100 / 1024)) if mac else draw(size, *ICONS[size])).save(file, "PNG", optimize=True)
    return file.getvalue()


if __name__ == "__main__":
    with Pool(4) as pool:
        icons, mac = pool.map(job, [(s, False) for s in ICONS], 1), dict(zip(MAC, pool.map(job, [(s, True) for s in MAC], 1)))
    (ROOT / "resources/icons").mkdir(exist_ok=True)
    for size, png in zip(ICONS, icons):
        (ROOT / f"resources/icons/{size}.png").write_bytes(png)
    kinds = (b"ic11", 32), (b"ic12", 64), (b"ic07", 128), (b"ic13", 256), (b"ic08", 256), (b"ic14", 512), (b"ic09", 512), (b"ic10", 1024)
    body = b"".join(kind + struct.pack(">I", len(mac[size]) + 8) + mac[size] for kind, size in kinds)
    (ROOT / "resources/axeterm.icns").write_bytes(b"icns" + struct.pack(">I", len(body) + 8) + body)
