"""Back and front plates used by Explorer's folder previews (it draws back, then file previews, then front).

Writes app/thumb/back_<i>.ico and front_<i>.ico (i = colour index) and dist/thumb_preview.png.
"""
import math
import os

from PIL import Image, ImageChops, ImageDraw, ImageFilter

from folder_icons import COLORS, N, gloss, mask_round, set_style, style, vgrad

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "app", "thumb")
SIZES = [16, 24, 32, 48, 64, 96, 128, 256]
FRONT_TOP = 540


def back(A):
    img = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    glow = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    ImageDraw.Draw(glow).rounded_rectangle([150, 330, 874, 880], radius=90, fill=A + (140,))
    img = Image.alpha_composite(img, glow.filter(ImageFilter.GaussianBlur(70)))
    body = mask_round([96, 210, 928, 860], 70)
    tab = Image.new("L", (N, N), 0)
    if style() == "tech":
        ImageDraw.Draw(tab).polygon([(96, 196), (142, 150), (470, 150), (570, 250), (570, 320), (96, 320)], fill=255)
    else:
        ImageDraw.Draw(tab).rounded_rectangle([96, 150, 470, 320], radius=55, fill=255)
        ImageDraw.Draw(tab).polygon([(400, 150), (470, 150), (560, 260), (470, 260)], fill=255)
    body = ImageChops.lighter(body, tab)
    img.paste(vgrad(N, N, (70, 70, 80), (30, 30, 36)), (0, 0), body)
    edge = Image.new("L", (N, N), 0)
    ImageDraw.Draw(edge).rounded_rectangle([110, 150, 460, 175], radius=12, fill=255)
    img.paste(Image.new("RGBA", (N, N), tuple(int(c * 0.75) for c in A) + (255,)), (0, 0), ImageChops.multiply(edge, tab))
    return gloss(img)


def front(A):
    img = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    fm = mask_round([96, FRONT_TOP, 928, 860], 70)
    img.paste(vgrad(N, N, (30, 30, 36), (10, 10, 12)), (0, 0), fm)
    edge = Image.new("L", (N, N), 0)
    ImageDraw.Draw(edge).rounded_rectangle([96, FRONT_TOP, 928, FRONT_TOP + 18], radius=9, fill=255)
    img.paste(Image.new("RGBA", (N, N), A + (255,)), (0, 0), edge.filter(ImageFilter.GaussianBlur(22)))
    img.paste(Image.new("RGBA", (N, N), A + (255,)), (0, 0), edge)
    cx, cy, r = 512, 715, 60
    hexm = Image.new("L", (N, N), 0)
    hd = ImageDraw.Draw(hexm)
    if style() == "tech":  # double chevron + speed stripe
        for k, x in enumerate((470, 535)):
            hd.line([(x - 34, cy - 50), (x + 8, cy), (x - 34, cy + 50)], fill=255 if k else 170, width=18, joint="curve")
        hd.polygon([(150, cy + 90), (480, cy + 90), (464, cy + 106), (150, cy + 106)], fill=190)
    else:
        pts = [(cx + r * math.cos(math.radians(60 * i + 30)), cy + r * math.sin(math.radians(60 * i + 30))) for i in range(6)]
        hd.polygon(pts, outline=255, width=14)
    hexm = ImageChops.multiply(hexm, fm)
    img.paste(Image.new("RGBA", (N, N), A + (255,)), (0, 0), hexm)
    return gloss(img)


def save_ico(img, path):
    imgs = [img.resize((s, s), Image.LANCZOS) for s in SIZES]
    imgs[-1].save(path, format="ICO", sizes=[(s, s) for s in SIZES], append_images=imgs[:-1])


def main():
    os.makedirs(OUT, exist_ok=True)
    prev = Image.new("RGBA", (len(COLORS) * 230 + 10, 240), (36, 36, 40, 255))
    photo = Image.new("RGBA", (N, N), (0, 0, 0, 0))  # stand-in for a file preview
    ImageDraw.Draw(photo).rounded_rectangle([200, 300, 824, 760], radius=20, fill=(90, 150, 210, 255))
    for i, (name, A) in enumerate(COLORS.items()):
        set_style(name)
        b, f = back(A), front(A)
        save_ico(b, os.path.join(OUT, f"back_{i}.ico"))
        save_ico(f, os.path.join(OUT, f"front_{i}.ico"))
        comp = Image.alpha_composite(Image.alpha_composite(b, photo), f)
        prev.alpha_composite(comp.resize((220, 220), Image.LANCZOS), (10 + i * 230, 10))
        print("plates", name)
    prev.save(os.path.join(HERE, "dist", "thumb_preview.png"))


if __name__ == "__main__":
    main()
