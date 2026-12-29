"""Regression gates must reject bad frame joins and unsupported comparisons."""
import csv
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools"))
import GpuRegression as gpu


def row(index):
    return {**dict.fromkeys(gpu.CONFIG + gpu.WORKLOAD, "0"), **{p + "_ms": "1" for p in gpu.PASSES},
            "frame": str(index), "version": "1", "submission": str(index + 1), "build": "Release",
            "discrete": "1", "fg_request": "1", "power": "AC", "generation": "1", "presented": "1",
            "timed": "1", "phase": "warmup" if index < 120 else "sample", "gpu_ms": "9",
            "frame_ms": "11", "hour": "15", "lights": "0", "captured": "0", "rejected": "0",
            "heap_bytes": "80", "world_bytes": "40", "queued": "0", "texture_bytes": "0",
            "table_bytes": "4", "staging_bytes": "5", "sdk_rendered": "", "sdk_presented": ""}


class Regression(unittest.TestCase):
    def parse(self, rows):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "trace.csv"
            with path.open("w", newline="", encoding="utf-8") as out:
                writer = csv.DictWriter(out, fieldnames=rows[0].keys())
                writer.writeheader()
                writer.writerows(rows)
            return gpu.read(path)

    def test_frames(self):
        rows = [row(i) for i in range(123)]
        rows[-1]["captured"] = "1"
        rows[-2].update(timed="0", gpu_ms="", **{p + "_ms": "" for p in gpu.PASSES})
        result = self.parse(rows)
        self.assertEqual((result["valid"], result["excluded"]), (1, 2))
        self.assertEqual(result["times"]["gpu_ms"]["p99"], 9)
        self.assertEqual(result["untimed"], 1)
        with self.assertRaises(ValueError):
            self.parse([{**rows[-2], "frame": "0", "submission": "1", "detail_ui_ms": "0.1"}])
        with self.assertRaises(ValueError):
            self.parse([{**row(0), "captured": "2"}])
        for key, value in (("gpu_ms", "nan"), ("submission", "2"), ("generation", "3"),
                           ("presented", "0"), ("rejected", "1"), ("width", "9"), ("Scene_ms", "5")):
            with self.subTest(key=key), self.assertRaises(ValueError):
                self.parse([row(0), row(1), {**row(2), key: value}])

    def test_overhead(self):
        rows = [{**row(i), "record_ms": "3"} for i in range(123)]
        basic = self.parse(rows)
        detailed = self.parse([{**r, "detail": "1", "record_ms": "4"} for r in rows])
        self.assertEqual(gpu.overhead(basic, detailed)["times"]["record_ms"]["delta"], 1)
        with self.assertRaises(ValueError):
            gpu.overhead(basic, basic)
        with self.assertRaises(ValueError):
            gpu.overhead(basic, {**detailed, "excluded": 1})

    def test_gate(self):
        run = self.parse([row(i) for i in range(1320)])
        baseline = [run] * 5
        def score(value, **fields):
            return {**run, "times": {"gpu_ms": {"p95": value}}, **fields}
        def status(candidate):
            return gpu.compare(baseline, candidate, "gpu")["status"]
        self.assertEqual(status([score(8)] * 4 + [run]), "pass")
        self.assertEqual(status([score(8)] * 3 + [run] * 2), "inconclusive")
        self.assertEqual(status([score(10)] * 5), "regression")
        self.assertEqual(status([score(8, excluded=1)] * 5), "unmeasured")
        self.assertEqual(status([score(8, focus_missing=1)] * 5), "unmeasured")
        self.assertEqual(status([score(8, untimed=1)] * 5), "unmeasured")
        repeated = gpu.compare(baseline, [score(7)] * 5, "gpu", same_program=True)
        self.assertEqual(repeated["status"], "unmeasured")
        self.assertEqual(repeated["baseline_range_fraction"], 0)
        staged = self.parse([{**row(i), "lod_triangles": "17"} for i in range(1320)])
        with self.assertRaisesRegex(ValueError, "track"):
            status([staged] * 5)
        self.assertEqual(gpu.compare(baseline, baseline, "stream")["status"], "unmeasured")
        stream = {**run, "stream_laps": 10, "config": {**run["config"], "period": "1200", "route": "stream"}}
        faster = {**stream, "times": {"frame_ms": {"p99": 9}}}
        self.assertEqual(gpu.compare([stream] * 5, [faster] * 5, "stream")["status"], "pass")
        self.assertEqual(gpu.compare([stream] * 5, [stream] * 5, "gpu")["status"], "unmeasured")
        one_lap = {**faster, "stream_laps": 1}
        self.assertEqual(gpu.compare([stream] * 5, [one_lap] * 5, "stream")["status"], "unmeasured")
        with self.assertRaises(ValueError):
            status([score(8, track=[])] * 5)
        for key, value in (("software", "1"), ("discrete", "0"), ("detail", "1"),
                           ("validation", "1"), ("power", "unknown"), ("fg_request", "2")):
            previous = run["config"][key]
            run["config"][key] = value
            self.assertEqual(status([score(6)] * 5), "unmeasured")
            run["config"][key] = previous
        noisy = [score(v) for v in (8, 9, 10, 9, 9)]
        self.assertEqual(gpu.compare(noisy, [score(8)] * 5, "gpu")["status"], "inconclusive")


if __name__ == "__main__":
    unittest.main()
