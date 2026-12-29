"""Compare bEngine benchmark CSVs and fixed-frame captures. Python 3.10+."""
import argparse
import csv
import json
import math
import os
from pathlib import Path
from statistics import median
import subprocess
import sys

# Only compare equivalent workloads. Deliberately exclude the name of the
# executable and the cache size: these can change between revisions.
CONFIG = """scene seed route adapter vendor device driver api discrete software power validation detail
vsync msaa width height render_width render_height shadows reflections driven hiz display upscaling
external dlss_request fsr_request fg_request fsr_fg_request reflex_request""".split()
# Optional on early traces. Formal comparisons require the full schema.
WORKLOAD = "period exposure hud motion bounds lights_limit cache_enabled".split()
PASSES = ("Culling", "Atmosphere", "Sun shadow", "Moving shadow", "Mirrors",
          "Depth prepass", "Clouds", "Scene", "Post")


def percentile(values, fraction):
    return sorted(values)[math.ceil(len(values) * fraction) - 1]


def number(row, key):
    value = float(row[key])
    if not math.isfinite(value) or value < 0:
        raise ValueError(f"invalid {key} on frame {row['frame']}")
    return value


def read(path):
    with path.open(encoding="utf-8", newline="") as src:
        rows = list(csv.DictReader(src))
    if not rows:
        raise ValueError(f"{path} has no data")
    config = {key: rows[0][key] for key in CONFIG}
    config.update({key: rows[0][key] for key in WORKLOAD if key in rows[0]})
    samples = []
    warmup = 0
    invalid = untimed = 0
    # Identical frame schedules must also submit equivalent geometry. Town
    # streaming finishes asynchronously, so check its arrivals separately.
    track_fields = ["hour", "lights", "rain_particles"]
    if config["route"] != "stream":
        track_fields += ["source_triangles", "lod_triangles", "lod0", "lod1", "lod2", "lod3"]
    for i, row in enumerate(rows):
        if row["version"] != "1" or int(row["frame"]) != i or int(row["submission"]) != i + 1:
            raise ValueError(f"{path} has an unexpected schema, gap or duplicate at frame {i}")
        if row.get("build", "") != rows[0].get("build", "") or row["timed"] not in ("0", "1"):
            raise ValueError(f"{path} build changed or invalid timestamp flag at frame {i}")
        if row["presented"] != "1" or row["generation"] != rows[0]["generation"]:
            raise ValueError(f"{path} presentation interrupted on frame {i}")
        if any(row[k] != v for k, v in config.items()) or int(row["rejected"]):
            raise ValueError(f"{path} settings changed or streaming failed on frame {i}")
        if row["captured"] not in ("0", "1") or row.get("focus_ready", "1") not in ("0", "1"):
            raise ValueError(f"{path} invalid capture or residency flag on frame {i}")
        if row["timed"] == "1":
            total = number(row, "gpu_ms")
            measured = sum(number(row, name + "_ms") for name in PASSES)
            if total <= 0 or abs(measured - total) > max(.01, total * .0001):
                raise ValueError(f"{path} inconsistent GPU timestamps at frame {i}")
        else:
            untimed += 1
            if row["gpu_ms"] or any(row[p + "_ms"] for p in PASSES) or any(
                    row[k] for k in row if k.startswith("detail_") and k.endswith("_ms")):
                raise ValueError("a missing timestamp must be empty")
        if row["phase"] == "warmup" and warmup == i:
            warmup += 1
        elif row["phase"] != "sample":
            raise ValueError("unexpected benchmark phase")
        elif row["captured"] == "1" or row["timed"] != "1" or i == 0:
            invalid += 1  # First interval includes loading. Never time a capture.
        else:
            samples.append(row)
    times = {}
    for key in rows[0]:
        if key.endswith("_ms") and not key.endswith("_init_ms"):
            values = [number(r, key) for r in samples if r[key]]
            if values:
                times[key] = {"n": len(values), **{
                    p: percentile(values, q) for p, q in (("p50", .50), ("p95", .95), ("p99", .99))}}
    return {
        "build": rows[0].get("build", "unknown"), "config": config, "warmup": warmup, "valid": len(samples), "excluded": invalid,
        "load_to_first_ms": number(rows[0], "frame_ms"),
        "startup": {k: number(rows[0], k) for k in rows[0] if k.endswith("_init_ms") and rows[0][k]},
        "cache_input": int(rows[0].get("cache_in", 0)),
        "untimed": untimed,
        "focus_missing": sum(r.get("focus_ready", "1") != "1" for r in rows),
        "stream_laps": len(samples) // max(1, int(config.get("period", 1200))) if config["route"] == "stream" else 0,
        "over_33_ms": sum(number(r, "frame_ms") > 1000 / 30 for r in samples),
        "peaks": {k: max(int(r[k]) for r in rows) for k in
                  ("heap_bytes", "staging_bytes", "queued", "world_bytes", "texture_bytes", "table_bytes",
                   "growth_bytes", "deferred_bytes", "sparse_bytes", "uploaded_bytes", "rain_particles") if k in rows[0]},
        "times": times, "track": [tuple(r.get(k) for k in track_fields) for r in rows],
        "sdk": {k: rows[-1][k] or None for k in ("sdk_rendered", "sdk_presented")},
    }


def compare(before, after, metric, *, same_program=False):
    runs = before + after
    if len(before) != len(after) or not before:
        raise ValueError("expected paired runs")
    for run in runs:
        for key in ("build", "config", "warmup", "valid", "track"):
            if run[key] != before[0][key]:
                raise ValueError(f"incompatible runs ({key})")
    config = before[0]["config"]
    refusal = []
    if same_program:
        refusal.append("same executable, baseline variation only")
    if any(r["untimed"] for r in runs):
        refusal.append("missing GPU timestamps")
    if config["route"] == "stream" and metric != "stream":
        refusal.append("use the stream metric for town round trips")
    if not all(k in config for k in WORKLOAD):
        refusal.append("incomplete workload metadata")
    if any(r["focus_missing"] for r in runs):
        refusal.append("a camera tile was not ready on arrival")
    if metric == "stream" and (config["route"] != "stream" or config.get("period") != "1200" or
                               any(r["stream_laps"] < 10 for r in runs)):
        refusal.append("need ten complete 1200-frame town round trips per run")
    if before[0]["build"] != "Release":
        refusal.append("not a release build")
    if config["software"] != "0" or config["discrete"] != "1":
        refusal.append("no discrete GPU")
    if config["validation"] != "0" or config["detail"] != "0":
        refusal.append("validation or extra instrumentation enabled")
    if any(r["excluded"] or r["warmup"] < 120 or r["valid"] < 1200 for r in runs):
        refusal.append("invalid, captured or insufficient samples")
    if len(before) < 5:
        refusal.append("need at least five paired runs")
    if config["vsync"] != "0" or config["fg_request"] != "1" or config["fsr_fg_request"] != "0":
        refusal.append("frame pacing or generation is enabled")
    if config["power"].strip().casefold() in ("", "unknown"):
        refusal.append("missing power profile")
    key, quantile = ("gpu_ms", "p95") if metric == "gpu" else ("frame_ms", "p99")
    def score(run):
        return run["times"][key][quantile]
    if refusal and not all(key in r["times"] for r in runs):
        return {"status": "unmeasured", "reasons": refusal}
    base = [score(r) for r in before]
    if min(base) <= 0 or min(score(r) for r in after) <= 0:
        raise ValueError("non-positive sample")
    noise = (max(base) - min(base)) / median(base)
    if refusal:
        report = {"status": "unmeasured", "reasons": refusal}
        if len(base) > 1:
            report.update(metric=[key, quantile], baseline_range_fraction=noise)
        return report
    gains = [1 - score(b) / score(a) for a, b in zip(before, after)]
    gain = median(gains)
    passed = gain >= .05 and gain > noise and sum(g > 0 for g in gains) >= math.ceil(.8 * len(gains))
    status = "pass" if passed else "regression" if -gain > max(.03, noise) else "inconclusive"
    return {"status": status, "metric": [key, quantile], "gains": gains,
            "median_gain": gain, "baseline_range_fraction": noise}


def overhead(basic, detailed):
    expected = {**basic["config"], "detail": "1"}
    if basic["config"]["detail"] != "0" or detailed["config"] != expected:
        raise ValueError("expected the same workload with extra timestamps off, then on")
    for key in ("build", "warmup", "valid", "track"):
        if basic[key] != detailed[key]:
            raise ValueError(f"unmatched profiles ({key})")
    if not basic["warmup"] or not basic["valid"] or any(
            r["excluded"] or r["untimed"] for r in (basic, detailed)):
        raise ValueError("use warmed runs without captures or invalid samples")
    measures = {}
    for key in ("gpu_ms", "record_ms", "frame_ms"):
        a = basic["times"][key]["p50"]
        b = detailed["times"][key]["p50"]
        measures[key] = {"basic": a, "detailed": b, "delta": b - a}
    return {"metric": "p50", "frames": basic["valid"], "software": expected["software"] == "1",
            "times": measures}


def pixels(left, right):
    from PIL import Image, ImageChops
    with Image.open(left) as a, Image.open(right) as b:
        if a.size != b.size:
            raise ValueError("output resolution changed")
        diffs = ImageChops.difference(a.convert("RGBA"), b.convert("RGBA")).split()
        mask = diffs[0]
        for channel in diffs[1:]:
            mask = ImageChops.lighter(mask, channel)
        return {"pixels": a.width * a.height - mask.histogram()[0],
                "max_error": mask.getextrema()[1], "bounds": mask.getbbox()}


def run(exe, path, args):
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.exists() or path.with_suffix(".log").exists():
        raise ValueError(f"choose a new output, {path} exists")
    with path.with_suffix(".log").open("w", encoding="utf-8") as log:
        subprocess.run([exe.resolve(), "--gpu-benchmark", path.resolve(), *args],
                       stdout=log, stderr=subprocess.STDOUT, check=True,
                       env={**os.environ, "VK_LAYER_VALIDATE_SYNC": "1"})
    return read(path)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    summary = commands.add_parser("summary")
    summary.add_argument("csv", type=Path)
    cost = commands.add_parser("overhead", help="measure optional timestamp overhead from two warmed runs")
    cost.add_argument("basic", type=Path)
    cost.add_argument("detailed", type=Path)
    image = commands.add_parser("image")
    image.add_argument("before", type=Path)
    image.add_argument("after", type=Path)
    test = commands.add_parser("compare", help="alternate executables and gate paired runs")
    test.add_argument("--capture-frame", type=int, action="append", dest="capture_frames",
                      help="check this frame count before timing (repeatable, default 1)")
    test.add_argument("--metric", choices=("gpu", "stream"), default="gpu")
    test.add_argument("--rounds", type=int, default=5)
    test.add_argument("before", type=Path)
    test.add_argument("after", type=Path)
    test.add_argument("out", type=Path)
    test.add_argument("args", nargs=argparse.REMAINDER)
    options = parser.parse_args()
    if options.action == "image":
        diff = pixels(options.before, options.after)
        print(json.dumps(diff))
        return int(bool(diff["pixels"]))
    if options.action == "overhead":
        print(json.dumps(overhead(read(options.basic), read(options.detailed)), indent=2))
        return 0
    if options.action == "summary":
        report = read(options.csv)
        del report["track"]
        print(json.dumps(report, indent=2))
        return 0
    if (options.out / "comparison.json").exists():
        parser.error("choose a new results directory")
    if not 1 <= options.rounds <= 100:
        parser.error("rounds must be in [1,100]")
    args = options.args
    if args and args[0] == "--":
        args = args[1:]
    if "--gpu-benchmark" in args or "--gpu-capture" in args:
        parser.error("use a separate correctness run for captures")
    options.capture_frames = options.capture_frames or [1]
    if not all(0 < i <= 100000 for i in options.capture_frames):
        parser.error("capture frame counts must be in [1,100000]")
    if options.metric == "stream" and "--gpu-frames" not in args:
        args = [*args, "--gpu-frames", "12000"]
    # Preflight runs also warm the caches. Never include capture stalls in a
    # timed pair. Preserve the supplied workload except for sample length.
    checks = {}
    for count in dict.fromkeys(options.capture_frames):
        images = []
        for name in ("before", "after"):
            dest = options.out / f"{name}-check-{count}.csv"
            image = dest.with_suffix(".png").resolve()
            if image.exists():
                raise ValueError(f"choose a new output, {image} exists")
            run(getattr(options, name), dest, [*args, "--gpu-validate", "--gpu-warmup", "0",
                "--gpu-frames", str(count), "--gpu-capture", str(image)])
            images.append(image)
        checks[count] = pixels(*images)
        if checks[count]["pixels"]:
            result = {"status": "image mismatch", "images": checks}
            (options.out / "comparison.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
            print(json.dumps(result))
            return 1
    runs = {"before": [], "after": []}
    for index in range(options.rounds):
        for name in (list(runs) if index % 2 == 0 else reversed(runs)):
            dest = options.out / f"{name}-{index}.csv"
            runs[name].append(run(getattr(options, name), dest, args))
    result = compare(runs["before"], runs["after"], options.metric,
                     same_program=options.before.samefile(options.after))
    result["images"] = checks
    data = json.dumps(result, indent=2)
    (options.out / "comparison.json").write_text(data + "\n", encoding="utf-8")
    print(data)
    return 0 if result["status"] == "pass" else 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
