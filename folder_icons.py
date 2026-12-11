"""Original Neon Black folder icons (closed + open) for every accent colour.

Writes dist/themes/<Color>/folder.ico and folder_open.ico, plus dist/folder_preview.png.
"""
import os

from PIL import Image, ImageChops, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
DIST = os.path.join(HERE, "dist")
# theme name -> accent colour. The order is the colour index the app and the hook use (0..5).
COLORS = {
    "Red": (255, 40, 60),
    "Blue": (40, 120, 255),
    "Purple": (160, 70, 255),
    "Green": (30, 225, 110),
    "Cyan": (0, 215, 230),
    "GreenTech": (118, 185, 0),
}
# design family per theme: "neon" = rounded glossy + hexagon, "tech" = chamfered corners + chevrons + circuit lines
STYLES = {"GreenTech": "tech"}
N = 1024  # master canvas
SIZES = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]

_style = "neon"


def set_style(theme_name):
    global _style
    _style = STYLES.get(theme_name, "neon")


def style():
    return _style


def chamfer_points(box, cut):
    """Rectangle with the top-left and bottom-right corners cut at 45 degrees (tech look)."""
    x0, y0, x1, y1 = box
    c = min(cut, (x1 - x0) / 2, (y1 - y0) / 2)
    s = c * 0.35  # small bevel on the other two corners
    return [(x0 + c, y0), (x1 - s, y0), (x1, y0 + s), (x1, y1 - c), (x1 - c, y1), (x0 + s, y1), (x0, y1 - s), (x0, y0 + c)]


def shape_mask(box, r):
    """Panel / tile mask in the current style: rounded (neon) or chamfered (tech)."""
    m = Image.new("L", (N, N), 0)
    d = ImageDraw.Draw(m)
    if _style == "tech":
        d.polygon(chamfer_points(box, r * 1.1), fill=255)
    else:
        d.rounded_rectangle(box, radius=r, fill=255)
    return m


def shape_outline(d, box, r, fill, width):
    if _style == "tech":
        pts = chamfer_points(box, r * 1.1)
        d.line(pts + [pts[0]], fill=fill, width=width, joint="curve")
    else:
        d.rounded_rectangle(box, radius=r, outline=fill, width=width)


def vgrad(w, h, top, bottom):
    g = Image.new("RGBA", (1, h))
    for y in range(h):
        t = y / max(1, h - 1)
        g.putpixel((0, y), tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,))
    return g.resize((w, h))


def mask_round(box, r):
    return shape_mask(box, r)  # follows the current style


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
    if _style == "tech":
        ImageDraw.Draw(tab).polygon([(96, 196), (142, 150), (470, 150), (570, 250), (570, 320), (96, 320)], fill=255)
    else:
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

    import math
    cy = 640 if not open_ else 660
    em = Image.new("L", (N, N), 0)
    ed = ImageDraw.Draw(em)
    if _style == "tech":
        # double chevron + two speed stripes along the front panel
        for k, x in enumerate((448, 520)):
            ed.line([(x - 40, cy - 60), (x + 10, cy), (x - 40, cy + 60)], fill=255 if k else 170, width=22, joint="curve")
        ed.polygon([(150, cy + 150), (560, cy + 150), (540, cy + 170), (150, cy + 170)], fill=200)
        ed.polygon([(150, cy + 190), (420, cy + 190), (400, cy + 206), (150, cy + 206)], fill=120)
    else:
        # small hexagon emblem
        cx, r = 512, 70
        pts = [(cx + r * math.cos(math.radians(60 * i + 30)), cy + r * math.sin(math.radians(60 * i + 30))) for i in range(6)]
        ed.polygon(pts, outline=255, width=16)
    em = ImageChops.multiply(em, fm)
    img.paste(Image.new("RGBA", (N, N), A + (255,)), (0, 0), em.filter(ImageFilter.GaussianBlur(10)).point(lambda v: v // 2))
    img.paste(Image.new("RGBA", (N, N), A + (255,)), (0, 0), em)
    return img


def gloss(img):
    """Glass sheen: a soft diagonal white highlight over the upper-left, clipped to the icon."""
    alpha = img.getchannel("A").point(lambda v: 255 if v > 200 else 0)
    if _style == "tech":  # one hard-edged diagonal glint instead of a soft glass band
        sheen = Image.new("L", (N, N), 0)
        ImageDraw.Draw(sheen).polygon([(0, 300), (300, 0), (360, 0), (0, 360)], fill=46)
        ImageDraw.Draw(sheen).polygon([(0, 420), (420, 0), (440, 0), (0, 440)], fill=30)
        sheen = ImageChops.multiply(sheen, alpha)
        out = img.copy()
        out.paste(Image.new("RGBA", (N, N), (255, 255, 255, 255)), (0, 0), sheen)
        return out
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


START_FOLDER_MAX = 8000  # the Start menu folder image is swapped in place inside a system file: it must stay small


def save_start_folder(img, path):
    """Small PNG for the Start menu's folder image (shown at about 20 px)."""
    import io
    for size, colors in ((96, 0), (96, 128), (80, 96), (64, 64), (48, 48)):
        im = img.resize((size, size), Image.LANCZOS)
        if colors:
            im = im.quantize(colors=colors, method=Image.FASTOCTREE)
        buf = io.BytesIO()
        im.save(buf, format="PNG", optimize=True)
        if buf.tell() <= START_FOLDER_MAX:
            with open(path, "wb") as fh:
                fh.write(buf.getvalue())
            return
    raise RuntimeError("start folder image too large")


def main():
    preview = Image.new("RGBA", (len(COLORS) * 2 * 150 + 20, 300), (32, 32, 36, 255))
    pd = ImageDraw.Draw(preview)
    pd.rectangle([0, 150, preview.width, 300], fill=(235, 235, 235, 255))
    for i, (name, A) in enumerate(COLORS.items()):
        set_style(name)
        folder_dir = os.path.join(DIST, "themes", name)
        os.makedirs(folder_dir, exist_ok=True)
        for j, op in enumerate((False, True)):
            f = folder(A, op)
            save_ico(f, os.path.join(folder_dir, "folder_open.ico" if op else "folder.ico"))
            if not op:
                save_start_folder(gloss(f), os.path.join(folder_dir, "startfolder.png"))
            t = f.resize((128, 128), Image.LANCZOS)
            x = 10 + (i * 2 + j) * 150
            preview.alpha_composite(t, (x + 11, 11))
            preview.alpha_composite(f.resize((48, 48), Image.LANCZOS), (x + 51, 200))
        print("icons", name)
    preview.save(os.path.join(DIST, "folder_preview.png"))


if __name__ == "__main__":
    main()
