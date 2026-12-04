"""Original Neon Black folder icons (closed + open) for every accent colour.

Writes dist/themes/<Color>/folder.ico and folder_open.ico, plus dist/folder_preview.png.
"""
import os

from PIL import Image, ImageChops, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
DIST = os.path.join(HERE, "dist")
COLORS = {
    "Red": (255, 40, 60),
    "Blue": (40, 120, 255),
    "Purple": (160, 70, 255),
    "Green": (30, 225, 110),
    "Cyan": (0, 215, 230),
}
N = 1024  # master canvas
SIZES = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]


def vgrad(w, h, top, bottom):
    g = Image.new("RGBA", (1, h))
    for y in range(h):
        t = y / max(1, h - 1)
        g.putpixel((0, y), tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,))
    return g.resize((w, h))


def mask_round(box, r):
    m = Image.new("L", (N, N), 0)
    ImageDraw.Draw(m).rounded_rectangle(box, radius=r, fill=255)
    return m


def folder(accent, open_=False):
    img = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    A = accent

    # soft accent glow under the folder
    glow = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    ImageDraw.Draw(glow).rounded_rectangle([150, 330, 874, 880], radius=90, fill=A + (150,))
    glow = glow.filter(ImageFilter.GaussianBlur(70))
    img = Image.alpha_composite(img, glow)

    # back panel with tab
    back = mask_round([96, 210, 928, 860], 70)
    tab = Image.new("L", (N, N), 0)
    ImageDraw.Draw(tab).rounded_rectangle([96, 150, 470, 320], radius=55, fill=255)
    ImageDraw.Draw(tab).polygon([(400, 150), (470, 150), (560, 260), (470, 260)], fill=255)
    back = ImageChops.lighter(back, tab)
    img.paste(vgrad(N, N, (70, 70, 80), (30, 30, 36)), (0, 0), back)
    tab_edge = Image.new("L", (N, N), 0)
    ImageDraw.Draw(tab_edge).rounded_rectangle([110, 150, 460, 175], radius=12, fill=255)
    tab_edge = ImageChops.multiply(tab_edge, tab)
    img.paste(Image.new("RGBA", (N, N), tuple(int(c * 0.75) for c in A) + (255,)), (0, 0), tab_edge)

    # a sheet of "paper" peeking out (accent tinted)
    paper = mask_round([170, 250, 854, 700], 36)
    img.paste(vgrad(N, N, (235, 235, 240), (190, 190, 198)), (0, 0), paper)
    stripe = Image.new("L", (N, N), 0)
    ImageDraw.Draw(stripe).rectangle([170, 250, 854, 290], fill=255)
    stripe = ImageChops.multiply(stripe, paper)
    img.paste(Image.new("RGBA", (N, N), A + (255,)), (0, 0), stripe)

    # front panel
    if open_:
        front_poly = [(60, 420), (964, 420), (900, 860), (124, 860)]
        fm = Image.new("L", (N, N), 0)
        ImageDraw.Draw(fm).polygon(front_poly, fill=255)
        fm = fm.filter(ImageFilter.GaussianBlur(3)).point(lambda v: 255 if v > 128 else 0)
        rounded = mask_round([60, 420, 964, 860], 60)
        fm = ImageChops.multiply(fm, rounded)
        top_y = 420
    else:
        fm = mask_round([96, 360, 928, 860], 70)
        top_y = 360
    img.paste(vgrad(N, N, (30, 30, 36), (10, 10, 12)), (0, 0), fm)

    # glossy highlight on the upper front
    gloss = Image.new("L", (N, N), 0)
    ImageDraw.Draw(gloss).rounded_rectangle([110, top_y + 10, 914, top_y + 170], radius=60, fill=14)
    gloss = ImageChops.multiply(gloss, fm)
    img.paste(Image.new("RGBA", (N, N), (255, 255, 255, 255)), (0, 0), gloss)

    # neon edge along the top of the front panel + its glow
    edge = Image.new("L", (N, N), 0)
    ImageDraw.Draw(edge).rounded_rectangle([96 if not open_ else 70, top_y, 928 if not open_ else 954, top_y + 18],
                                           radius=9, fill=255)
    eglow = edge.filter(ImageFilter.GaussianBlur(22))
    img.paste(Image.new("RGBA", (N, N), A + (255,)), (0, 0), eglow.point(lambda v: int(v * 0.9)))
    img.paste(Image.new("RGBA", (N, N), A + (255,)), (0, 0), edge)

    # small hexagon emblem
    import math
    cx, cy, r = 512, 640 if not open_ else 660, 70
    pts = [(cx + r * math.cos(math.radians(60 * i + 30)), cy + r * math.sin(math.radians(60 * i + 30))) for i in range(6)]
    hexm = Image.new("L", (N, N), 0)
    ImageDraw.Draw(hexm).polygon(pts, outline=255, width=16)
    img.paste(Image.new("RGBA", (N, N), A + (255,)), (0, 0), hexm)
    return img


def gloss(img):
    """Glass sheen: a soft diagonal white highlight over the upper-left, clipped to the icon."""
    alpha = img.getchannel("A").point(lambda v: 255 if v > 200 else 0)
    sheen = Image.new("L", (N, N), 0)
    d = ImageDraw.Draw(sheen)
    for i in range(0, 420, 4):  # diagonal band fading out
        d.line([(0, 380 - i), (380 - i, 0)], fill=max(0, 70 - i // 6), width=6)
    sheen = sheen.filter(ImageFilter.GaussianBlur(18))
    streak = Image.new("L", (N, N), 0)
    ImageDraw.Draw(streak).line([(120, 560), (560, 120)], fill=90, width=26)
    sheen = ImageChops.lighter(sheen, streak.filter(ImageFilter.GaussianBlur(10)))
    sheen = ImageChops.multiply(sheen, alpha)
    white = Image.new("RGBA", (N, N), (255, 255, 255, 255))
    out = img.copy()
    out.paste(white, (0, 0), sheen)
    return out


def save_ico(img, path):
    img = gloss(img)
    imgs = []
    for s in SIZES:
        imgs.append(img.resize((s, s), Image.LANCZOS))
    imgs[-1].save(path, format="ICO", sizes=[(s, s) for s in SIZES], append_images=imgs[:-1])


def main():
    preview = Image.new("RGBA", (len(COLORS) * 2 * 150 + 20, 300), (32, 32, 36, 255))
    pd = ImageDraw.Draw(preview)
    pd.rectangle([0, 150, preview.width, 300], fill=(235, 235, 235, 255))
    for i, (name, A) in enumerate(COLORS.items()):
        folder_dir = os.path.join(DIST, "themes", name)
        os.makedirs(folder_dir, exist_ok=True)
        for j, op in enumerate((False, True)):
            f = folder(A, op)
            save_ico(f, os.path.join(folder_dir, "folder_open.ico" if op else "folder.ico"))
            t = f.resize((128, 128), Image.LANCZOS)
            x = 10 + (i * 2 + j) * 150
            preview.alpha_composite(t, (x + 11, 11))
            preview.alpha_composite(f.resize((48, 48), Image.LANCZOS), (x + 51, 200))
        print("icons", name)
    preview.save(os.path.join(DIST, "folder_preview.png"))


if __name__ == "__main__":
    main()
