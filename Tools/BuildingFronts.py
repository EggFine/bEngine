"""Draws the outsides of buildings from the text files `bEngineBuildingTests --plans <dir>` writes.

Usage: python Tools/BuildingFronts.py <dir> [--font <ttf>]

Writes <building>_fronts.png with the four sides of each building as flat
elevations, and fronts.png with all of them. Needs Pillow.
"""
import argparse
import os
import sys

from PIL import Image, ImageDraw

from BuildingPlans import load_font, pack, parse, title_of

SCALE = 0.03  # Pixels per millimetre.
MARGIN = 30
SIDES = ["前", "右", "后", "左"]
FITTINGS = {  # Fill colour and Chinese label.
    "sash": ((120, 165, 200), "窗"),
    "grille": ((90, 90, 90), "防盗网"),
    "enclosure": ((160, 205, 225), "封阳台"),
    "apron": ((225, 215, 195), "阳台栏板"),
    "canopy": ((150, 150, 150), "混凝土雨棚"),
    "awning": ((110, 180, 140), "轻雨棚"),
    "air_conditioner": ((250, 250, 250), "空调外机"),
    "drying_rack": ((200, 120, 60), "晾衣架"),
    "downpipe": ((170, 150, 200), "落水管"),
    "signboard": ((220, 90, 80), "招牌"),
    "stair_head": ((205, 195, 170), "出屋面楼梯间"),
    "water_tank": ((150, 180, 210), "水箱"),
    "solar_heater": ((60, 70, 120), "太阳能"),
}
DOOR = 2100


def fittings(path):
    out = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            t = line.split()
            if t and t[0] == "fitting":
                v = list(map(int, t[2:]))
                out.append({"type": t[1], "style": v[0], "host": v[1], "floor": v[2], "source": v[3], "household": v[4],
                            "box": v[5:9], "bottom": v[9], "top": v[10], "facing": v[11]})
    return out


def levels(path):
    with open(path, encoding="utf-8") as f:
        return [tuple(map(int, line.split()[1:])) for line in f if line.startswith("floor ")]


def outdoors(floor, room):
    return room < 0 or floor["rooms"][room]["type"] in ("courtyard", "yard")


def draw_side(b, heights, items, side, font, title):
    fx0, fy0, fx1, fy1 = b["footprint"]
    level = side in (0, 2)
    low, high = (fx0, fx1) if level else (fy0, fy1)
    low, high = low - 900, high + 900
    top = max([e + h + 900 for _, e, h in heights] + [i["top"] for i in items]) + 300
    w, h = int((high - low) * SCALE) + 2 * MARGIN, int((top + 600) * SCALE) + 2 * MARGIN
    img = Image.new("RGB", (w, h), "white")
    g = ImageDraw.Draw(img)
    flip = side in (1, 2)  # Seen from outside, the plan's axis runs right to left there.
    if side == 1:
        flip = False
    if side == 3:
        flip = True

    def x_of(v):
        return MARGIN + ((high - v) if flip else (v - low)) * SCALE

    def box(a, c, bottom, upper, **style):
        xa, xc = sorted((x_of(a), x_of(c)))
        g.rectangle([xa, h - MARGIN - (upper + 600) * SCALE, xc, h - MARGIN - (bottom + 600) * SCALE], **style)

    def deep(rect):  # How near the viewer something is.
        x0, y0, x1, y1 = rect
        return {0: -y0, 1: x1, 2: y1, 3: -x0}[side]

    walls = []
    for floor, (_, e, tall) in zip(b["floors"], heights):
        for i, wall in enumerate(floor["walls"]):
            x0, y0, x1, y1 = wall[:4]
            lo, hi = wall[5], wall[6]
            if (x0 == x1) == level or wall[8] or outdoors(floor, lo) == outdoors(floor, hi):
                continue
            faces_low = outdoors(floor, lo)
            if faces_low != (side in (0, 3)):
                continue
            a, c = (x0, x1) if level else (y0, y1)
            walls.append((deep([x0, y0, x1, y1]), a, c, e, tall, floor, i, bool(wall[9])))
    for _, a, c, e, tall, floor, i, is_open in sorted(walls, key=lambda k: k[0]):
        box(a, c, e, e + tall, fill=(205, 205, 215) if is_open else (243, 238, 226), outline=(215, 208, 192))
        for wi, offset, width, _, _, leaf, _ in floor["doors"]:
            if wi == i and not is_open:
                box(a + offset, a + offset + width, e, e + (DOOR if leaf else 2800), fill=(140, 105, 80))
    for i in sorted(items, key=lambda k: (k["host"] == 4, deep(k["box"]))):
        if i["host"] != 4 and i["facing"] != side:
            continue
        colour = FITTINGS[i["type"]][0]
        x0, y0, x1, y1 = i["box"]
        a, c = (x0, x1) if level else (y0, y1)
        if i["type"] == "grille":
            box(a, c, i["bottom"], i["top"], outline=colour, width=3 if i["style"] else 1)
            continue
        box(a, c, i["bottom"], i["top"], fill=colour, outline=(60, 60, 60))
    g.line([(0, h - MARGIN - 600 * SCALE), (w, h - MARGIN - 600 * SCALE)], fill=(80, 80, 80), width=2)
    g.text((MARGIN, 4), title, fill=(0, 0, 0), font=font)
    return img


def key(font):
    img = Image.new("RGB", (1500, 44), "white")
    g = ImageDraw.Draw(img)
    x = 10
    for colour, label in FITTINGS.values():
        g.rectangle([x, 12, x + 24, 32], fill=colour, outline=(60, 60, 60))
        g.text((x + 30, 22), label, fill=(30, 30, 30), font=font, anchor="lm")
        x += 44 + int(g.textlength(label, font=font)) + 10
    return img


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dir")
    ap.add_argument("--font")
    args = ap.parse_args()
    font, cjk = load_font(args.font, 16)
    sheets = []
    for name in sorted(os.listdir(args.dir)):
        if not name.endswith(".txt"):
            continue
        path = os.path.join(args.dir, name)
        b, items, heights = parse(path), fittings(path), levels(path)
        title = title_of(name[:-4], cjk)
        sides = [draw_side(b, heights, items, s, font, f"{title} {SIDES[s]}") for s in (0, 2, 1, 3)]
        sheet = pack(sides, max(sum(i.width for i in sides[:2]), max(i.width for i in sides)))
        sheet.save(os.path.join(args.dir, f"{name[:-4]}_fronts.png"))
        sheets.append(sheet)
    if not sheets:
        print("No buildings found", file=sys.stderr)
        return 1
    body = pack(sheets, max(3000, max(i.width for i in sheets)))
    top = key(font)
    out = Image.new("RGB", (max(body.width, top.width), body.height + top.height), "white")
    out.paste(top, (0, 0))
    out.paste(body, (0, top.height))
    out.save(os.path.join(args.dir, "fronts.png"))
    print(f"Drew the outsides of {len(sheets)} buildings into {args.dir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
