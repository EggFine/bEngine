"""Draws floor plans from the text files `bEngineBuildingTests --plans <dir>` writes.

Usage: python Tools/BuildingPlans.py <dir> [--font <ttf>]

Writes one PNG per distinct floor of each building and atlas.png with all of
them. Needs Pillow. Labels are Chinese when a CJK font is found, else English.
"""
import argparse
import math
import os
import sys

from PIL import Image, ImageDraw, ImageFont

SCALE = 0.04  # Pixels per millimetre: 40 px per metre.
MARGIN = 40

ROOMS = {  # Fill colour, Chinese label, English label.
    "stair": ((205, 205, 205), "楼梯间", "stair"),
    "living": ((246, 214, 160), "客厅", "living"),
    "bedroom": ((176, 206, 238), "卧室", "bed"),
    "kitchen": ((240, 170, 160), "厨房", "kitchen"),
    "bath": ((168, 222, 214), "卫生间", "bath"),
    "hall": ((236, 232, 214), "过厅", "hall"),
    "dining": ((250, 236, 190), "餐厅", "dining"),
    "shop": ((214, 196, 236), "门面", "shop"),
    "storage": ((214, 214, 200), "杂物间", "storage"),
}
ITEMS = {  # Chinese label, English label.
    "bed": ("双人床", "bed"), "single_bed": ("单人床", "bed"), "wardrobe": ("衣柜", "wardrobe"),
    "desk": ("书桌", "desk"), "sofa": ("沙发", "sofa"), "tv_stand": ("电视柜", "tv"), "table": ("餐桌", "table"),
    "stove": ("灶台", "stove"), "sink": ("水槽", "sink"), "fridge": ("冰箱", "fridge"), "toilet": ("马桶", "wc"),
    "basin": ("洗手盆", "basin"), "shower": ("淋浴", "shower"), "shoe_cabinet": ("鞋柜", "shoes"),
    "counter": ("柜台", "counter"), "shelf": ("货架", "shelf"),
}
FONTS = [
    "C:/Windows/Fonts/msyh.ttc", "C:/Windows/Fonts/simhei.ttf",
    "/System/Library/Fonts/PingFang.ttc",
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
]


def load_font(path, size):
    for p in ([path] if path else []) + FONTS:
        if p and os.path.exists(p):
            return ImageFont.truetype(p, size), True
    return ImageFont.load_default(), False


def parse(path):
    b = {"floors": [], "households": [], "flights": [], "shafts": []}
    floor = None
    with open(path, encoding="utf-8") as f:
        for line in f:
            t = line.split()
            if not t:
                continue
            k, v = t[0], t[1:]
            if k == "building":
                b["kind"], b["footprint"] = v[0], list(map(int, v[1:5]))
            elif k == "household":
                b["households"].append(list(map(int, v)))
            elif k == "shaft":
                b["shafts"].append(list(map(int, v)))
            elif k == "flight":
                b["flights"].append(list(map(int, v)))
            elif k == "floor":
                floor = {"level": int(v[0]), "rooms": [], "walls": [], "doors": [], "windows": [], "items": [],
                         "balconies": []}
                b["floors"].append(floor)
            elif k == "room":
                floor["rooms"].append({"type": v[0], "household": int(v[1]), "box": list(map(int, v[2:6]))})
            elif k == "wall":
                floor["walls"].append(list(map(int, v)))
            elif k == "door":
                floor["doors"].append(list(map(int, v)))
            elif k == "window":
                floor["windows"].append(list(map(int, v)))
            elif k == "balcony":
                floor["balconies"].append(list(map(int, v)))
            elif k == "item":
                floor["items"].append([v[0]] + list(map(int, v[1:])))
    return b


def signature(floor):
    return (tuple((r["type"], r["household"] >= 0, tuple(r["box"])) for r in floor["rooms"]),
            tuple(tuple(d) for d in floor["doors"]), tuple(tuple(w) for w in floor["windows"]),
            tuple(tuple(i) for i in floor["items"]), tuple(tuple(c) for c in floor["balconies"]))


def along(wall, offset):
    x0, y0, x1, y1 = wall[:4]
    return (x0, y0 + offset) if x0 == x1 else (x0 + offset, y0)


def draw_floor(b, floor, font, small, tiny, cjk, title):
    fx0, fy0, fx1, fy1 = b["footprint"]
    for c in floor["balconies"]:  # Make room for balconies past the footprint.
        fx0, fy0, fx1, fy1 = min(fx0, c[2]), min(fy0, c[3]), max(fx1, c[4]), max(fy1, c[5])
    w = int((fx1 - fx0) * SCALE) + 2 * MARGIN
    h = int((fy1 - fy0) * SCALE) + 2 * MARGIN + 30
    img = Image.new("RGB", (w, h), "white")
    g = ImageDraw.Draw(img)

    # Plan y grows towards the back of the plot; draw the front edge at the bottom.
    def p(x, y):
        return (MARGIN + (x - fx0) * SCALE, 30 + MARGIN + (fy1 - y) * SCALE)

    for r in floor["rooms"]:
        x0, y0, x1, y1 = r["box"]
        colour = ROOMS.get(r["type"], ((255, 255, 255), r["type"], r["type"]))[0]
        a, c = p(x0, y1), p(x1, y0)
        g.rectangle([a, c], fill=colour)
    for room, door, x0, y0, x1, y1 in floor["balconies"]:
        g.rectangle([p(x0, y1), p(x1, y0)], fill=(226, 240, 220), outline=(90, 130, 80), width=2)
        g.text(p((x0 + x1) / 2, (y0 + y1) / 2), "阳台" if cjk else "balcony", fill=(60, 100, 50), font=tiny, anchor="mm")
    for x0, y0, x1, y1 in b["shafts"]:
        g.rectangle([p(x0, y1), p(x1, y0)], fill=(70, 70, 110))
    # Bearing walls black and to scale, partitions thin and grey.
    for wall in floor["walls"]:
        x0, y0, x1, y1, thick, low, high, bearing, removed = wall
        if removed:  # Knocked out by a renovation: a dashed trace where it stood.
            n = max(1, int(math.hypot(x1 - x0, y1 - y0) / 200))
            for i in range(0, n, 2):
                a = (x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n)
                c = (x0 + (x1 - x0) * (i + 1) / n, y0 + (y1 - y0) * (i + 1) / n)
                g.line([p(*a), p(*c)], fill=(200, 60, 60), width=1)
            continue
        width = max(3, round(thick * SCALE)) if bearing else 2
        g.line([p(x0, y0), p(x1, y1)], fill=(20, 20, 20) if bearing else (130, 130, 130), width=width)
    for win in floor["windows"]:
        wall = floor["walls"][win[0]]
        a, c = along(wall, win[1]), along(wall, win[1] + win[2])
        g.line([p(*a), p(*c)], fill=(255, 255, 255), width=max(2, int(wall[4] * SCALE)))
        g.line([p(*a), p(*c)], fill=(40, 140, 220), width=2)
    for door in floor["doors"]:
        wi, offset, width, frm, to, leaf = door
        wall = floor["walls"][wi]
        a, c = along(wall, offset), along(wall, offset + width)
        if wall[8]:
            continue
        g.line([p(*a), p(*c)], fill=(255, 255, 255), width=max(3, int(wall[4] * SCALE) + 1))
        if not leaf:
            continue
        # Hinge at the start of the opening; the leaf swings into `to`.
        sign = -1 if wall[5] == to else 1
        if wall[0] == wall[2]:
            tip = (a[0] + sign * width, a[1])
        else:
            tip = (a[0], a[1] + sign * width)
        g.line([p(*a), p(*tip)], fill=(150, 60, 30), width=2)
        steps = 12
        pts = []
        for i in range(steps + 1):
            t = i / steps * math.pi / 2
            dx, dy = (c[0] - a[0]), (c[1] - a[1])
            ex, ey = (tip[0] - a[0]), (tip[1] - a[1])
            pts.append(p(a[0] + dx * math.cos(t) + ex * math.sin(t), a[1] + dy * math.cos(t) + ey * math.sin(t)))
        g.line(pts, fill=(150, 60, 30), width=1)
    # Furniture: a white box, with its use side drawn heavy.
    for kind, room, x0, y0, x1, y1, facing in floor["items"]:
        g.rectangle([p(x0, y1), p(x1, y0)], fill=(255, 255, 255), outline=(110, 90, 70))
        side = {0: [(x0, y0), (x1, y0)], 1: [(x1, y0), (x1, y1)], 2: [(x0, y1), (x1, y1)], 3: [(x0, y0), (x0, y1)]}
        g.line([p(*q) for q in side[facing]], fill=(200, 80, 30), width=2)
        label = ITEMS.get(kind, (kind, kind))[0 if cjk else 1]
        g.text(p((x0 + x1) / 2, (y0 + y1) / 2), label, fill=(110, 90, 70), font=tiny, anchor="mm")
    for r in floor["rooms"]:
        x0, y0, x1, y1 = r["box"]
        info = ROOMS.get(r["type"], (None, r["type"], r["type"]))
        label = info[1] if cjk else info[2]
        area = (x1 - x0) * (y1 - y0) / 1e6
        cx, cy = p((x0 + x1) / 2, (y0 + y1) / 2)
        text = f"{label}\n{area:.1f}" if r["type"] != "stair" else label
        g.multiline_text((cx, cy), text, fill=(30, 30, 30), font=small, anchor="mm", align="center")
    g.text((MARGIN, 8), title, fill=(0, 0, 0), font=font)
    return img


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dir")
    ap.add_argument("--font")
    args = ap.parse_args()
    font, cjk = load_font(args.font, 20)
    small, _ = load_font(args.font, 13)
    tiny, _ = load_font(args.font, 10)
    images, atlas_images = [], []
    for name in sorted(os.listdir(args.dir)):
        if not name.endswith(".txt"):
            continue
        b = parse(os.path.join(args.dir, name))
        stem = name[:-4]
        seen = {}
        for floor in b["floors"]:
            key = signature(floor)
            if key in seen:
                seen[key].append(floor["level"])
                continue
            seen[key] = [floor["level"]]
        for floor in b["floors"]:
            levels = seen.get(signature(floor))
            if not levels or levels[0] != floor["level"]:
                continue
            names = ", ".join(str(l + 1) for l in levels)
            title = f"{stem}  {'层' if cjk else 'floors'} {names}"
            img = draw_floor(b, floor, font, small, tiny, cjk, title)
            img.save(os.path.join(args.dir, f"{stem}_f{floor['level'] + 1}.png"))
            images.append(img)
            if floor["level"] < 2:  # The atlas shows the ground floor and one upper floor of each building.
                atlas_images.append(img)
    if not images:
        print("No plans found", file=sys.stderr)
        return 1
    width = max(i.width for i in atlas_images)
    atlas = Image.new("RGB", (width, sum(i.height for i in atlas_images)), "white")
    y = 0
    for i in atlas_images:
        atlas.paste(i, (0, y))
        y += i.height
    atlas.save(os.path.join(args.dir, "atlas.png"))
    print(f"Drew {len(images)} floor plans into {args.dir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
