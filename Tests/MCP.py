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
        self.assertEqual(len(self.tools), 14)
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
        names = {"bengine-scene", "bengine-logic", "bengine-playtest"}
        prompts = self.request("prompts/list")["result"]["prompts"]
        self.assertEqual({p["name"] for p in prompts}, names)
        resources = self.request("resources/list")["result"]["resources"]
        self.assertEqual(len(resources), 4)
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
