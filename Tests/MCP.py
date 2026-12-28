"""Black-box MCP contract tests. Only the Python standard library is required."""

import base64
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import unittest

SERVER, ROOT = map(Path, sys.argv[1:3])
ASSETS = ROOT / "Samples/World/Assets"
LAMP = "Lantern.beprefab"
SCRIPT = "Town.be"
BOX = {"materials": [{"name": "Jade"}], "parts": [{"body": 2, "position": [0, 3, 0]}]}
VERSION = "2025-11-25"


class MCP(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = shutil.copytree(ASSETS, Path(temp.name) / "测试 project")
        self.start()

    def start(self, *args, version=VERSION):
        p = subprocess.Popen([SERVER, "--project", self.root, *args],
                             stdin=subprocess.PIPE, stdout=subprocess.PIPE, encoding="utf-8")
        self.process = p

        def stop():
            p.stdin.close()
            try:
                self.assertEqual(p.wait(timeout=8), 0)
            finally:
                p.stdout.close()
                if p.poll() is None:
                    p.kill()
                    p.wait()

        self.addCleanup(stop)
        self.serial = 0
        self.assertIn("error", self.request("tools/list"))
        data = self.request("initialize", protocolVersion=version, capabilities={},
                            clientInfo={"name": "bEngine-tests", "version": "1"})["result"]
        self.assertEqual(data["protocolVersion"], "2024-11-05" if version == "2024-11-05" else VERSION)
        self.assertEqual(set(data["capabilities"]), {"tools", "resources", "prompts"})
        self.send({"jsonrpc": "2.0", "method": "notifications/initialized"})
        self.tools = {item["name"]: item for item in self.request("tools/list")["result"]["tools"]}

    def send(self, obj):
        self.process.stdin.write((obj if isinstance(obj, str) else json.dumps(obj)) + "\n")
        self.process.stdin.flush()

    def receive(self):
        msg = json.loads(self.process.stdout.readline())
        self.assertEqual(msg["jsonrpc"], "2.0")
        return msg

    def request(self, method, **params):
        self.serial += 1
        self.send({"id": self.serial, "jsonrpc": "2.0", "method": method, "params": params})
        response = self.receive()
        self.assertEqual(response["id"], self.serial)
        return response

    def tool(self, name, **args):
        return self.request("tools/call", name=name, arguments=args)["result"]

    def call(self, name, **args):
        data = self.tool(name, **args)
        self.assertFalse(data["isError"], data["content"][0])
        self.assertEqual(json.loads(data["content"][0]["text"]), data["structuredContent"])
        return data["structuredContent"]

    def rejected(self, name, **args):
        data = self.tool(name, **args)
        self.assertTrue(data["isError"], data)
        return data["content"][0]["text"]

    def test_protocol(self):
        self.assertEqual(len(self.tools), 28)
        self.assertTrue(self.tools["scene_preview"]["annotations"]["readOnlyHint"])
        self.assertTrue(self.tools["logic_write"]["annotations"]["destructiveHint"])
        for msg in ["{", "[" * 90 + "]" * 90, "x" * 1048577]:
            self.send(msg)
            self.assertEqual(self.receive()["error"]["code"], -32700)
        self.send({"jsonrpc": "2.0", "method": "notifications/cancelled"})
        self.assertEqual(self.request("ping")["result"], {})
        self.assertEqual(self.request("shell")["error"]["code"], -32601)
        self.assertEqual(self.request("tools/call", name="exec")["error"]["code"], -32602)
        self.rejected("project_inspect", unexpected=True)
        self.start(version="future")
        self.start(version="2024-11-05")
        self.assertNotIn("structuredContent", self.tool("project_inspect"))

    def test_skills_and_manifest(self):
        names = {"bengine-scene", "bengine-logic", "bengine-playtest", "bengine-player"}
        prompts = self.request("prompts/list")["result"]["prompts"]
        self.assertEqual({p["name"] for p in prompts}, names)
        resources = self.request("resources/list")["result"]["resources"]
        self.assertEqual(len(resources), len(names) + 1)
        self.assertEqual(self.request("resources/templates/list")["result"]["resourceTemplates"], [])
        for r in resources:
            text = self.request("resources/read", uri=r["uri"])["result"]["contents"][0]["text"]
            if r["name"] in names:
                skill = (ROOT / ".agents/skills" / r["name"] / "SKILL.md").read_text(encoding="utf-8")
                self.assertTrue(skill.startswith("---\nname: " + r["name"] + "\ndescription: "))
                self.assertEqual(skill.split("\n---\n")[1].strip(), text.strip())
                prompt = self.request("prompts/get", name=r["name"])["result"]
                self.assertEqual(prompt["messages"][0]["content"]["text"], text)
                self.assertTrue(prompt["description"])
            else:
                self.assertEqual(json.loads(text), self.call("project_inspect"))
        self.assertIn("error", self.request("resources/read", uri="file:///secret"))
        self.assertIn("error", self.request("prompts/get", name="unknown"))

    def test_scene(self):
        file = self.root / LAMP
        before = file.read_bytes()
        doc = self.call("scene_read", path=LAMP)
        self.assertEqual(len(doc["scene"]["parts"]), 5)
        args = dict(path=LAMP, expectedRevision=doc["revision"],
                    updates=[{"part": 0, "set": {"name": "塔座"}}, {"material": 1, "set": {"emission": 6}}])
        dry = self.call("scene_patch", **args, dryRun=True)
        self.assertFalse(dry["written"])
        self.assertEqual(dry["scene"]["parts"][0]["name"], "塔座")
        args["updates"].append({"part": 1, "set": {"parent": 4}})
        self.rejected("scene_patch", **args)
        args["updates"].pop()
        self.assertEqual(before, file.read_bytes())
        written = self.call("scene_patch", **args)
        self.assertTrue(written["written"])
        self.assertEqual(self.call("scene_read", path=LAMP)["scene"], dry["scene"])
        self.assertIn("conflict", self.rejected("scene_patch", **args))
        file.write_bytes(before + b"\n")
        self.rejected("project_undo", path=LAMP, expectedRevision=written["revision"])
        self.assertEqual(before + b"\n", file.read_bytes())
        file.write_bytes(before)
        self.call("scene_patch", **args)
        self.call("project_undo", path=LAMP, expectedRevision=written["revision"])
        self.assertEqual(file.read_bytes(), before)

    def test_drop_and_preview(self):
        name = "箱子.beprefab"
        saved = self.call("scene_write", path=name, expectedRevision="new", scene=BOX)
        self.rejected("scene_write", path=name, expectedRevision="new", scene=BOX)
        self.assertEqual(self.call("scene_preview", scene=BOX, image=False)["parts"][0]["position"][1], 3)
        result = self.tool("scene_preview", path=name, steps=120)
        data = result["structuredContent"]
        self.assertFalse(data["contactOverflow"])
        self.assertEqual(data["bodiesIncludingGround"], 2)
        self.assertAlmostEqual(data["parts"][0]["position"][1], .5, delta=.05)
        image = result["content"][1]
        self.assertEqual(image["mimeType"], "image/png")
        png = base64.b64decode(image["data"], validate=True)
        self.assertEqual(png[:8], b"\x89PNG\r\n\x1a\n")
        self.assertEqual(struct.unpack(">II", png[16:24]), (640, 480))
        self.assertIn(b"IEND", png[-16:])
        for i in range(18):
            other = f"other{i}.be"
            (self.root / other).write_text("on test\nend")
            self.call("logic_read", path=other)
        self.assertTrue(self.call("project_undo", path=name, expectedRevision=saved["revision"])["removed"])
        self.assertFalse((self.root / name).exists())
        for part in [{"x": 1}, {"scale": [0, 1, 1]}, {"material": -1}, {"body": 1.5},
                     {"rotation": [0, 0, 0, 0]}, {"mesh": "../secret"}, {"visible": "false"}]:
            self.rejected("scene_write", path=name, expectedRevision="new", scene=dict(BOX, parts=[part]))
        self.rejected("scene_preview", scene=BOX, steps=601)
        self.rejected("scene_preview", scene=BOX, path=LAMP)
        self.assertFalse((self.root / name).exists())

    def test_script(self):
        doc = self.call("logic_read", path=SCRIPT)
        checks = dict(events=[{"name": "take", "value": 1}] * 2, expect=[{"name": "loot", "value": 2}])
        result = self.call("logic_test", path=SCRIPT, **checks)
        self.assertEqual(result["signals"], [{"eventIndex": 1, "name": "investigate", "value": .5}])
        args = dict(path=SCRIPT, expectedRevision=doc["revision"])
        self.assertIn("Line 2", self.rejected("logic_write", **args, source="on take\n bad x 1\nend"))
        source = "on take\n add loot 3\nend\n"
        self.rejected("logic_write", source=source, **args, **checks)
        self.assertEqual(doc, self.call("logic_read", path=SCRIPT))
        checks["expect"][0]["value"] = 6
        changed = self.call("logic_write", source=source, **args, **checks)
        self.assertEqual(self.call("logic_test", path=SCRIPT, **checks)["variables"]["loot"], 6)
        self.call("project_undo", path=SCRIPT, expectedRevision=changed["revision"])
        self.assertEqual(self.call("logic_read", path=SCRIPT)["source"], doc["source"])
        self.rejected("logic_test", path=SCRIPT, source=source)
        self.rejected("logic_test", source=source, events=[{"name": "take", "value": True}])

    def test_scope(self):
        outside = self.root.parent / "other.be"
        outside.write_text("on test\nend\n")
        (self.root / "file.txt").write_text("hidden")
        self.assertEqual(self.call("project_inspect")["files"], [LAMP, SCRIPT])
        for path in ("../other.be", "C:/outside.be", str(outside), "foo\\..\\other.be",
                     ".hidden.be", "NUL.be", "unknown/file.be", "a.be:stream.be", "bad\0.be", "a.dll", LAMP):
            self.rejected("logic_read", path=path)
            self.rejected("logic_write", path=path, expectedRevision="new", source="on tick\nend")
        os.link(outside, self.root / "linked.be")
        self.rejected("logic_read", path="linked.be")
        if os.name != "nt":
            (self.root / "link").symlink_to(self.root.parent, target_is_directory=True)
            (self.root / "trap.be").symlink_to(outside)
            (self.root / "escape.be.mcp-tmp").symlink_to(outside)
            self.rejected("logic_read", path="link/other.be")
            self.rejected("logic_read", path="trap.be")
            self.rejected("logic_write", path="escape.be", expectedRevision="new", source="on tick\nend")
        self.assertEqual(outside.read_text(), "on test\nend\n")
        self.start("--read-only")
        self.assertTrue(self.call("project_inspect")["readOnly"])
        for name in ("project_undo", "scene_write", "scene_patch", "logic_write"):
            self.assertNotIn(name, self.tools)
            self.assertIn("error", self.request("tools/call", name=name))
        self.call("scene_read", path=LAMP)
        self.call("logic_test", path=SCRIPT)

    def test_configuration(self):
        self.assertNotEqual(subprocess.run([SERVER], capture_output=True).returncode, 0)
        args = [SERVER, "--project", self.root, "--read-only", "--print-config"]
        entry = json.loads(subprocess.check_output([*args, "json"]))["mcpServers"]["bengine"]
        self.assertTrue(Path(entry["command"]).samefile(SERVER))
        self.assertEqual(entry["args"][::2], ["--project", "--read-only"])
        self.assertTrue(Path(entry["args"][1]).samefile(self.root))
        toml = subprocess.check_output([*args, "codex"]).decode()
        self.assertIn("[mcp_servers.bengine]", toml)
        self.assertEqual(json.loads(toml.split("args = ")[1]), entry["args"])

    def test_player_controls(self):
        self.start("--read-only")
        self.assertEqual(len(self.tools), 24)
        self.rejected("player_observe")
        self.rejected("player_retest")
        initial = self.call("player_start", script=SCRIPT)
        self.assertFalse(initial["live"])
        self.assertIsNone(initial["target"])
        door = initial["visible"][0]
        self.assertEqual(door["kind"], "door")
        self.assertFalse(door["inReach"])
        for args in ({"ticks": 151}, {"yaw": 181}, {"move": [1, -2]}, {"move": [1]},
                     {"teleport": True}, {"expectedId": door["id"]}, {"action": "open", "expectedId": 1}):
            self.rejected("player_input", **args)
        self.rejected("player_goal", kind="enter", id="18446744073709551616")
        self.rejected("player_start", script="../Town.be")
        for step in ({}, {"input": {}, "goal": {"kind": "enter"}}, {"goal": {"kind": "enter", "id": "0"}}):
            self.rejected("player_test", steps=[{"input": {}}, step])
        view = self.tool("player_observe")
        self.assertEqual(view["structuredContent"], initial)
        image = view["content"][1]
        self.assertEqual(image["mimeType"], "image/png")
        png = base64.b64decode(image["data"], validate=True)
        self.assertEqual(struct.unpack(">II", png[16:24]), (640, 480))
        self.assertEqual(self.call("player_goal", kind="collect", ticks=1)["outcome"], "tick_budget")
        reached = self.call("player_goal", kind="approach", id=door["id"])
        self.assertEqual(reached["state"]["target"], door["id"])
        wrong = self.call("player_input", action="break", expectedId="1")
        self.assertEqual(wrong["outcome"], "wrong_target")
        self.assertFalse(wrong["state"]["visible"][0]["broken"])
        opened = self.call("player_input", action="open", expectedId=door["id"])
        self.assertEqual(opened["outcome"], "accepted")
        self.assertEqual(self.call("player_goal", kind="enter", id=door["id"])["outcome"], "reached")
        self.assertEqual(self.call("player_goal", kind="collect")["hand"], 1)
        live = self.call("player_clock", live=True)
        self.rejected("player_replay")
        time.sleep(.25)
        paused = self.call("player_clock", live=False)
        self.assertGreater(paused["tick"], live["tick"])
        time.sleep(.08)
        self.assertEqual(paused, self.call("player_observe", image=False))
        idle = self.call("player_trace", offset=live["tick"])["frames"]
        self.assertTrue(all(f["input"]["move"] == [0, 0] and "action" not in f["input"] for f in idle))
        self.assertEqual((self.root / SCRIPT).read_bytes(), (ASSETS / SCRIPT).read_bytes())

    def test_player_retest(self):
        case = dict(script=SCRIPT, steps=[
            {"expect": {"hand": 0, "grounded": True}},
            {"goal": {"kind": "collect"}, "expect": {"hand": 1, "minDisplacement": 4,
                                                       "variables": [{"name": "loot", "value": 2}]}},
            {"input": {"action": "store"}, "expect": {"hand": 0}},
        ])
        failure = self.tool("player_test", **case)
        self.assertFalse(failure["isError"])
        self.assertEqual(failure["content"][1]["mimeType"], "image/png")
        result = failure["structuredContent"]
        self.assertFalse(result["passed"])
        state = result["state"]
        tick = state["tick"]
        self.assertEqual(result["failure"], dict(step=1, tick=tick, field="loot", expected=2, actual=1))
        self.assertEqual(len(result["steps"]), 2)
        self.assertEqual([a["action"] for a in result["steps"][1]["actions"]], ["open", "close", "open", "take"])
        trace = self.call("player_trace", offset=tick-2, limit=2)
        self.assertEqual(trace["total"], tick)
        self.assertEqual([f["tick"] for f in trace["frames"]], [tick-1, tick])
        self.assertEqual(trace["frames"][-1]["picked"], state["target"])
        doc = self.call("logic_read", path=SCRIPT)
        source = doc["source"].replace("add loot $value", "add loot 2")
        write = self.call("logic_write", path=SCRIPT, expectedRevision=doc["revision"], source=source)
        replay = self.call("player_replay")
        self.assertTrue(replay["matched"])
        self.assertEqual(replay["state"], state)
        self.assertEqual(self.call("player_observe", image=False), state)
        fresh = self.call("player_retest")
        self.assertTrue(fresh["passed"], fresh)
        self.assertEqual(fresh["state"]["scriptRevision"], write["revision"])
        self.assertEqual(fresh["state"]["hand"], 0)
        self.assertEqual(fresh["state"]["variables"]["loot"], 2)

        # A client may issue the same goal after a tick budget interrupted
        # the crossing or the pickup. Derive the boundaries from the run.
        actions = result["steps"][1]["actions"]
        for stop in (actions[1]["tick"]-1, actions[-1]["tick"]-1):
            resumed = self.call("player_test", steps=[
                {"goal": {"kind": "collect", "ticks": stop}, "expect": {"outcome": "tick_budget"}},
                {"goal": {"kind": "collect"}, "expect": {"hand": 1}},
            ])
            self.assertTrue(resumed["passed"], resumed)

    def test_player_runtime_error(self):
        (self.root / SCRIPT).write_text("on tick\n clamp power 2 1\nend\n")
        result = self.tool("player_test", script=SCRIPT, steps=[{"input": {}}], failureImage=False)
        self.assertFalse(result["isError"])
        self.assertEqual(len(result["content"]), 1)
        failed = result["structuredContent"]
        self.assertFalse(failed["passed"])
        self.assertEqual(failed["failure"]["tick"], 1)
        self.assertEqual(failed["state"]["faultTick"], 1)
        self.assertIn("Inverted clamp", failed["failure"]["actual"])
        self.rejected("player_replay")
        self.rejected("player_clock", live=True)
        self.assertEqual(self.call("player_trace")["total"], 0)
        (self.root / SCRIPT).write_text("on tick\n emit ok 1\nend\n")
        self.assertTrue(self.call("player_retest")["passed"])
        status = self.call("player_test", script=SCRIPT, steps=[{"input": {}, "expect": {"signal": "ok"}}])
        self.assertTrue(status["passed"])
        self.assertEqual(status["steps"][0]["signals"], [dict(name="ok", tick=1, value=1)])

    def test_player_cli_errors(self):
        path = self.root.parent / "case.json"
        for case, code in (({"steps": []}, 1), ({"steps": [{"input": {"action": "open"}}]}, 2)):
            path.write_text(json.dumps(case))
            test = subprocess.run([SERVER, "--project", self.root, "--test", path], capture_output=True, timeout=60)
            self.assertEqual(test.returncode, code, test.stderr)
            if code == 2:
                self.assertEqual(json.loads(test.stdout)["failure"]["actual"], "no_target")

    def test_wall_trials(self):
        self.start("--read-only")
        self.rejected("wall_observe")
        self.rejected("wall_replay")
        self.rejected("wall_test", case="unknown")
        for case in ("determinism", "supports", "knockdown", "impact"):
            run = self.call("wall_test", case=case)
            self.assertTrue(run["passed"], run["reason"])
            self.assertTrue(self.call("wall_replay")["matched"])
            if case == "supports":
                self.assertEqual([(e["step"], e["anchors"]) for e in run["events"]], [(12, 2), (58, 1), (108, 0)])
                self.assertEqual(self.call("wall_observe", step=107)["supported"], 41)
                self.assertEqual(run["groups"][-1]["cells"], list(range(8, 48)))
            if case == "knockdown":
                actor = run["actor"]
                steps = [actor[k] for k in ("knocked", "blocked", "restarted", "stood")]
                self.assertTrue(0 < steps[0] < steps[1] < steps[2] < steps[3])
                self.assertTrue(actor["standing"])
                blocked = self.call("wall_observe", step=steps[1])["actor"]
                self.assertFalse(blocked["recovering"])
                self.assertEqual(blocked["stood"], 0)
        self.assertEqual(run["events"][0]["detached"], [[20]])
        self.assertTrue(run["groups"][0]["grounded"])
        self.assertTrue(self.call("wall_replay", workers=2)["matched"])
        self.assertFalse(self.call("wall_observe", step=1)["broken"])
        frame = self.tool("wall_observe", step=30, preview=True)
        png = base64.b64decode(frame["content"][1]["data"])
        self.assertEqual(struct.unpack(">II", png[16:24]), (800, 450))
        state = frame["structuredContent"]
        self.assertEqual(len(state["bonds"]), 84)
        self.assertEqual(len(state["cells"]), 48)
        self.assertFalse(state["cells"][20]["attached"])
        bond = next(b for b in state["bonds"] if b["a"] == 20 and b["broken"])
        diff = self.call("wall_replay", override={"bond": bond["id"], "strength": 1000})["difference"]
        self.assertEqual((diff["step"], diff["cell"]), (2, 20))
        self.assertNotEqual(diff["expected"], diff["actual"])
        self.assertTrue(self.call("wall_replay")["matched"])
        self.rejected("wall_observe", step=121)
        self.rejected("wall_replay", override={"bond": 84, "strength": 1})

    def test_wall_diagnostics(self):
        self.start("--read-only")
        self.rejected("wall_test", case="impact", liftStep=40)
        self.rejected("wall_test", case="cascade", splitsPerStep=0)
        shot = self.call("wall_test", case="impact", diagnostics=True)
        self.assertTrue(shot["passed"], shot["reason"])
        frame = self.call("wall_observe", step=2)
        self.assertEqual(frame["performance"]["samples"], 2)
        self.assertTrue(frame["performance"]["traced"])
        trace = frame["diagnostics"]
        self.assertEqual(trace["step"], 2)
        self.assertTrue(trace["contacts"] and trace["bodies"] and trace["corrections"])
        self.assertGreater(trace["energyJ"]["before"], 0)
        self.assertEqual(trace["fractures"][0]["broken"], shot["firstFailure"]["bonds"])
        self.assertIn("returnedNs", trace["corrections"][0])
        self.assertGreater(trace["contacts"][0]["estimatedNs"], 0)
        self.assertIsNone(shot["performance"]["firstViolation"])
        self.assertEqual(shot["performance"]["overflowSteps"], 0)
        self.assertGreaterEqual(shot["performance"]["p99Ms"], shot["performance"]["p95Ms"])
        self.assertTrue(self.call("wall_replay", diagnostics=False, workers=4)["matched"])

        fatigue = self.call("wall_test", case="fatigue")
        self.assertEqual(fatigue["firstFailure"]["step"], 49)
        self.assertNotIn("diagnostics", self.call("wall_observe", step=25))
        state = self.call("wall_observe", step=1)
        i = state["damage"][0]["bond"]
        self.assertTrue(0 < state["bonds"][i]["damage"] < 1)
        changed = self.call("wall_replay", override={"bond": i, "strength": 120})
        self.assertEqual(changed["difference"]["step"], 1)
        self.assertEqual(changed["difference"]["field"], f"damage[{i}]")
        original, replay = changed["reproduce"]
        self.assertEqual(original, fatigue["reproduce"])
        self.call(original["tool"], **original["arguments"])
        again = self.call(replay["tool"], **replay["arguments"])
        self.assertEqual(again["difference"], changed["difference"])
        hit = {"step": 1, "point": [.25, 1.25, 0], "impulse": [0, 0, 80]}
        wood = self.call("wall_run", wall="1/0/0", steps=10, hits=[hit], material="wood")
        self.assertEqual(wood["supported"], 47)
        self.assertTrue(wood["secondary"])
        brick = self.call("wall_run", wall="1/0/0", steps=10, hits=[hit], material="brick",
                          secondary=False, maxDebris=3, splitsPerStep=1)
        self.assertEqual(brick["supported"], 48)
        self.assertEqual(len(brick["damage"]), 4)
        self.assertFalse(brick["secondary"])

    def test_wall_room(self):
        self.start("--read-only")
        for case in ("cascade", "budget", "pressure", "room"):
            run = self.call("wall_test", case=case)
            self.assertTrue(run["passed"], run["reason"])
            self.assertTrue(self.call("wall_replay", workers=4)["matched"])
            self.assertEqual(sum(len(g["cells"]) for g in run["groups"]) + run["supported"], 48)
            self.assertTrue(any(e["sourceCell"] is not None for e in run["events"]))
            if case == "budget":
                self.assertTrue(run["pending"])
                self.assertEqual(run["stats"]["bodies"], 10)
                self.assertTrue(any(e["deferred"] for e in run["events"]))
            if case == "pressure":
                self.assertEqual(run["actor"]["rise"]["reason"], "pinned")
                self.assertFalse(run["actor"]["stood"])
        self.assertEqual(run["firstFailure"]["step"], 51)
        for step in (100, 150, 179, 180):
            frame = self.call("wall_observe", step=step)
            self.assertEqual(frame["members"][0]["released"], step >= 180)
            self.assertEqual(frame["members"][2]["parents"], ["7003", "7004"])
        actor = run["actor"]
        self.assertTrue(0 < actor["knocked"] < actor["blocked"] < actor["cleared"] <= actor["restarted"] < actor["stood"])
        blocked = self.call("wall_observe", step=actor["blocked"])["actor"]
        self.assertEqual(blocked["rise"]["reason"], "pinned")
        self.assertEqual(blocked["rise"]["tag"], "7001")
        self.assertGreaterEqual(blocked["rise"]["limb"], 0)
        self.assertEqual(blocked["cleared"], 0)
        self.assertIn("bracing", [e["phase"] for e in actor["events"]])
        diff = self.call("wall_replay", liftStep=0)["difference"]
        self.assertGreaterEqual(diff["step"], 270)
        self.assertEqual(self.call("wall_observe")["actor"]["stood"], actor["stood"])

    def test_wall_project(self):
        self.start("--read-only")
        walls = self.call("wall_list")["walls"]
        self.assertGreater(len(walls), 1)
        self.assertEqual(walls[0]["wall"], "1/0/0")
        part = walls[1]
        x, y, _ = part["size"]
        hit = {"step": 2, "point": [x/16, y*2.5/6, 0], "impulse": [0, 0, 160]}
        result = self.call("wall_run", wall=part["wall"], steps=60, hits=[hit, dict(hit, step=3)])
        self.assertEqual(result["wall"], part["wall"])
        self.assertEqual(result["events"][0]["detached"], [[20]])
        self.assertEqual(result["missed"], [2])
        self.assertEqual(self.call("wall_observe", step=2)["missed"], [])
        self.rejected("wall_run", wall="missing", steps=60, hits=[hit])
        for hits in ([dict(hit, step=10), hit], [dict(hit, step=61)], [dict(hit, impulse=[0, 0, 0])], [hit]*65):
            self.rejected("wall_run", wall=part["wall"], steps=60, hits=hits)
        self.assertEqual(self.call("wall_observe")["wall"], part["wall"])

    def test_town(self):
        self.rejected("town_step", ticks=30)
        initial = self.call("town_start", script=SCRIPT)
        door = initial["entrance"]
        self.assertIsInstance(door["id"], str)
        self.assertEqual(self.call("town_observe", id=door["id"])["feature"], door)
        self.rejected("town_act", id=int(door["id"]), action="open")
        self.rejected("town_step", ticks=301)
        self.assertTrue(self.call("town_route", to=door["position"])["reachable"])
        self.assertFalse(self.call("town_route", to=[0, 0, 0])["reachable"])
        for action, accepted in (("lock", True), ("open", False), ("unlock", True), ("open", True), ("break", True)):
            result = self.call("town_act", id=door["id"], action=action)
            self.assertEqual(result["accepted"], accepted, action)
        self.assertTrue(result["feature"]["broken"])
        self.assertEqual(result["signals"][0]["name"], "investigate")
        self.assertGreater(result["variables"]["alert"], .9)
        after = self.call("town_step", ticks=30)
        self.assertEqual(after["tick"], 35)
        self.assertNotEqual(initial["guard"]["position"], after["guard"]["position"])
        self.assertLess(after["variables"]["alert"], result["variables"]["alert"])
        self.assertEqual(self.call("town_start", script=SCRIPT), initial)
        stores = self.call("town_observe", kind="storage", limit=64)["features"]
        store = next(f for f in stores if f["items"] and not f["locked"])
        for action in ("open", "take", "store"):
            change = self.call("town_act", id=store["id"], action=action)
            self.assertTrue(change["accepted"])
            self.assertEqual(change["hand"], int(action == "take"))
        self.assertEqual(change["variables"]["loot"], 1)
        self.assertEqual(change["feature"]["items"], store["items"])


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]], verbosity=2)
