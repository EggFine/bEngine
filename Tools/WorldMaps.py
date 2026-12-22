"""Draws the world layout maps that bEngineWorldMap dumps.

Usage: python Tools/WorldMaps.py <directory>

Every .bin layer in the directory becomes a PNG next to it, with a legend
and a scale bar. Needs Pillow and NumPy.
"""
import struct
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

REGIONS = [  # Index order matches be::world::Region.
    ("海", (70, 120, 170)),
    ("新城区", (220, 90, 70)),
    ("老城区", (170, 70, 120)),
    ("乡镇", (230, 170, 60)),
    ("郊区", (240, 215, 150)),
    ("荒地", (175, 165, 120)),
    ("丛林", (60, 130, 70)),
    ("农田（撂荒）", (190, 205, 120)),
]
CROPS = [None, ("水田", (165, 205, 135)), ("旱地", (210, 195, 125)), ("鱼塘", (110, 165, 160)), ("果园", (115, 165, 85))]
WATER = (90, 150, 205)
LINKS = [("公路干线", (200, 30, 30), 3), ("乡村公路", (250, 250, 250), 2), ("铁路", (20, 20, 20), 2)]
BRIDGE, TUNNEL = (255, 0, 255), (120, 120, 120)
RIVER = (40, 110, 200)
CULVERT = (20, 60, 120)
SETTLEMENTS = [("城市", 9, (120, 20, 20)), ("镇", 6, (90, 50, 10)), ("村", 3, (40, 40, 40))]


FIXTURES = [("路灯", (255, 215, 0)), ("电线杆", (20, 20, 20)), ("公交站", (0, 120, 220)), ("垃圾桶", (0, 150, 70)), ("护栏", (230, 230, 230))]
WIRES = [("杆间电线", (150, 0, 150)), ("入户电线", (225, 150, 225))]
BAYS = [("空车位", (255, 255, 255)), ("停着车的车位", (210, 40, 40))]


def read_features(path):
    out = {"settlement": []}
    if path.exists():
        for line in path.read_text().splitlines():
            kind, *values = line.split()
            out.setdefault(kind, []).append([int(v) for v in values])
    return out


def draw_features(image, layer, features):
    draw = ImageDraw.Draw(image)
    ox, oz = layer["origin"]
    pixel = layer["pixel"]
    height = image.size[1]

    def at(x, z):
        return (x - ox) / pixel, height - (z - oz) / pixel

    for width, flow, mouth, *line in features.get("river", []):
        # Drawn at least as wide as the flow suggests, so the network reads at any scale.
        w = max(round(width / pixel), 1 + int(np.log2(flow)) // 2)
        draw.line([at(line[2 * i], line[2 * i + 1]) for i in range(5)], fill=RIVER, width=w, joint="curve")
    for kind, n, *values in sorted(features.get("link", []), key=lambda l: -l[0]):
        _, color, width = LINKS[kind]
        points = [at(values[3 * i], values[3 * i + 1]) for i in range(n)]
        flags = [values[3 * i + 2] for i in range(n)]
        # A stretch flagged 8 runs along the streets of a town.
        runs, run = [], [points[0]]
        for i in range(1, n):
            if flags[i - 1] & 8:
                runs.append(run)
                run = []
            run.append(points[i])
        for run in runs + [run]:
            if len(run) < 2:
                continue
            if kind == 1:
                draw.line(run, fill=(90, 90, 90), width=width + 2)
            draw.line(run, fill=color, width=width)
        if kind == 2:  # Sleepers.
            for i in range(0, n - 1, 2):
                draw.line([points[i], points[i + 1]], fill=(250, 250, 250), width=1)
        for i in range(n - 1):
            if flags[i] & 1:
                draw.line([points[i], points[i + 1]], fill=BRIDGE, width=width + 3)
            elif flags[i] & 2:
                draw.line([points[i], points[i + 1]], fill=TUNNEL, width=width + 1)
            elif flags[i] & 4:
                mx, my = (points[i][0] + points[i + 1][0]) / 2, (points[i][1] + points[i + 1][1]) / 2
                draw.ellipse([mx - 2, my - 2, mx + 2, my + 2], fill=CULVERT)
    for kind, x, z, radius in features["settlement"]:
        cx, cy = at(x, z)
        r = max(radius / pixel, 1)
        draw.ellipse([cx - r, cy - r, cx + r, cy + r], outline=(30, 30, 30))
        _, mark, color = SETTLEMENTS[kind]
        draw.ellipse([cx - mark, cy - mark, cx + mark, cy + mark], fill=color, outline=(255, 255, 255))


def font(size):
    for name in ("msyh.ttc", "simhei.ttf", "NotoSansCJK-Regular.ttc", "DejaVuSans.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            pass
    return ImageFont.load_default()


def read_layer(path):
    data = path.read_bytes()
    magic, version, width, height = struct.unpack_from("<4i", data, 0)
    ox, oz, pixel = struct.unpack_from("<3q", data, 16)
    if magic != 0x4D574542:
        raise ValueError(f"{path} is not a world layer")
    offset = 40
    heights = np.frombuffer(data, "<i4", width * height, offset).reshape(height, width)
    offset += width * height * 4
    regions = np.frombuffer(data, "u1", width * height, offset).reshape(height, width)
    offset += width * height
    crops = np.frombuffer(data, "u1", width * height, offset).reshape(height, width)
    # Rows run south to north; images run top to bottom.
    return dict(version=version, origin=(ox, oz), pixel=pixel, heights=heights[::-1], regions=(regions & 0x7F)[::-1],
                water=(regions & 0x80).astype(bool)[::-1], crops=(crops & 0x7F)[::-1], banks=(crops & 0x80).astype(bool)[::-1])


def hillshade(heights, pixel_metres):
    h = heights.astype(np.float64) / 100.0
    gz, gx = np.gradient(h, pixel_metres)
    # Light from the north-west, as on printed maps.
    nx, ny, nz = -gx, gz, np.ones_like(h)
    norm = np.sqrt(nx * nx + ny * ny + nz * nz)
    light = np.array([-0.5, 0.5, 0.7])
    light /= np.linalg.norm(light)
    return np.clip((nx * light[0] + ny * light[1] + nz * light[2]) / norm, 0, 1)


def region_panel(layer):
    regions, heights = layer["regions"], layer["heights"]
    palette = np.array([c for _, c in REGIONS], np.float64)
    rgb = palette[regions]
    if layer["pixel"] <= 100:  # Close enough to see the parcels.
        for k in range(1, len(CROPS)):
            rgb[layer["crops"] == k] = CROPS[k][1]
        rgb[layer["banks"]] *= 0.82
    water = layer["water"]
    rgb[water] = WATER
    shade = hillshade(heights, layer["pixel"] / 10.0)
    rgb *= (0.55 + 0.6 * shade)[..., None]
    # Thin dark lines where the region type changes.
    edge = np.zeros(regions.shape, bool)
    edge[:, 1:] |= regions[:, 1:] != regions[:, :-1]
    edge[1:, :] |= regions[1:, :] != regions[:-1, :]
    rgb[edge & ~water] *= 0.45
    return Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8))


ELEVATION = [(-200, (30, 70, 130)), (0, (90, 150, 205)), (1, (90, 150, 90)), (50, (150, 180, 100)),
             (150, (210, 200, 130)), (300, (180, 140, 90)), (600, (130, 100, 80)), (900, (240, 240, 240))]


def elevation_panel(layer):
    h = layer["heights"].astype(np.float64) / 100.0
    stops = np.array([s for s, _ in ELEVATION], np.float64)
    colors = np.array([c for _, c in ELEVATION], np.float64)
    rgb = np.stack([np.interp(h, stops, colors[:, k]) for k in range(3)], -1)
    shade = hillshade(layer["heights"], layer["pixel"] / 10.0)
    rgb *= (0.6 + 0.5 * shade)[..., None]
    # Contours every 50 m on land.
    band = np.floor(h / 50.0)
    line = np.zeros(h.shape, bool)
    line[:, 1:] |= band[:, 1:] != band[:, :-1]
    line[1:, :] |= band[1:, :] != band[:-1, :]
    rgb[line & (h > 0)] *= 0.7
    return Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8))


USES = [("住宅", (245, 222, 160)), ("商业", (240, 140, 110)), ("商住混合（骑楼）", (235, 175, 120)),
        ("工业", (175, 160, 200)), ("公共设施", (120, 175, 225)), ("绿地广场", (150, 205, 130))]
BUILDINGS = ["无", "老式居民楼", "骑楼", "自建房", "小区高层", "办公楼", "商场", "厂房", "仓库", "学校", "医院", "派出所", "加油站", "庙或祠堂"]
STREETS = [("主干道", (70, 70, 70)), ("支路", (120, 120, 120)), ("小巷", (175, 175, 175))]
PATH, PATH_WIDTH = ("田间小路", (150, 115, 70)), 20
COURTS = [("祠堂前的空地", (225, 215, 195)), ("晒谷场", (240, 225, 160))]
LANDMARKS = ["广场", "电视塔", "医院", "学校", "庙", "烟囱", "水塔", "市场"]


def draw_urban(image, layer, features, plots):
    draw = ImageDraw.Draw(image, "RGBA")
    ox, oz = layer["origin"]
    pixel = layer["pixel"]
    height = image.size[1]

    def at(x, z):
        return (x - ox) / pixel, height - (z - oz) / pixel

    for use, *corners in features.get("block", []):
        draw.polygon([at(corners[2 * k], corners[2 * k + 1]) for k in range(4)], fill=USES[use][1] + (150,))
    for kind, *corners in features.get("court", []):
        draw.polygon([at(corners[2 * k], corners[2 * k + 1]) for k in range(4)], fill=COURTS[kind][1] + (255,), outline=(140, 130, 110, 255))
    for corners in features.get("pond", []):
        draw.polygon([at(corners[2 * k], corners[2 * k + 1]) for k in range(4)], fill=WATER + (255,))
    if plots:
        for use, building, frontage, x, z, dx, dz, width, depth in features.get("plot", []):
            ux, uz = dx / 16384, dz / 16384
            nx, nz = -uz, ux
            hw, hd = width / 2, depth / 2
            pts = [(x + ux * a * hw + nx * b * hd, z + uz * a * hw + nz * b * hd) for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
            color = tuple(int(c * 0.8) for c in USES[use][1])
            draw.polygon([at(*p) for p in pts], fill=color + (255,), outline=(60, 50, 40, 255))
            # A tick on the front, which faces the street.
            fx, fz = x - nx * hd, z - nz * hd
            draw.line([at(fx - ux * hw * 0.6, fz - uz * hw * 0.6), at(fx + ux * hw * 0.6, fz + uz * hw * 0.6)], fill=(30, 30, 30, 255), width=2)
    for kind, width, bridge, ax, az, bx, bz in sorted(features.get("street", []), key=lambda s: -s[0]):
        w = max(1, round(width / pixel))
        if bridge:
            draw.line([at(ax, az), at(bx, bz)], fill=BRIDGE + (255,), width=w + 4)
        color = PATH[1] if kind == 2 and width <= PATH_WIDTH else STREETS[kind][1]
        draw.line([at(ax, az), at(bx, bz)], fill=color + (255,), width=w)
        if w > 3:  # Round where stretches meet.
            for x, y in (at(ax, az), at(bx, bz)):
                draw.ellipse([x - w / 2, y - w / 2, x + w / 2, y + w / 2], fill=color + (255,))
    for kind, taken, x, z, dx, dz, length, width in features.get("bay", []):
        ux, uz = dx / 16384 * length / 2, dz / 16384 * length / 2
        vx, vz = -dz / 16384 * width / 2, dx / 16384 * width / 2
        draw.polygon([at(x + a * ux + b * vx, z + a * uz + b * vz) for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1))],
                     fill=BAYS[1][1] + (255,) if taken else None, outline=BAYS[taken][1] + (255,))
    for house, ax, az, bx, bz in sorted(features.get("wire", []), key=lambda w: -w[0]):
        draw.line([at(ax, az), at(bx, bz)], fill=WIRES[house][1] + (255,), width=1 if house else 2)
    for kind, lamp, x, z, dx, dz, length in features.get("fixture", []):
        cx, cy = at(x, z)
        ux, uz = dx / 16384, dz / 16384
        if kind == 4:
            draw.line([at(x - ux * length / 2, z - uz * length / 2), at(x + ux * length / 2, z + uz * length / 2)], fill=FIXTURES[4][1] + (255,), width=3)
            continue
        if lamp:  # Its arm, over the carriageway.
            draw.line([(cx, cy), at(x + uz * 25, z - ux * 25)], fill=FIXTURES[0][1] + (255,), width=2)
        r = (4, 4, 7, 3)[kind]
        draw.ellipse([cx - r, cy - r, cx + r, cy + r], fill=FIXTURES[kind][1] + (255,), outline=(255, 255, 255, 255))
    label = font(15)
    for kind, x, z in features.get("landmark", []):
        cx, cy = at(x, z)
        draw.rectangle([cx - 7, cy - 7, cx + 7, cy + 7], fill=(200, 30, 30, 255), outline=(255, 255, 255, 255), width=2)
        draw.text((cx + 10, cy - 9), LANDMARKS[kind], fill=(20, 20, 20, 255), font=label, stroke_width=2, stroke_fill=(255, 255, 255))


def compose_urban(layer, features, title, path, plots):
    base = region_panel(layer)
    # Fade the regions so streets and plots stand out.
    base = Image.blend(base, Image.new("RGB", base.size, (250, 250, 247)), 0.55)
    draw_features(base, layer, {"settlement": [], "link": features.get("link", []), "river": features.get("river", [])})
    draw_urban(base, layer, features, plots)
    w, h = base.size
    margin = 24
    canvas = Image.new("RGB", (w + 2 * margin + 330, max(h + 110, 1400)), (250, 250, 247))
    draw = ImageDraw.Draw(canvas)
    big, small = font(26), font(17)
    draw.text((margin, 18), title, fill=(20, 20, 20), font=big)
    canvas.paste(base, (margin, 70))
    draw.rectangle([margin - 1, 69, margin + w, 70 + h], outline=(60, 60, 60))
    x, y = margin + w + 24, 74
    draw.text((x, y), "用地", fill=(20, 20, 20), font=small)
    for k, (name, color) in enumerate(USES + [(n + "（撂荒）", c) for n, c in CROPS[1:]]):
        yy = y + 28 + k * 26
        draw.rectangle([x, yy, x + 22, yy + 18], fill=color, outline=(40, 40, 40))
        draw.text((x + 30, yy - 2), name, fill=(20, 20, 20), font=small)
    y += 28 + (len(USES) + len(CROPS) - 1) * 26 + 16
    draw.text((x, y), "道路", fill=(20, 20, 20), font=small)
    roads = STREETS + [("城市道路过水处（桥）", BRIDGE), ("公路干线", LINKS[0][1]), ("乡村公路", (150, 150, 150)), ("河流", RIVER)]
    if "court" in features:
        roads.insert(len(STREETS), PATH)
    for k, (name, color) in enumerate(roads):
        yy = y + 28 + k * 26
        draw.line([(x, yy + 9), (x + 30, yy + 9)], fill=color, width=6 - min(k, 3))
        draw.text((x + 38, yy - 2), name, fill=(20, 20, 20), font=small)
    y += 28 + len(roads) * 26 + 16
    if "court" in features:
        for name, color in COURTS:
            draw.rectangle([x, y, x + 22, y + 18], fill=color, outline=(140, 130, 110))
            draw.text((x + 30, y - 2), name, fill=(20, 20, 20), font=small)
            y += 26
        y += 8
    if "fixture" in features:
        for name, color in FIXTURES + WIRES + BAYS:
            draw.rectangle([x, y, x + 22, y + 14], fill=color, outline=(40, 40, 40))
            draw.text((x + 30, y - 4), name, fill=(20, 20, 20), font=small)
            y += 24
        y += 8
    draw.rectangle([x, y, x + 14, y + 14], fill=(200, 30, 30), outline=(255, 255, 255))
    draw.text((x + 22, y - 3), "地标", fill=(20, 20, 20), font=small)
    if plots:
        y += 30
        draw.text((x, y), "地块：深色矩形，粗线为临街正面", fill=(20, 20, 20), font=small)
    counts = {}
    for p in features.get("plot", []):
        counts[p[1]] = counts.get(p[1], 0) + 1
    y += 34
    draw.text((x, y), "建议建筑类型（地块数）", fill=(20, 20, 20), font=small)
    for k, (building, n) in enumerate(sorted(counts.items(), key=lambda kv: -kv[1])):
        draw.text((x, y + 26 + k * 22), f"{BUILDINGS[building]}  {n}", fill=(50, 50, 50), font=small)
    scale_bar(draw, margin, 70 + h + 14, layer["pixel"] / 10.0, small)
    ox, oz = layer["origin"]
    draw.text((margin + 300, 70 + h + 20), f"生成器版本 {layer['version']}  每像素 {layer['pixel'] / 10:g} 米  西南角 ({ox / 10000:.2f} 公里, {oz / 10000:.2f} 公里)  上为北",
              fill=(60, 60, 60), font=small)
    canvas.save(path)


def scale_bar(draw, x, y, pixel_metres, text_font):
    for km in (20, 10, 5, 2, 1, 0.5, 0.2, 0.1):
        length = km * 1000 / pixel_metres
        if length <= 260:
            break
    draw.rectangle([x, y, x + length, y + 8], fill=(20, 20, 20))
    draw.rectangle([x + length / 2, y, x + length, y + 8], fill=(240, 240, 240), outline=(20, 20, 20))
    label = f"{km:g} 公里" if km >= 1 else f"{km * 1000:g} 米"
    draw.text((x, y + 12), label, fill=(20, 20, 20), font=text_font)


def compose(layer, features, title, path):
    panels = [("区域和地形", region_panel(layer)), ("高程（等高线 50 米）", elevation_panel(layer))]
    for _, image in panels:
        draw_features(image, layer, features)
    w, h = panels[0][1].size
    margin, legend_h = 24, 150
    canvas = Image.new("RGB", (margin + len(panels) * (w + margin), 70 + h + legend_h), (250, 250, 247))
    draw = ImageDraw.Draw(canvas)
    big, small = font(26), font(17)
    draw.text((margin, 18), title, fill=(20, 20, 20), font=big)
    for i, (name, image) in enumerate(panels):
        x = margin + i * (w + margin)
        canvas.paste(image, (x, 70))
        draw.rectangle([x - 1, 69, x + w, 70 + h], outline=(60, 60, 60))
        draw.text((x, 70 + h + 8), name, fill=(40, 40, 40), font=small)
    pixel_metres = layer["pixel"] / 10.0
    y = 70 + h + 40
    for k, (name, color) in enumerate(REGIONS + [("水面", WATER)]):
        x = margin + (k % 5) * 165
        yy = y + (k // 5) * 30
        draw.rectangle([x, yy, x + 22, yy + 18], fill=color, outline=(40, 40, 40))
        draw.text((x + 30, yy - 2), name, fill=(20, 20, 20), font=small)
    x = margin + w + margin
    for k, (stop, color) in enumerate(ELEVATION[1:]):
        draw.rectangle([x + k * 70, y, x + k * 70 + 70, y + 18], fill=color)
        draw.text((x + k * 70, y + 22), f"{stop} 米", fill=(20, 20, 20), font=small)
    xx, yy = x, y + 56
    for name, mark, color in SETTLEMENTS + [("圈为范围", 0, None)]:
        if color is None:
            draw.ellipse([xx + 2, yy, xx + 20, yy + 18], outline=(30, 30, 30))
            draw.text((xx + 26, yy - 2), name, fill=(20, 20, 20), font=small)
            break
        draw.ellipse([xx + 11 - mark, yy + 9 - mark, xx + 11 + mark, yy + 9 + mark], fill=color, outline=(255, 255, 255))
        draw.text((xx + 26, yy - 2), name, fill=(20, 20, 20), font=small)
        xx += 26 + draw.textlength(name, font=small) + 24
    for k, (name, color, width) in enumerate(LINKS + [("桥", BRIDGE, 4), ("隧道", TUNNEL, 3), ("河流", RIVER, 2), ("涵洞（点）", CULVERT, 3)]):
        xx, yy = margin + 860 + (k % 3) * 120, y + (k // 3) * 30
        draw.line([(xx, yy + 9), (xx + 30, yy + 9)], fill=(90, 90, 90), width=width + 2)
        draw.line([(xx, yy + 9), (xx + 30, yy + 9)], fill=color, width=width)
        draw.text((xx + 38, yy - 2), name, fill=(20, 20, 20), font=small)
    scale_bar(draw, margin, y + 70, pixel_metres, small)
    ox, oz = layer["origin"]
    note = f"生成器版本 {layer['version']}  每像素 {pixel_metres:g} 米  西南角 ({ox / 10000:.1f} 公里, {oz / 10000:.1f} 公里)  上为北"
    draw.text((margin + 300, y + 78), note, fill=(60, 60, 60), font=small)
    canvas.save(path)


KINDS = {"new_city": "新城区", "old_city": "老城区", "town": "乡镇", "village": "村庄"}


def title_of(stem):
    if stem == "overview":
        return "总览：48 公里"
    scale, kind, n = stem.split("_", 1)[0], stem.split("_", 1)[1].rsplit("_", 1)[0], stem.rsplit("_", 1)[1]
    if kind == "village":
        return f"村庄 {n}：600 米"
    return f"{KINDS.get(kind, kind)} {n}：" + {"area": "区域图 6 公里", "plan": "城区图 1.2 公里", "street": "街面图 360 米"}[scale]


def main():
    directory = Path(sys.argv[1] if len(sys.argv) > 1 else "out/world")
    for path in sorted(directory.glob("*.bin")):
        layer = read_layer(path)
        features = read_features(path.with_suffix(".txt"))
        if path.stem == "overview":
            compose(layer, features, title_of(path.stem), path.with_suffix(".png"))
        else:
            compose_urban(layer, features, title_of(path.stem), path.with_suffix(".png"), path.stem.startswith(("plan", "street")))
        print(f"Wrote {path.with_suffix('.png')}")


if __name__ == "__main__":
    main()
