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
    "arcade": ((228, 228, 236), "骑楼廊道", "arcade"),
    "courtyard": ((206, 232, 196), "天井", "courtyard"),
    "yard": ((222, 236, 210), "院子", "yard"),
    "lobby": ((226, 226, 240), "前室/走道", "lobby"),
    "lift": ((180, 180, 200), "电梯", "lift"),
    "office": ((186, 214, 236), "办公室", "office"),
    "meeting": ((250, 226, 176), "会议室", "meeting"),
    "restroom": ((168, 222, 214), "公共厕所", "restroom"),
}
ITEMS = {  # Chinese label, English label.
    "bed": ("双人床", "bed"), "single_bed": ("单人床", "bed"), "wardrobe": ("衣柜", "wardrobe"),
    "desk": ("书桌", "desk"), "sofa": ("沙发", "sofa"), "tv_stand": ("电视柜", "tv"), "table": ("餐桌", "table"),
    "stove": ("灶台", "stove"), "sink": ("水槽", "sink"), "fridge": ("冰箱", "fridge"), "toilet": ("马桶", "wc"),
    "basin": ("洗手盆", "basin"), "shower": ("淋浴", "shower"), "shoe_cabinet": ("鞋柜", "shoes"),
    "counter": ("柜台", "counter"), "shelf": ("货架", "shelf"), "workstation": ("工位", "desk"),
    "meeting_table": ("会议桌", "table"), "stall": ("隔间", "wc"), "urinal": ("小便池", "urinal"),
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
                b["households"].append(v)
            elif k == "shaft":
                b["shafts"].append(list(map(int, v)))
            elif k == "flight":
                b["flights"].append(list(map(int, v)))
            elif k == "floor":
                floor = {"level": int(v[0]), "rooms": [], "walls": [], "doors": [], "windows": [], "items": [],
                         "balconies": [], "columns": []}
                b["floors"].append(floor)
            elif k == "room":
                floor["rooms"].append({"type": v[0], "household": int(v[1]), "box": list(map(int, v[2:6]))})
            elif k == "wall":
                floor["walls"].append(list(map(int, v)))
            elif k == "door":
                floor["doors"].append(list(map(int, v)))
            elif k == "window":
                floor["windows"].append(list(map(int, v)))
            elif k == "column":
                floor["columns"].append(list(map(int, v)))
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
    for r in floor["rooms"]:  # And for yards.
        x0, y0, x1, y1 = r["box"]
        fx0, fy0, fx1, fy1 = min(fx0, x0), min(fy0, y0), max(fx1, x1), max(fy1, y1)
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
    for x0, y0, x1, y1 in floor["columns"]:
        g.rectangle([*p(x0, y1), *p(x1, y0)], fill=(70, 70, 70))
    for x0, y0, x1, y1 in b["shafts"]:
        g.rectangle([p(x0, y1), p(x1, y0)], fill=(70, 70, 110))
    # Bearing walls black and to scale, partitions thin and grey.
    for wall in floor["walls"]:
        x0, y0, x1, y1, thick, low, high, bearing, removed = wall[:9]
        if len(wall) > 11 and wall[11]:  # A garden wall.
            g.line([p(x0, y0), p(x1, y1)], fill=(120, 150, 90), width=4)
            continue
        if len(wall) > 9 and wall[9] and not bearing:  # Open ground between two yards.
            continue
        if len(wall) > 9 and wall[9]:  # An arcade's open front: a beam on two columns.
            g.line([p(x0, y0), p(x1, y1)], fill=(60, 80, 160), width=1)
            if low >= 0 and high >= 0:  # A beam over a passage rests on the walls beside it.
                continue
            for cx, cy in ((x0, y0), (x1, y1)):
                g.rectangle([p(cx - 200, cy + 200), p(cx + 200, cy - 200)], fill=(40, 40, 40))
            continue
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
        wi, offset, width, frm, to, leaf, slides = door
        wall = floor["walls"][wi]
        a, c = along(wall, offset), along(wall, offset + width)
        if wall[8] or (len(wall) > 9 and wall[9] and not wall[7]):
            continue
        g.line([p(*a), p(*c)], fill=(255, 255, 255), width=max(3, int(wall[4] * SCALE) + 1))
        if slides:
            # Two panes past each other.
            m = ((a[0] + c[0]) / 2, (a[1] + c[1]) / 2)
            off = (60, 0) if wall[0] == wall[2] else (0, 60)
            g.line([p(a[0] - off[0], a[1] - off[1]), p(m[0] - off[0], m[1] - off[1])], fill=(150, 60, 30), width=2)
            g.line([p(m[0] + off[0], m[1] + off[1]), p(c[0] + off[0], c[1] + off[1])], fill=(150, 60, 30), width=2)
            continue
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


LABELS = {  # Sample names the test writes, in Chinese.
    "walkup_two_flats": "居民楼 一梯两户", "walkup_three_flats": "居民楼 一梯三户",
    "walkup_street_front": "居民楼 前沿临街（掉头，单元门朝街）", "walkup_renovated": "居民楼 改过户型",
    "house_shop": "自建房 带门面", "house_split": "自建房 上下分户", "house_whole": "自建房 整栋一户",
    "house_street_left": "自建房 左侧临街（转向）", "house_street_back": "自建房 后侧临街（掉头）",
    "house_narrow": "自建房 窄地块", "walkup_narrow": "窄楼（一梯一户）", "walkup_shallow": "浅窄楼（两排）",
    "tower_four_flats": "小区高层 两梯四户", "tower_three_flats": "小区高层 两梯三户",
    "shophouse": "骑楼 整栋一户", "shophouse_split": "骑楼 上下分户", "shophouse_shallow": "骑楼 浅地块", "shophouse_three_rows": "骑楼 12.5 米深",
}


def title_of(stem, cjk):
    parts = stem.split("_", 1)
    if cjk and len(parts) == 2 and parts[1] in LABELS:
        return f"{parts[0]} {LABELS[parts[1]]}"
    return stem


def legend(font, cjk):
    """A key to colours and line styles, drawn at the top of the atlas."""
    img = Image.new("RGB", (1500, 120), "white")
    g = ImageDraw.Draw(img)
    x = 20
    for kind, (colour, zh, en) in ROOMS.items():
        g.rectangle([x, 14, x + 26, 34], fill=colour, outline=(120, 120, 120))
        g.text((x + 32, 24), zh if cjk else en, fill=(30, 30, 30), font=font, anchor="lm")
        x += 40 + int(g.textlength(zh if cjk else en, font=font)) + 14
    lines = [
        ("承重墙" if cjk else "bearing wall", lambda q: g.line([q, (q[0] + 40, q[1])], fill=(20, 20, 20), width=10)),
        ("隔墙" if cjk else "partition", lambda q: g.line([q, (q[0] + 40, q[1])], fill=(130, 130, 130), width=2)),
        ("拆掉的墙" if cjk else "removed wall",
         lambda q: [g.line([(q[0] + i, q[1]), (q[0] + i + 6, q[1])], fill=(200, 60, 60), width=1) for i in range(0, 40, 12)]),
        ("窗" if cjk else "window", lambda q: g.line([q, (q[0] + 40, q[1])], fill=(40, 140, 220), width=3)),
        ("门和开向" if cjk else "door and swing",
         lambda q: (g.line([q, (q[0], q[1] - 24)], fill=(150, 60, 30), width=2),
                    g.arc([q[0] - 24, q[1] - 24, q[0] + 24, q[1] + 24], 270, 360, fill=(150, 60, 30)))),
        ("管井" if cjk else "pipe shaft", lambda q: g.rectangle([q[0], q[1] - 8, q[0] + 16, q[1] + 8], fill=(70, 70, 110))),
        ("阳台" if cjk else "balcony",
         lambda q: g.rectangle([q[0], q[1] - 10, q[0] + 40, q[1] + 10], fill=(226, 240, 220), outline=(90, 130, 80), width=2)),
        ("家具（橙边是使用面）" if cjk else "furniture, orange edge used",
         lambda q: (g.rectangle([q[0], q[1] - 10, q[0] + 40, q[1] + 10], fill="white", outline=(110, 90, 70)),
                    g.line([(q[0], q[1] + 10), (q[0] + 40, q[1] + 10)], fill=(200, 80, 30), width=2))),
    ]
    x = 20
    for label, draw in lines:
        draw((x, 84))
        g.text((x + 52, 84), label, fill=(30, 30, 30), font=font, anchor="lm")
        x += 70 + int(g.textlength(label, font=font)) + 20
    return img


def pack(images, width):
    """Lays images out in rows no wider than `width`."""
    rows, row, w = [], [], 0
    for i in images:
        if row and w + i.width > width:
            rows.append(row)
            row, w = [], 0
        row.append(i)
        w += i.width
    if row:
        rows.append(row)
    out = Image.new("RGB", (width, sum(max(i.height for i in r) for r in rows)), "white")
    y = 0
    for r in rows:
        x = 0
        for i in r:
            out.paste(i, (x, y))
            x += i.width
        y += max(i.height for i in r)
    return out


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
            seen.setdefault(key, []).append(floor["level"])
        for floor in b["floors"]:
            levels = seen.get(signature(floor))
            if not levels or levels[0] != floor["level"]:
                continue
            names = ", ".join(str(l + 1) for l in levels)
            title = f"{title_of(stem, cjk)}  {'第' if cjk else 'floors'} {names} {'层' if cjk else ''}"
            img = draw_floor(b, floor, font, small, tiny, cjk, title)
            img.save(os.path.join(args.dir, f"{stem}_f{floor['level'] + 1}.png"))
            images.append(img)
            if floor["level"] < 2:  # The atlas shows the ground floor and one upper floor of each building.
                atlas_images.append(img)
    if not images:
        print("No plans found", file=sys.stderr)
        return 1
    key = legend(small, cjk)
    body = pack(atlas_images, max(3000, max(i.width for i in atlas_images)))
    atlas = Image.new("RGB", (max(key.width, body.width), key.height + body.height), "white")
    atlas.paste(key, (0, 0))
    atlas.paste(body, (0, key.height))
    atlas.save(os.path.join(args.dir, "atlas.png"))
    print(f"Drew {len(images)} floor plans into {args.dir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
