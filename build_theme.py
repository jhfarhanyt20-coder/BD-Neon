"""Builds the 'Neon Black' gaming theme in several accent colours.

Output: dist/themes/<Color>/{wallpaper.png, cursors/*, NeonBlack-<Color>.theme, Lively.zip}
        dist/app.ico
The .theme files use absolute paths under INSTALL (where the files are copied to).
"""
import math
import os
import shutil
import struct
import zipfile

from PIL import Image, ImageChops, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
DIST = os.path.join(HERE, "dist")
INSTALL = os.path.join(os.environ["LOCALAPPDATA"], "Microsoft", "Windows", "Themes", "NeonBlack")
LIVELY_TEMPLATE = os.path.join(HERE, "assets", "lively", "index.html")

COLORS = {  # order = colour index used by the app and the hook
    "Red": (255, 40, 60),
    "Blue": (40, 120, 255),
    "Purple": (160, 70, 255),
    "Green": (30, 225, 110),
    "Cyan": (0, 215, 230),
    "GreenTech": (118, 185, 0),
}
STYLES = {"GreenTech": "tech"}  # design family; everything else is "neon"
BLACK = (8, 8, 10)
WHITE = (240, 240, 245)
SS = 4  # supersampling for smooth edges


# ---------------------------------------------------------------- wallpaper
def hex_points(cx, cy, r):
    return [(cx + r * math.cos(math.radians(60 * i + 30)),
             cy + r * math.sin(math.radians(60 * i + 30))) for i in range(6)]


def wallpaper(path, accent, w=1920, h=1080):
    dim = tuple(c // 2 for c in accent)
    img = Image.new("RGB", (w, h), (0, 0, 0))
    d = ImageDraw.Draw(img)
    r = 34
    dx, dy = r * math.sqrt(3), r * 1.5
    row, y = 0, -r
    while y < h + r:
        x = -r + (dx / 2 if row % 2 else 0)
        while x < w + r:
            fade = min(1.0, max(0.0, (x / w) * 1.3 - 0.15))
            c = int(10 + 22 * fade)
            d.polygon(hex_points(x, y, r - 2), outline=(c, c, c + 2))
            x += dx
        y += dy
        row += 1

    a, b = (int(w * 0.58), h + 40), (int(w * 0.92), -40)
    glow = Image.new("RGB", (w, h), (0, 0, 0))
    ImageDraw.Draw(glow).line([a, b], fill=accent, width=18)
    glow = glow.filter(ImageFilter.GaussianBlur(38)).point(lambda v: min(255, int(v * 2.2)))
    img = ImageChops.add(img, glow)
    d = ImageDraw.Draw(img)
    d.line([a, b], fill=accent, width=3)
    d.line([(a[0] + int(w * 0.03), a[1]), (b[0] + int(w * 0.03), b[1])], fill=dim, width=1)

    m, L = 36, 70
    for (cx, cy, sx, sy) in [(m, m, 1, 1), (w - m, m, -1, 1), (m, h - m, 1, -1), (w - m, h - m, -1, -1)]:
        d.line([(cx, cy), (cx + sx * L, cy)], fill=(70, 70, 75), width=2)
        d.line([(cx, cy), (cx, cy + sy * L)], fill=(70, 70, 75), width=2)
    d.rectangle([w - m - 10, m + 86, w - m - 4, m + 92], fill=accent)
    img.save(path)


def wallpaper_tech(path, accent, w=1920, h=1080):
    """Green Tech: dark green-black, circuit traces, glowing angular chevrons, stepped light line."""
    import random
    rnd = random.Random(7)
    A = accent
    dimA = tuple(int(c * 0.20) for c in A)
    midA = tuple(int(c * 0.45) for c in A)
    img = Image.new("RGB", (w, h), (0, 0, 0))
    bg = Image.new("RGB", (1, h))
    for y in range(h):  # vertical gradient with a slight green tint
        t = y / h
        bg.putpixel((0, y), (int(4 + 4 * (1 - t)), int(8 + 6 * (1 - t)), int(4 + 3 * (1 - t))))
    img.paste(bg.resize((w, h)))
    d = ImageDraw.Draw(img)

    # circuit traces: orthogonal runs with 45-degree bends and pads, denser toward the right
    for _ in range(170):
        x = rnd.randint(0, w)
        y = rnd.randint(0, h)
        if rnd.random() > 0.35 + 0.6 * (x / w):
            continue
        pts = [(x, y)]
        for _ in range(rnd.randint(2, 4)):
            lx, ly = pts[-1]
            seg = rnd.randint(40, 180)
            kind = rnd.choice(("h", "v", "d"))
            if kind == "h":
                pts.append((lx + rnd.choice((-1, 1)) * seg, ly))
            elif kind == "v":
                pts.append((lx, ly + rnd.choice((-1, 1)) * seg))
            else:
                s = rnd.choice((-1, 1))
                pts.append((lx + seg * 0.6, ly + s * seg * 0.6))
        col = midA if rnd.random() < 0.18 else dimA
        d.line(pts, fill=col, width=2)
        for px, py in (pts[0], pts[-1]):
            d.ellipse([px - 4, py - 4, px + 4, py + 4], outline=col, width=2)

    # glowing angular chevrons on the right
    glow = Image.new("RGB", (w, h), (0, 0, 0))
    g = ImageDraw.Draw(glow)
    shapes = []
    for k, (x0, wd) in enumerate(((1180, 120), (1360, 90), (1510, 60))):
        cy = int(h * 0.48)
        hh = int(h * (0.34 - k * 0.05))
        shapes.append([(x0, cy - hh), (x0 + wd, cy - hh), (x0 + wd + hh * 0.55, cy), (x0 + wd, cy + hh),
                       (x0, cy + hh), (x0 + hh * 0.55, cy)])
    for s in shapes:
        g.polygon(s, fill=A)
    glow = glow.filter(ImageFilter.GaussianBlur(46)).point(lambda v: int(v * 0.55))
    img = ImageChops.add(img, glow)
    d = ImageDraw.Draw(img)
    for k, s in enumerate(shapes):  # dark faces with bright accent edges
        d.polygon(s, fill=(6 + 2 * k, 12 + 4 * k, 6))
        d.line(s + [s[0]], fill=A if k == 0 else midA, width=3 if k == 0 else 2)

    # stepped light line from bottom-left toward the chevrons
    step = [(0, int(h * 0.86)), (int(w * 0.30), int(h * 0.86)), (int(w * 0.38), int(h * 0.74)),
            (int(w * 0.55), int(h * 0.74)), (int(w * 0.60), int(h * 0.66))]
    sg = Image.new("RGB", (w, h), (0, 0, 0))
    ImageDraw.Draw(sg).line(step, fill=A, width=10)
    img = ImageChops.add(img, sg.filter(ImageFilter.GaussianBlur(18)).point(lambda v: int(v * 1.6)))
    d = ImageDraw.Draw(img)
    d.line(step, fill=A, width=3)
    d.ellipse([step[-1][0] - 7, step[-1][1] - 7, step[-1][0] + 7, step[-1][1] + 7], fill=A)

    # chamfered HUD corners
    m, L, c = 34, 90, 16
    grey = (60, 72, 60)
    for (cx, cy, sx, sy) in [(m, m, 1, 1), (w - m, m, -1, 1), (m, h - m, 1, -1), (w - m, h - m, -1, -1)]:
        d.line([(cx + sx * L, cy), (cx + sx * c, cy), (cx, cy + sy * c), (cx, cy + sy * L)], fill=grey, width=2)
    for i in range(5):  # small status ticks, top right
        d.rectangle([w - m - 14 - i * 14, m + 26, w - m - 6 - i * 14, m + 30], fill=A if i < 3 else dimA)
    img.save(path)


# ---------------------------------------------------------------- cursor files
def dib_image(im):
    w, h = im.size
    hdr = struct.pack("<IiiHHIIiiII", 40, w, h * 2, 1, 32, 0, 0, 0, 0, 0, 0)
    px = im.load()
    xor = bytearray()
    for y in range(h - 1, -1, -1):
        for x in range(w):
            r, g, b, a = px[x, y]
            xor += bytes((b, g, r, a))
    row_bytes = ((w + 31) // 32) * 4
    andm = bytearray()
    for y in range(h - 1, -1, -1):
        row = bytearray(row_bytes)
        for x in range(w):
            if px[x, y][3] == 0:
                row[x // 8] |= 0x80 >> (x % 8)
        andm += row
    return hdr + bytes(xor) + bytes(andm)


def cur_bytes(images, hotspot):
    n = len(images)
    out = struct.pack("<HHH", 0, 2, n)
    offset = 6 + 16 * n
    blobs = []
    for im in images:
        s = im.size[0]
        hx, hy = round(hotspot[0] * s / 32), round(hotspot[1] * s / 32)
        blob = dib_image(im)
        out += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, hx, hy, len(blob), offset)
        offset += len(blob)
        blobs.append(blob)
    return out + b"".join(blobs)


def ani_bytes(frames, hotspot, rate_jiffies):
    def chunk(tag, data):
        return tag + struct.pack("<I", len(data)) + data + (b"\0" if len(data) % 2 else b"")

    n = len(frames)
    anih = struct.pack("<9I", 36, n, n, 0, 0, 0, 0, rate_jiffies, 1)
    fram = b"fram" + b"".join(chunk(b"icon", cur_bytes(f, hotspot)) for f in frames)
    body = b"ACON" + chunk(b"anih", anih) + chunk(b"LIST", fram)
    return b"RIFF" + struct.pack("<I", len(body)) + body


def render(fn, sizes=(32, 48)):
    out = []
    for s in sizes:
        big = s * SS
        im = Image.new("RGBA", (big, big), (0, 0, 0, 0))
        fn(ImageDraw.Draw(im), big / 32)
        out.append(im.resize((s, s), Image.LANCZOS))
    return out


def P(pts, k):
    return [(x * k, y * k) for x, y in pts]


ARROW = [(2, 1), (2, 24), (8, 18.5), (12, 28), (16, 26.3), (12, 17), (20, 17)]
ARROW_IN = [(3.6, 4.9), (3.6, 20.2), (8.4, 15.6), (12.8, 25.4), (14.1, 24.8), (9.9, 15.3), (16.3, 15.3)]
# Green Tech: sharper arrow with a cut tail
ARROW_T = [(2, 1), (2, 22), (7, 18), (11, 28), (16, 26), (12, 17), (19, 16)]
ARROW_T_IN = [(3.6, 4.9), (3.6, 18.6), (7.8, 15.4), (11.9, 25.6), (13.9, 24.9), (9.8, 15.4), (15.0, 14.9)]

# Busy cursor: a spinning ring with the seconds counted inside (1, 2, 3 ... BUSY_SECONDS, then it starts again).
# 4 frames per second, each frame 15 jiffies (1/60 s) = 0.25 s, the ring turns once per second.
BUSY_FPS = 4
BUSY_RATE = 60 // BUSY_FPS
BUSY_SECONDS = 60


def busy_frames(A, tech=False):
    from PIL import ImageFont
    try:
        fonts = {n: ImageFont.truetype("C:/Windows/Fonts/segoeuib.ttf", n * SS) for n in (13, 11)}
    except OSError:
        fonts = None
    frames = []
    for sec in range(1, BUSY_SECONDS + 1):
        label = str(sec)
        for q in range(BUSY_FPS):
            big = 32 * SS
            im = Image.new("RGBA", (big, big), (0, 0, 0, 0))
            d = ImageDraw.Draw(im)
            k = SS
            c, r, w = 16, 14, 3
            box = [(c - r) * k, (c - r) * k, (c + r) * k, (c + r) * k]
            # dark disc so the number is readable on any background
            d.ellipse([(c - r - 1) * k, (c - r - 1) * k, (c + r + 1) * k, (c + r + 1) * k], fill=(8, 8, 10, 235))
            start = q * 360 / BUSY_FPS - 90
            if tech:  # octagon track with a lit segment
                pts = [(c + r * math.cos(math.radians(22.5 + 45 * i)), c + r * math.sin(math.radians(22.5 + 45 * i)))
                       for i in range(8)]
                d.line(P(pts + [pts[0]], k), fill=(50, 58, 50, 255), width=int(w * k))
                lit = int(((start + 90) % 360) / 45)
                for j in range(3):
                    a0, a1 = pts[(lit + j) % 8], pts[(lit + j + 1) % 8]
                    d.line(P([a0, a1], k), fill=A if j else tuple(int(v * 0.6) for v in A), width=int(w * k))
            else:
                d.ellipse(box, outline=(60, 60, 65, 255), width=int(w * k))
                d.arc(box, start, start + 110, fill=A, width=int(w * k))
            font = fonts[13 if len(label) == 1 else 11] if fonts else None
            if font:
                tb = d.textbbox((0, 0), label, font=font)
                d.text((c * k - (tb[2] - tb[0]) / 2 - tb[0], c * k - (tb[3] - tb[1]) / 2 - tb[1]), label,
                       font=font, fill=WHITE)
            frames.append([im.resize((32, 32), Image.LANCZOS)])
    return frames


def shapes(A, tech=False):
    """Return {name: (draw_fn, hotspot)} for accent colour A."""
    def arrow(d, k, fill=BLACK):
        d.polygon(P(ARROW_T if tech else ARROW, k), fill=A)
        d.polygon(P(ARROW_T_IN if tech else ARROW_IN, k), fill=fill)
        if tech and fill == BLACK:  # speed stripe
            d.polygon(P([(5, 9), (7, 9), (7, 17), (5, 19)], k), fill=A)

    def link(d, k):
        arrow(d, k, fill=A)
        d.polygon(P(ARROW_T if tech else ARROW, k), outline=WHITE, width=max(1, int(k)))

    def help_(d, k):
        arrow(d, k)
        d.ellipse([19 * k, 18 * k, 31 * k, 30 * k], fill=A)
        d.text((22.6 * k, 18.6 * k), "?", fill=BLACK, font_size=int(10 * k))

    def cross(d, k):
        c, g, L = 16, 3, 9
        for (x1, y1, x2, y2) in [(c, c - g - L, c, c - g), (c, c + g, c, c + g + L),
                                 (c - g - L, c, c - g, c), (c + g, c, c + g + L, c)]:
            d.line([(x1 * k, y1 * k), (x2 * k, y2 * k)], fill=BLACK, width=int(4 * k))
            d.line([(x1 * k, y1 * k), (x2 * k, y2 * k)], fill=A, width=int(2 * k))
        d.ellipse([(c - 1.2) * k, (c - 1.2) * k, (c + 1.2) * k, (c + 1.2) * k], fill=A)

    def text(d, k):
        for col, w in ((BLACK, 4), (A, 2)):
            d.line([(16 * k, 5 * k), (16 * k, 27 * k)], fill=col, width=int(w * k))
            d.line([(11 * k, 5 * k), (21 * k, 5 * k)], fill=col, width=int(w * k))
            d.line([(11 * k, 27 * k), (21 * k, 27 * k)], fill=col, width=int(w * k))

    def no(d, k):
        d.ellipse([5 * k, 5 * k, 27 * k, 27 * k], outline=BLACK, width=int(6 * k))
        d.ellipse([6 * k, 6 * k, 26 * k, 26 * k], outline=A, width=int(3 * k))
        d.line([(9 * k, 23 * k), (23 * k, 9 * k)], fill=A, width=int(3 * k))

    def double(angle):
        def fn(d, k):
            a = math.radians(angle)
            ux, uy = math.cos(a), math.sin(a)
            px_, py_ = -uy, ux
            c = 16
            for col, w in ((BLACK, 5), (A, 2.4)):
                d.line([((c - 9 * ux) * k, (c - 9 * uy) * k), ((c + 9 * ux) * k, (c + 9 * uy) * k)],
                       fill=col, width=int(w * k))
            for s in (1, -1):
                tip = (c + s * 13 * ux, c + s * 13 * uy)
                b1 = (c + s * 7 * ux + 5 * px_, c + s * 7 * uy + 5 * py_)
                b2 = (c + s * 7 * ux - 5 * px_, c + s * 7 * uy - 5 * py_)
                d.polygon(P([tip, b1, b2], k), fill=A, outline=BLACK)
        return fn

    def move(d, k):
        double(0)(d, k)
        double(90)(d, k)

    def up(d, k):
        d.line([(16 * k, 10 * k), (16 * k, 28 * k)], fill=BLACK, width=int(5 * k))
        d.line([(16 * k, 10 * k), (16 * k, 28 * k)], fill=A, width=int(2.4 * k))
        d.polygon(P([(16, 2), (23, 11), (9, 11)], k), fill=A, outline=BLACK)

    def pen(d, k):
        d.line([(4 * k, 28 * k), (24 * k, 8 * k)], fill=BLACK, width=int(6 * k))
        d.line([(5 * k, 27 * k), (24 * k, 8 * k)], fill=A, width=int(3 * k))
        d.polygon(P([(2, 30), (4, 25), (7, 28)], k), fill=WHITE)

    def ring(d, k, cx, cy, r, w, start):
        box = [(cx - r) * k, (cy - r) * k, (cx + r) * k, (cy + r) * k]
        d.ellipse(box, outline=(60, 60, 65, 255), width=int(w * k))
        d.arc(box, start, start + 100, fill=A, width=int(w * k))

    return {
        "arrow": (arrow, (2, 1)), "link": (link, (2, 1)), "help": (help_, (2, 1)),
        "cross": (cross, (16, 16)), "text": (text, (16, 16)), "no": (no, (16, 16)),
        "ns": (double(90), (16, 16)), "ew": (double(0), (16, 16)),
        "nwse": (double(45), (16, 16)), "nesw": (double(-45), (16, 16)),
        "move": (move, (16, 16)), "up": (up, (16, 2)), "pen": (pen, (2, 30)),
    }, arrow, ring


def cursors(folder, A, tech=False):
    os.makedirs(folder, exist_ok=True)
    table, arrow, ring = shapes(A, tech)
    for name, (fn, hs) in table.items():
        with open(os.path.join(folder, name + ".cur"), "wb") as f:
            f.write(cur_bytes(render(fn), hs))
    FR = 12
    busy = busy_frames(A, tech)
    working = [render(lambda d, k, i=i: (arrow(d, k), ring(d, k, 24, 24, 6, 2.2, i * 360 / FR)))
               for i in range(FR)]
    with open(os.path.join(folder, "busy.ani"), "wb") as f:
        f.write(ani_bytes(busy, (16, 16), BUSY_RATE))
    with open(os.path.join(folder, "working.ani"), "wb") as f:
        f.write(ani_bytes(working, (2, 1), 4))
    return table


# ---------------------------------------------------------------- theme + lively
def theme_file(path, name, A):
    base = os.path.join(INSTALL, "themes", name)
    c = os.path.join(base, "cursors")
    argb = "0XC4{:02X}{:02X}{:02X}".format(*A)
    text = f"""; BD Neon gaming theme ({name})
[Theme]
DisplayName=BD Neon {name}

[Control Panel\\Desktop]
Wallpaper={base}\\wallpaper.png
TileWallpaper=0
WallpaperStyle=10
Pattern=

[Control Panel\\Cursors]
DefaultValue=BD Neon {name}
Arrow={c}\\arrow.cur
Help={c}\\help.cur
AppStarting={c}\\working.ani
Wait={c}\\busy.ani
Crosshair={c}\\cross.cur
IBeam={c}\\text.cur
NWPen={c}\\pen.cur
No={c}\\no.cur
SizeNS={c}\\ns.cur
SizeWE={c}\\ew.cur
SizeNWSE={c}\\nwse.cur
SizeNESW={c}\\nesw.cur
SizeAll={c}\\move.cur
UpArrow={c}\\up.cur
Hand={c}\\link.cur

[VisualStyles]
Path=%SystemRoot%\\resources\\themes\\Aero\\Aero.msstyles
ColorStyle=NormalColor
Size=NormalSize
AutoColorization=0
ColorizationColor={argb}
SystemMode=Dark
AppMode=Dark

[MasterThemeSelector]
MTSM=RJSPBS

[Sounds]
SchemeName=

[Boot]
SCRNSAVE.EXE=
"""
    with open(path, "w", encoding="utf-16") as f:
        f.write(text)


def lively(zip_path, wallpaper_png, A):
    hexc = "#{:02x}{:02x}{:02x}".format(*A)
    with open(LIVELY_TEMPLATE, encoding="utf-8") as f:
        html = f.read()
    html = html.replace("#ff283c", hexc).replace("rgba(255,60,70,", "rgba({},{},{},".format(*A))
    info = ('{"AppVersion":"1.0.0.0","Title":"BD Neon %s","Desc":"Black gaming wallpaper with a '
            'slow glow and drifting embers.","Author":"","License":"","Contact":"","Type":1,'
            '"FileName":"index.html","Arguments":null,"IsAbsolutePath":false}' % name_of(A))
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("index.html", html)
        z.writestr("LivelyInfo.json", info)
        z.write(wallpaper_png, "wallpaper.png")


def name_of(A):
    return next(k for k, v in COLORS.items() if v == A)


# ---------------------------------------------------------------- app icon
def app_icon(path):
    big = 256 * SS
    im = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([8 * SS, 8 * SS, 248 * SS, 248 * SS], radius=48 * SS, fill=(10, 10, 12, 255))
    R = COLORS["Red"]
    d.polygon(hex_points(128 * SS, 128 * SS, 84 * SS), outline=R, width=14 * SS)
    d.line([(92 * SS, 196 * SS), (164 * SS, 60 * SS)], fill=R, width=16 * SS)
    im.resize((256, 256), Image.LANCZOS).save(path, sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (256, 256)])


def main():
    shutil.rmtree(DIST, ignore_errors=True)
    for name, A in COLORS.items():
        folder = os.path.join(DIST, "themes", name)
        os.makedirs(folder, exist_ok=True)
        wp = os.path.join(folder, "wallpaper.png")
        (wallpaper_tech if STYLES.get(name) == "tech" else wallpaper)(wp, A)
        table = cursors(os.path.join(folder, "cursors"), A, STYLES.get(name) == "tech")
        theme_file(os.path.join(folder, f"NeonBlack-{name}.theme"), name, A)
        lively(os.path.join(folder, "Lively.zip"), wp, A)
        # preview strip
        sheet = Image.new("RGBA", (len(table) * 56 + 8, 64), (30, 30, 34, 255))
        for i, (fn, _) in enumerate(table.values()):
            sheet.alpha_composite(render(fn, sizes=(48,))[0], (8 + i * 56, 8))
        sheet.save(os.path.join(DIST, f"preview_{name}.png"))
        print("built", name)
    app_icon(os.path.join(DIST, "app.ico"))


if __name__ == "__main__":
    main()
