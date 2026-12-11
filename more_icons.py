"""Special-folder and drive icons in the Neon Black style.

Writes dist/themes/<Color>/icons/{desktop,documents,downloads,music,pictures,videos,objects3d,drive,drive_system}.ico
and dist/icons_preview.png.
"""
import math
import os

from PIL import Image, ImageDraw, ImageFilter

from folder_icons import (COLORS, DIST, N, SIZES, chamfer_points, folder, gloss, mask_round, set_style,
                          shape_outline, style, vgrad)


def blank_folder(A):
    """The closed folder without its emblem (emblem area repainted), ready for a special-folder glyph."""
    img = folder(A, False)
    m = Image.new("L", (N, N), 0)
    if style() == "tech":
        ImageDraw.Draw(m).rectangle([360, 555, 600, 725], fill=255)  # chevrons (the speed stripes stay)
    else:
        ImageDraw.Draw(m).ellipse([420, 548, 604, 732], fill=255)  # hexagon
    img.paste(vgrad(N, N, (30, 30, 36), (10, 10, 12)), (0, 0), m)
    return img


def stroke(d, pts, A, w=22):
    d.line(pts, fill=A + (255,), width=w, joint="curve")


def glyph(name, A):
    g = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    d = ImageDraw.Draw(g)
    cx, cy = 512, 640
    if name == "desktop":
        d.rounded_rectangle([cx - 110, cy - 80, cx + 110, cy + 50], radius=14, outline=A + (255,), width=20)
        stroke(d, [(cx, cy + 50), (cx, cy + 85)], A)
        stroke(d, [(cx - 55, cy + 90), (cx + 55, cy + 90)], A)
    elif name == "documents":
        d.rounded_rectangle([cx - 75, cy - 100, cx + 75, cy + 100], radius=16, outline=A + (255,), width=20)
        for i, w in enumerate((90, 90, 60)):
            y = cy - 45 + i * 45
            stroke(d, [(cx - 45, y), (cx - 45 + w, y)], A, 16)
    elif name == "downloads":
        stroke(d, [(cx, cy - 95), (cx, cy + 40)], A)
        stroke(d, [(cx - 60, cy - 15), (cx, cy + 45), (cx + 60, cy - 15)], A)
        stroke(d, [(cx - 90, cy + 95), (cx + 90, cy + 95)], A)
    elif name == "music":
        stroke(d, [(cx - 40, cy + 60), (cx - 40, cy - 90), (cx + 80, cy - 115), (cx + 80, cy + 35)], A)
        d.ellipse([cx - 105, cy + 30, cx - 25, cy + 100], fill=A + (255,))
        d.ellipse([cx + 15, cy + 5, cx + 95, cy + 75], fill=A + (255,))
    elif name == "pictures":
        d.rounded_rectangle([cx - 115, cy - 85, cx + 115, cy + 85], radius=16, outline=A + (255,), width=20)
        d.polygon([(cx - 90, cy + 65), (cx - 25, cy - 10), (cx + 20, cy + 35), (cx + 50, cy + 5), (cx + 95, cy + 65)],
                  fill=A + (255,))
        d.ellipse([cx + 35, cy - 60, cx + 75, cy - 20], fill=A + (255,))
    elif name == "videos":
        d.rounded_rectangle([cx - 115, cy - 85, cx + 115, cy + 85], radius=16, outline=A + (255,), width=20)
        d.polygon([(cx - 35, cy - 50), (cx - 35, cy + 50), (cx + 50, cy)], fill=A + (255,))
    elif name == "objects3d":
        r = 100
        top = [(cx, cy - r), (cx + r * 0.87, cy - r / 2), (cx, cy), (cx - r * 0.87, cy - r / 2)]
        stroke(d, top + [top[0]], A, 18)
        stroke(d, [(cx - r * 0.87, cy - r / 2), (cx - r * 0.87, cy + r / 2), (cx, cy + r), (cx + r * 0.87, cy + r / 2),
                   (cx + r * 0.87, cy - r / 2)], A, 18)
        stroke(d, [(cx, cy), (cx, cy + r)], A, 18)
    glow = g.filter(ImageFilter.GaussianBlur(14))
    out = Image.alpha_composite(glow, g)
    return out


def special(name, A):
    return Image.alpha_composite(blank_folder(A), glyph(name, A))


def drive(A, system=False):
    img = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    glow = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    ImageDraw.Draw(glow).rounded_rectangle([140, 430, 884, 820], radius=90, fill=A + (140,))
    img = Image.alpha_composite(img, glow.filter(ImageFilter.GaussianBlur(70)))
    # slab body
    body = mask_round([90, 330, 934, 760], 80)
    img.paste(vgrad(N, N, (52, 52, 60), (14, 14, 17)), (0, 0), body)
    top = mask_round([90, 330, 934, 470], 80)
    hl = Image.new("RGBA", (N, N), (255, 255, 255, 22))
    img.paste(hl, (0, 0), top)
    d = ImageDraw.Draw(img)
    # vents
    for i in range(6):
        x = 520 + i * 60
        d.rounded_rectangle([x, 560, x + 26, 660], radius=13, fill=(8, 8, 10, 255))
    # accent LED strip + glow
    led = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    ImageDraw.Draw(led).rounded_rectangle([150, 700, 874, 722], radius=11, fill=A + (255,))
    img = Image.alpha_composite(img, led.filter(ImageFilter.GaussianBlur(16)))
    img = Image.alpha_composite(img, led)
    d = ImageDraw.Draw(img)
    # emblem on the left
    cx, cy, r = 280, 585, 95
    pts = [(cx + r * math.cos(math.radians(60 * i + 30)), cy + r * math.sin(math.radians(60 * i + 30))) for i in range(6)]
    if style() == "tech":  # chamfered badge instead of a hexagon
        pts = chamfer_points((cx - 85, cy - 85, cx + 85, cy + 85), 40)
    if system:  # filled badge with a lightning bolt = the system drive
        d.polygon(pts, fill=A + (255,))
        d.polygon([(cx + 10, cy - 62), (cx - 38, cy + 8), (cx - 2, cy + 8), (cx - 14, cy + 62), (cx + 38, cy - 10),
                   (cx + 2, cy - 10)], fill=(12, 12, 14, 255))
    else:
        d.polygon(pts, outline=A + (255,), width=18)
    return img


FILE_TYPES = {  # label -> glyph kind
    "JPG": "image", "PNG": "image", "GIF": "image", "WEBP": "image",
    "ZIP": "archive", "RAR": "archive", "7Z": "archive",
    "PDF": "doc", "TXT": "doc", "MP4": "video", "MKV": "video", "MP3": "audio",
}


def file_icon(label, kind, A):
    from PIL import ImageFont
    img = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    glow = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    ImageDraw.Draw(glow).rounded_rectangle([230, 160, 794, 900], radius=60, fill=A + (110,))
    img = Image.alpha_composite(img, glow.filter(ImageFilter.GaussianBlur(60)))
    # page with folded corner
    page = Image.new("L", (N, N), 0)
    if style() == "tech":
        ImageDraw.Draw(page).polygon(chamfer_points((200, 90, 824, 934), 70), fill=255)
    else:
        ImageDraw.Draw(page).rounded_rectangle([200, 90, 824, 934], radius=56, fill=255)
    ImageDraw.Draw(page).polygon([(640, 80), (840, 80), (840, 280)], fill=0)
    img.paste(vgrad(N, N, (44, 44, 52), (14, 14, 17)), (0, 0), page)
    d = ImageDraw.Draw(img)
    d.polygon([(640, 90), (640, 230), (780, 230)], fill=(70, 70, 80, 255))
    d.line([(640, 90), (824, 274)], fill=A + (255,), width=10)
    # glyph
    cx, cy = 512, 430
    g = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    gd = ImageDraw.Draw(g)
    if kind == "image":
        gd.rounded_rectangle([cx - 150, cy - 110, cx + 150, cy + 110], radius=20, outline=A + (255,), width=24)
        gd.polygon([(cx - 120, cy + 85), (cx - 35, cy - 15), (cx + 25, cy + 45), (cx + 65, cy + 5), (cx + 125, cy + 85)],
                   fill=A + (255,))
        gd.ellipse([cx + 45, cy - 80, cx + 100, cy - 25], fill=A + (255,))
    elif kind == "archive":
        for i in range(7):
            y = cy - 150 + i * 42
            x0 = cx - 34 if i % 2 == 0 else cx
            gd.rectangle([x0, y, x0 + 34, y + 30], fill=A + (255,))
        gd.rounded_rectangle([cx - 50, cy + 150, cx + 50, cy + 230], radius=14, outline=A + (255,), width=18)
    elif kind == "doc":
        for i, w in enumerate((300, 300, 300, 200)):
            y = cy - 120 + i * 70
            gd.rounded_rectangle([cx - 150, y, cx - 150 + w, y + 26], radius=13, fill=A + (255,))
    elif kind == "video":
        gd.rounded_rectangle([cx - 150, cy - 110, cx + 150, cy + 110], radius=20, outline=A + (255,), width=24)
        gd.polygon([(cx - 45, cy - 60), (cx - 45, cy + 60), (cx + 60, cy)], fill=A + (255,))
    elif kind == "audio":
        gd.line([(cx - 50, cy + 80), (cx - 50, cy - 110), (cx + 100, cy - 140), (cx + 100, cy + 50)], fill=A + (255,),
                width=26, joint="curve")
        gd.ellipse([cx - 135, cy + 40, cx - 35, cy + 125], fill=A + (255,))
        gd.ellipse([cx + 15, cy + 10, cx + 115, cy + 95], fill=A + (255,))
    img = Image.alpha_composite(img, g.filter(ImageFilter.GaussianBlur(12)))
    img = Image.alpha_composite(img, g)
    # label pill
    d = ImageDraw.Draw(img)
    if style() == "tech":  # slanted label plate
        d.polygon([(280, 700), (774, 700), (744, 860), (250, 860)], fill=A + (255,))
    else:
        d.rounded_rectangle([250, 700, 774, 860], radius=40, fill=A + (255,))
    try:
        font = ImageFont.truetype("C:/Windows/Fonts/segoeuib.ttf", 120 if len(label) <= 3 else 100)
    except OSError:
        font = ImageFont.load_default()
    tb = d.textbbox((0, 0), label, font=font)
    d.text((512 - (tb[2] - tb[0]) / 2 - tb[0], 780 - (tb[3] - tb[1]) / 2 - tb[1]), label, font=font, fill=(10, 10, 12, 255))
    return img


SYSTEM = ["computer", "network", "quickaccess", "recycle_empty", "recycle_full", "user", "libraries", "onedrive",
          "file_generic"]


def system_icon(name, A):
    """Dark glass tile with a neon glyph, matching the drive icons."""
    if name == "file_generic":
        return file_icon("FILE", "doc", A)
    img = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    glow = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    ImageDraw.Draw(glow).rounded_rectangle([170, 200, 854, 900], radius=150, fill=A + (120,))
    img = Image.alpha_composite(img, glow.filter(ImageFilter.GaussianBlur(70)))
    tile = mask_round([130, 130, 894, 894], 170)
    img.paste(vgrad(N, N, (46, 46, 54), (12, 12, 15)), (0, 0), tile)
    rim = Image.new("L", (N, N), 0)
    shape_outline(ImageDraw.Draw(rim), [130, 130, 894, 894], 170, 255, 10)
    if style() == "tech":  # circuit traces in the tile corners
        rd = ImageDraw.Draw(rim)
        rd.line([(170, 760), (250, 760), (300, 810), (420, 810)], fill=150, width=8)
        rd.ellipse([408, 798, 432, 822], fill=170)
        rd.line([(854, 260), (774, 260), (724, 210), (610, 210)], fill=150, width=8)
        rd.ellipse([598, 198, 622, 222], fill=170)
    img.paste(Image.new("RGBA", (N, N), tuple(int(c * 0.8) for c in A) + (255,)), (0, 0), rim)
    g = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    d = ImageDraw.Draw(g)
    c = A + (255,)
    cx, cy = 512, 512
    if name == "computer":
        d.rounded_rectangle([cx - 230, cy - 190, cx + 230, cy + 110], radius=24, outline=c, width=30)
        d.line([(cx, cy + 110), (cx, cy + 180)], fill=c, width=30)
        d.line([(cx - 120, cy + 195), (cx + 120, cy + 195)], fill=c, width=30)
        r = 60
        pts = [(cx + r * math.cos(math.radians(60 * i + 30)), cy - 40 + r * math.sin(math.radians(60 * i + 30))) for i in range(6)]
        d.polygon(pts, outline=c, width=18)
    elif name == "network":
        d.ellipse([cx - 210, cy - 210, cx + 210, cy + 210], outline=c, width=28)
        d.ellipse([cx - 95, cy - 210, cx + 95, cy + 210], outline=c, width=22)
        d.line([(cx - 210, cy), (cx + 210, cy)], fill=c, width=22)
        d.line([(cx - 180, cy - 105), (cx + 180, cy - 105)], fill=c, width=18)
        d.line([(cx - 180, cy + 105), (cx + 180, cy + 105)], fill=c, width=18)
    elif name == "quickaccess":
        pts = []
        for i in range(10):
            r = 230 if i % 2 == 0 else 100
            a = math.radians(-90 + i * 36)
            pts.append((cx + r * math.cos(a), cy + 15 + r * math.sin(a)))
        d.polygon(pts, fill=c)
    elif name in ("recycle_empty", "recycle_full"):
        d.line([(cx - 190, cy - 170), (cx + 190, cy - 170)], fill=c, width=30)
        d.rounded_rectangle([cx - 60, cy - 225, cx + 60, cy - 170], radius=14, outline=c, width=22)
        d.polygon([(cx - 160, cy - 130), (cx + 160, cy - 130), (cx + 125, cy + 230), (cx - 125, cy + 230)], outline=c, width=28)
        for x in (-60, 0, 60):
            d.line([(cx + x, cy - 80), (cx + x * 0.85, cy + 180)], fill=c, width=20)
        if name == "recycle_full":
            d.rounded_rectangle([cx - 140, cy - 260, cx + 40, cy - 200], radius=12, fill=(235, 235, 240, 255))
            d.rounded_rectangle([cx - 10, cy - 290, cx + 150, cy - 230], radius=12, fill=(200, 200, 208, 255))
    elif name == "user":
        d.ellipse([cx - 95, cy - 220, cx + 95, cy - 30], outline=c, width=28)
        d.pieslice([cx - 210, cy + 10, cx + 210, cy + 420], 180, 360, outline=c, width=28)
        d.line([(cx - 210, cy + 215), (cx + 210, cy + 215)], fill=c, width=28)
    elif name == "libraries":
        for i, (h, tilt) in enumerate(((330, 0), (300, 0), (340, 0), (300, 14))):
            x = cx - 200 + i * 105
            d.rounded_rectangle([x, cy + 190 - h, x + 80, cy + 190], radius=12, outline=c, width=22)
        d.line([(cx - 230, cy + 215), (cx + 230, cy + 215)], fill=c, width=26)
    elif name == "onedrive":
        d.ellipse([cx - 230, cy - 40, cx - 30, cy + 150], fill=c)
        d.ellipse([cx - 130, cy - 170, cx + 130, cy + 90], fill=c)
        d.ellipse([cx + 20, cy - 70, cx + 240, cy + 150], fill=c)
        d.rectangle([cx - 130, cy + 40, cx + 130, cy + 150], fill=c)
    img = Image.alpha_composite(img, g.filter(ImageFilter.GaussianBlur(16)))
    return Image.alpha_composite(img, g)


def save_ico(img, path):
    img = gloss(img)
    imgs = [img.resize((s, s), Image.LANCZOS) for s in SIZES]
    imgs[-1].save(path, format="ICO", sizes=[(s, s) for s in SIZES], append_images=imgs[:-1])


NAMES = ["desktop", "documents", "downloads", "music", "pictures", "videos", "objects3d"]


def main():
    if os.environ.get("SYS_ONLY") == "1":
        sprev = Image.new("RGBA", (len(SYSTEM) * 110 + 20, len(COLORS) * 110 + 20), (24, 24, 28, 255))
        for row, (cname, A) in enumerate(COLORS.items()):
            set_style(cname)
            out = os.path.join(DIST, "themes", cname, "icons")
            os.makedirs(out, exist_ok=True)
            for col, n in enumerate(SYSTEM):
                im = system_icon(n, A)
                save_ico(im, os.path.join(out, n + ".ico"))
                sprev.alpha_composite(gloss(im).resize((96, 96), Image.LANCZOS), (20 + col * 110, 20 + row * 110))
            print("system icons", cname)
        sprev.save(os.path.join(DIST, "system_preview.png"))
        return
    files_only = os.environ.get("FILES_ONLY") == "1"
    fprev = Image.new("RGBA", (len(FILE_TYPES) * 110 + 20, len(COLORS) * 110 + 20), (24, 24, 28, 255))
    for row, (cname, A) in enumerate(COLORS.items()):
        set_style(cname)
        out = os.path.join(DIST, "themes", cname, "icons")
        os.makedirs(out, exist_ok=True)
        for col, (label, kind) in enumerate(FILE_TYPES.items()):
            im = file_icon(label, kind, A)
            save_ico(im, os.path.join(out, "file_" + label.lower() + ".ico"))
            fprev.alpha_composite(gloss(im).resize((96, 96), Image.LANCZOS), (20 + col * 110, 20 + row * 110))
        print("file icons", cname)
    fprev.save(os.path.join(DIST, "files_preview.png"))
    if files_only:
        return
    cols = len(NAMES) + 2
    preview = Image.new("RGBA", (cols * 120 + 20, len(COLORS) * 120 + 20), (24, 24, 28, 255))
    for row, (cname, A) in enumerate(COLORS.items()):
        set_style(cname)
        out = os.path.join(DIST, "themes", cname, "icons")
        os.makedirs(out, exist_ok=True)
        imgs = [(n, special(n, A)) for n in NAMES] + [("drive", drive(A)), ("drive_system", drive(A, True))]
        for col, (n, im) in enumerate(imgs):
            save_ico(im, os.path.join(out, n + ".ico"))
            preview.alpha_composite(gloss(im).resize((100, 100), Image.LANCZOS), (20 + col * 120, 20 + row * 120))
        print("icons", cname)
    preview.save(os.path.join(DIST, "icons_preview.png"))


if __name__ == "__main__":
    main()
