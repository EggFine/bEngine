"""Draws street plans from the text files `bEngineStreetTests --map <dir>` writes.

Usage: python Tools/StreetPlan.py <dir> [--font <ttf>] [--scale <px per metre>]

For each <name>.txt writes <name>.png: blocks by land use, streets by kind,
every plot outlined with its street front, and the ground floor of each
generated building turned onto its plot, with street doors marked. North is
up. Needs Pillow.
"""
import argparse
import os
import sys

from PIL import Image, ImageDraw, ImageFont

UNIT = 1 << 14  # Fixed point length of a world plot's direction vector.
MARGIN = 60
FONTS = [
    "C:/Windows/Fonts/msyh.ttc", "C:/Windows/Fonts/simhei.ttf",
    "/System/Library/Fonts/PingFang.ttc",
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
]
USES = {"residential": (240, 236, 224), "commercial": (240, 226, 226), "mixed": (240, 232, 220),
        "industrial": (228, 228, 236), "public": (226, 236, 240), "green": (214, 234, 206)}
STREETS = {"arterial": (150, 150, 150), "local": (180, 180, 180), "alley": (205, 205, 205)}
PLOTS = {"walk_up": (60, 110, 200), "self_built": (40, 150, 80), "shophouse": (210, 120, 40), "tower": (150, 70, 170)}
ROOMS = {"stair": (205, 205, 205), "living": (246, 214, 160), "bedroom": (176, 206, 238), "kitchen": (240, 170, 160),
         "bath": (168, 222, 214), "hall": (236, 232, 214), "dining": (250, 236, 190), "shop": (214, 196, 236),
         "storage": (214, 214, 200), "arcade": (215, 215, 228),
         "courtyard": (196, 226, 184), "yard": (222, 236, 210),
         "lobby": (226, 226, 240), "lift": (180, 180, 200)}
NAMES = {"walk_up": ("居民楼", "walk-up"), "self_built": ("自建房", "town house"), "shophouse": ("骑楼", "shophouse"), "tower": ("小区高层", "tower"),
         "other": ("其他类型（未生成）", "other, not built")}


def load_font(path, size):
    for p in ([path] if path else []) + FONTS:
        if p and os.path.exists(p):
            return ImageFont.truetype(p, size), True
    return ImageFont.load_default(), False


def parse(path):
    data = {"streets": [], "blocks": [], "plots": []}
    plot = None
    with open(path, encoding="utf-8") as f:
        for line in f:
            t = line.split()
            if not t:
                continue
            k, v = t[0], t[1:]
            if k == "window":
                data["window"] = list(map(int, v))
            elif k == "street":
                data["streets"].append((list(map(int, v[:4])), v[4], int(v[5])))
            elif k == "block":
                data["blocks"].append((v[0], list(map(int, v[1:]))))
            elif k == "plot":
                plot = {"geo": list(map(int, v[:7])), "type": v[7], "built": v[8] == "1",
                        "rooms": [], "walls": [], "doors": [], "balconies": [], "storeys": 0}
                data["plots"].append(plot)
            elif k == "room":
                plot["rooms"].append((v[0], list(map(int, v[1:]))))
            elif k == "wall":
                plot["walls"].append(list(map(int, v)))
            elif k == "door":
                plot["doors"].append(list(map(int, v)))
            elif k == "balcony":
                plot["balconies"].append(list(map(int, v)))
            elif k == "storeys":
                plot["storeys"] = int(v[0])
    return data


def frame(geo):
    """Plot millimetres to world decimetres: x along the front, y inwards."""
    gx, gz, dx, dz, width, depth, _ = geo
    ux, uz = dx / UNIT, dz / UNIT
    nx, nz = -uz, ux  # Inwards.
    ox = gx - ux * width / 2 - nx * depth / 2
    oz = gz - uz * width / 2 - nz * depth / 2
    return lambda x, y: (ox + ux * x / 100 + nx * y / 100, oz + uz * x / 100 + nz * y / 100)


def draw(data, out, font, small, cjk, scale):
    x0, z0, x1, z1 = data["window"]
    px = scale / 10  # Pixels per decimetre.
    w, h = int((x1 - x0) * px) + 2 * MARGIN, int((z1 - z0) * px) + 2 * MARGIN + 70
    img = Image.new("RGB", (w, h), (250, 250, 248))
    g = ImageDraw.Draw(img, "RGBA")

    def p(x, z):
        return (MARGIN + (x - x0) * px, 70 + MARGIN + (z1 - z) * px)

    for use, c in data["blocks"]:
        g.polygon([p(c[i], c[i + 1]) for i in range(0, 8, 2)], fill=USES.get(use, (240, 240, 240)))
    for (ax, az, bx, bz), kind, width in sorted(data["streets"], key=lambda s: -s[2]):
        g.line([p(ax, az), p(bx, bz)], fill=STREETS.get(kind, (190, 190, 190)), width=max(2, int(width * px)))
    for plot in data["plots"]:
        geo = plot["geo"]
        to = frame(geo)
        width, depth, frontage = geo[4] * 100, geo[5] * 100, geo[6]
        corners = [to(0, 0), to(width, 0), to(width, depth), to(0, depth)]
        colour = PLOTS.get(plot["type"], (120, 120, 120))
        g.polygon([p(*c) for c in corners], outline=colour + (255,), fill=colour + (28,))
        # Street sides drawn heavy: front, right, back, left.
        for bit, (a, b) in zip((1, 2, 4, 8), ((0, 1), (1, 2), (2, 3), (3, 0))):
            if frontage & bit:
                g.line([p(*corners[a]), p(*corners[b])], fill=colour + (255,), width=3)
        for x0_, y0_, x1_, y1_ in plot["balconies"]:
            g.polygon([p(*to(x0_, y0_)), p(*to(x1_, y0_)), p(*to(x1_, y1_)), p(*to(x0_, y1_))], fill=(200, 230, 190), outline=(90, 130, 80))
        for kind, (rx0, ry0, rx1, ry1) in plot["rooms"]:
            g.polygon([p(*to(rx0, ry0)), p(*to(rx1, ry0)), p(*to(rx1, ry1)), p(*to(rx0, ry1))], fill=ROOMS.get(kind, (255, 255, 255)))
        for wx0, wy0, wx1, wy1, bearing, *rest in plot["walls"]:
            if len(rest) > 1 and rest[1]:  # A garden wall.
                g.line([p(*to(wx0, wy0)), p(*to(wx1, wy1))], fill=(120, 150, 90), width=1)
                continue
            if rest and rest[0] and not bearing:  # Open ground between two yards.
                continue
            if rest and rest[0]:  # An arcade's open front: columns at its ends.
                for cx, cy in ((wx0, wy0), (wx1, wy1)):
                    g.ellipse([p(*to(cx, cy))[0] - 2, p(*to(cx, cy))[1] - 2, p(*to(cx, cy))[0] + 2, p(*to(cx, cy))[1] + 2],
                              fill=(20, 20, 20))
                continue
            g.line([p(*to(wx0, wy0)), p(*to(wx1, wy1))], fill=(20, 20, 20) if bearing else (120, 120, 120),
                   width=2 if bearing else 1)
        for dx0, dy0, dx1, dy1, street in plot["doors"]:
            a, b = p(*to(dx0, dy0)), p(*to(dx1, dy1))
            g.line([a, b], fill=(220, 40, 40) if street else (255, 255, 255), width=4 if street else 2)
        if plot["storeys"]:
            c = to(width / 2, depth / 2)
            g.text(p(*c), str(plot["storeys"]), fill=(0, 0, 0), font=small, anchor="mm")

    # Title, legend and scale bar.
    title = os.path.splitext(os.path.basename(out))[0]
    g.text((MARGIN, 14), f"{title}  {(x1 - x0) / 10:.0f} m" + ("  北在上，数字是层数" if cjk else "  north up, numbers are storeys"),
           fill=(0, 0, 0), font=font)
    x = MARGIN
    for key, colour in list(PLOTS.items()) + [("other", (120, 120, 120))]:
        g.rectangle([x, 48, x + 22, 62], outline=colour, width=3)
        label = NAMES[key][0 if cjk else 1]
        g.text((x + 28, 55), label, fill=(0, 0, 0), font=small, anchor="lm")
        x += 50 + int(g.textlength(label, font=small))
    g.line([(x, 55), (x + 24, 55)], fill=(220, 40, 40), width=4)
    label = "临街的门" if cjk else "street door"
    g.text((x + 30, 55), label, fill=(0, 0, 0), font=small, anchor="lm")
    x += 50 + int(g.textlength(label, font=small))
    bar = 50 * 10 * px
    g.line([(x, 55), (x + bar, 55)], fill=(0, 0, 0), width=3)
    g.text((x + bar / 2, 42), "50 m", fill=(0, 0, 0), font=small, anchor="mm")
    img.save(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dir")
    ap.add_argument("--font")
    ap.add_argument("--scale", type=float, default=6.0)
    args = ap.parse_args()
    font, cjk = load_font(args.font, 22)
    small, _ = load_font(args.font, 13)
    drawn = 0
    for name in sorted(os.listdir(args.dir)):
        if name.endswith(".txt"):
            draw(parse(os.path.join(args.dir, name)), os.path.join(args.dir, name[:-4] + ".png"), font, small, cjk, args.scale)
            drawn += 1
    if not drawn:
        print("No street files found", file=sys.stderr)
        return 1
    print(f"Drew {drawn} street plans into {args.dir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
