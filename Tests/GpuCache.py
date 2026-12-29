"""Exercise cold, warm and invalid Vulkan caches without changing the user's cache."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools"))
import GpuRegression as gpu


def exercise(exe, out):
    cache = (out / "cache").resolve()
    cache.mkdir(parents=True)  # Never mutate an existing cache directory.
    reference = (out / "cold.png").resolve()

    def sample(name, path=cache, disabled=False):
        image = (out / f"{name}.png").resolve()
        if image.exists():
            raise ValueError(f"refusing to overwrite {image}")
        args = ["--gpu-size", "640", "360", "--gpu-warmup", "1", "--gpu-frames", "2",
                "--gpu-msaa", "1", "--gpu-bounds", "--no-hud", "--water-fixture",
                "--gpu-validate", "--gpu-detail", "--gpu-cache", str(path), "--gpu-capture", str(image)]
        if disabled:
            args.append("--gpu-no-cache")
        result = gpu.run(exe, out / f"{name}.csv", args)
        diff = gpu.pixels(reference, image)
        print(name, result["cache_input"], "pipeline bytes read,",
              round(result["load_to_first_ms"], 2), "ms to first frame,", diff, flush=True)
        if diff["pixels"] or bool(result["cache_input"]) != (name == "warm"):
            raise ValueError(f"unexpected {name} result")

    sample("cold")
    pipeline, = cache.glob("pipelines-*.bin")
    cloud = cache / "cloud-field-v1.bin"
    original = cloud.read_bytes()
    sample("warm")
    data = bytearray(pipeline.read_bytes())
    data[4] ^= 1  # Different driver version, identical opaque payload.
    pipeline.write_bytes(data)
    sample("driver")
    pipeline.write_bytes(b"truncated")
    cloud.write_bytes(original[:-1] + bytes([original[-1] ^ 1]))
    sample("damaged")
    if cloud.read_bytes() != original:
        raise ValueError("regenerated cloud texture differs")
    # A regular file used as a directory fails even for an elevated process.
    blocked = cache / "unavailable"
    blocked.write_bytes(b"sentinel")
    sample("unavailable", blocked)
    if blocked.read_bytes() != b"sentinel":
        raise ValueError("overwrote a file on fallback")
    disabled = cache / "disabled"
    sample("disabled", disabled, True)
    if disabled.exists():
        raise ValueError("disabled persistence still wrote to disk")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("Usage: python Tests/GpuCache.py path/to/bEngineSandbox new-output-directory")
    exercise(Path(sys.argv[1]), Path(sys.argv[2]))
