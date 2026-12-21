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
]
WATER = (90, 150, 205)
LINKS = [("公路干线", (200, 30, 30), 3), ("乡村公路", (250, 250, 250), 2), ("铁路", (20, 20, 20), 2)]
BRIDGE, TUNNEL = (255, 0, 255), (120, 120, 120)
RIVER = (40, 110, 200)
SETTLEMENTS = [("城市", 9, (120, 20, 20)), ("镇", 6, (90, 50, 10)), ("村", 3, (40, 40, 40))]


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
        if kind == 1:
            draw.line(points, fill=(90, 90, 90), width=width + 2)
        draw.line(points, fill=color, width=width)
        if kind == 2:  # Sleepers.
            for i in range(0, n - 1, 2):
                draw.line([points[i], points[i + 1]], fill=(250, 250, 250), width=1)
        for i in range(n - 1):
            if flags[i] & 1:
                draw.line([points[i], points[i + 1]], fill=BRIDGE, width=width + 3)
            elif flags[i] & 2:
                draw.line([points[i], points[i + 1]], fill=TUNNEL, width=width + 1)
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
    # Rows run south to north; images run top to bottom.
    return dict(version=version, origin=(ox, oz), pixel=pixel, heights=heights[::-1], regions=(regions & 0x7F)[::-1],
                water=(regions & 0x80).astype(bool)[::-1])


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
        x = margin + (k % 4) * 210
        yy = y + (k // 4) * 30
        draw.rectangle([x, yy, x + 22, yy + 18], fill=color, outline=(40, 40, 40))
        draw.text((x + 30, yy - 2), name, fill=(20, 20, 20), font=small)
    x = margin + w + margin
    for k, (stop, color) in enumerate(ELEVATION[1:]):
        draw.rectangle([x + k * 70, y, x + k * 70 + 70, y + 18], fill=color)
        draw.text((x + k * 70, y + 22), f"{stop} 米", fill=(20, 20, 20), font=small)
    for k, (name, mark, color) in enumerate(SETTLEMENTS):
        xx, yy = x + k * 120, y + 56
        draw.ellipse([xx + 11 - mark, yy + 9 - mark, xx + 11 + mark, yy + 9 + mark], fill=color, outline=(255, 255, 255))
        draw.text((xx + 26, yy - 2), name + "（圈为范围）" * (k == 0), fill=(20, 20, 20), font=small)
    for k, (name, color, width) in enumerate(LINKS + [("桥", BRIDGE, 4), ("隧道", TUNNEL, 3), ("河流（中心线）", RIVER, 2)]):
        xx, yy = margin + 860 + (k % 3) * 130, y + (k // 3) * 30
        draw.line([(xx, yy + 9), (xx + 30, yy + 9)], fill=(90, 90, 90), width=width + 2)
        draw.line([(xx, yy + 9), (xx + 30, yy + 9)], fill=color, width=width)
        draw.text((xx + 38, yy - 2), name, fill=(20, 20, 20), font=small)
    scale_bar(draw, margin, y + 70, pixel_metres, small)
    ox, oz = layer["origin"]
    note = f"生成器版本 {layer['version']}  每像素 {pixel_metres:g} 米  西南角 ({ox / 10000:.1f} 公里, {oz / 10000:.1f} 公里)  上为北"
    draw.text((margin + 300, y + 78), note, fill=(60, 60, 60), font=small)
    canvas.save(path)


TITLES = {"overview": "总览：48 公里"}


def main():
    directory = Path(sys.argv[1] if len(sys.argv) > 1 else "out/world")
    for path in sorted(directory.glob("*.bin")):
        layer = read_layer(path)
        features = read_features(path.with_suffix(".txt"))
        compose(layer, features, TITLES.get(path.stem, path.stem), path.with_suffix(".png"))
        print(f"Wrote {path.with_suffix('.png')}")


if __name__ == "__main__":
    main()
