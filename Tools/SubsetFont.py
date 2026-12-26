"""Shared fontTools pipeline for the optional game authoring scripts."""
from argparse import ArgumentParser
from pathlib import Path
from typing import Iterable

from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont


def build_subsets(
    sources: Iterable[Path],
    faces: dict[str, tuple[str, int]],
    output: Path,
    *,
    extra: str = "",
    gb2312: bool = False,
    full: bool = False,
    strict: bool = True,
    default_font: Path | None = None,
) -> None:
    parser = ArgumentParser(description="Build static font subsets for the game.")
    parser.add_argument("font", type=Path, **({"nargs": "?", "default": default_font} if default_font else {}))
    parser.add_argument("--output-dir", default=output, type=Path)
    args = parser.parse_args()

    chars = set(range(32, 127))
    chars.update(map(ord, extra))
    for path in sources:
        chars.update(ord(c) for c in path.read_text(encoding="utf-8-sig") if ord(c) >= 32)
    if gb2312:
        for a in range(0xA1, 0xF8):
            for b in range(0xA1, 0xFF):
                chars.update(map(ord, bytes((a, b)).decode("gb2312", errors="ignore")))

    with TTFont(args.font) as font:
        missing = chars.difference(font.getBestCmap())
        if missing:
            message = "Missing glyphs: " + "".join(map(chr, sorted(missing)))
            if strict:
                raise ValueError(message)
            print(message)
        if not full:
            selected = subset.Subsetter()
            selected.populate(unicodes=sorted(chars))
            selected.subset(font)
        args.output_dir.mkdir(exist_ok=True, parents=True)
        for filename, (family, weight) in faces.items():
            instance = instantiateVariableFont(font, {"wght": weight}, inplace=False)
            for record in instance["name"].names:
                if record.nameID in (1, 4, 6, 16):
                    record.string = family.encode(record.getEncoding())
            instance.save(args.output_dir / filename)
            print(filename, len(instance.getBestCmap()), "codepoints")
