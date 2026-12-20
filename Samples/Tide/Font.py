from pathlib import Path
import sys

root = Path(__file__).resolve().parent
sys.path.insert(0, str(root.parents[1] / "Tools"))
from SubsetFont import build_subsets

build_subsets(
    [*root.glob("*.cpp"), *root.glob("Assets/*.vn")],
    {"Tide.ttf": ("TideSans", 455)},
    root / "Assets",
    extra="…·‘’“”——「」『』★",
    gb2312=True,
    strict=False,
)
