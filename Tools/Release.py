"""Stage a CMake install, smoke-test it and verify a reproducible ZIP layout."""

import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import subprocess
import tempfile
import zipfile


MANIFEST = "release.json"


def record(data):
    return {"bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}


def entry(name, executable):
    info = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
    info.create_system = 3
    info.external_attr = (0o100755 if executable else 0o100644) << 16
    info.compress_type = zipfile.ZIP_DEFLATED
    return info


def verify(path):
    with zipfile.ZipFile(path) as archive:
        manifest = json.loads(archive.read(MANIFEST))
        if manifest["format"] != 1 or not manifest["files"]:
            raise ValueError("Unsupported or empty manifest")
        names = archive.namelist()
        expected = set(manifest["files"]) | {MANIFEST}
        if set(names) != expected or len({name.casefold() for name in names}) != len(names):
            raise ValueError("Missing, unexpected or duplicate file")
        for name, expected_record in manifest["files"].items():
            item = PurePosixPath(name)
            if (not item.parts or item.is_absolute() or ".." in item.parts or ":" in name
                    or "\\" in name or item.as_posix() != name or name == MANIFEST):
                raise ValueError(f"Invalid path {name}")
            if record(archive.read(name)) != expected_record:
                raise ValueError(f"Damaged file {name}")
    print(f"Verified {len(names) - 1} files in {path}")


def package(root, output):
    files = {}
    with zipfile.ZipFile(output, "w") as archive:
        for path in sorted(root.rglob("*")):
            if path.is_symlink():
                raise ValueError(f"Unexpected link {path}")
            if not path.is_file():
                continue
            name = path.relative_to(root).as_posix()
            if name == MANIFEST:
                raise ValueError(f"Reserved name {name}")
            data = path.read_bytes()
            files[name] = record(data)
            archive.writestr(entry(name, bool(path.stat().st_mode & 0o111)), data)
        manifest = {"format": 1, "files": files}
        archive.writestr(entry(MANIFEST, False), json.dumps(manifest, sort_keys=True, indent=2) + "\n")
    verify(output)


def tool(folder, name):
    return folder / (name + (".exe" if os.name == "nt" else ""))


def smoke(folder, gpu):
    for guide in ("Physics", "PhysicsTelemetry", "Destruction", "PhysicsRoadmap"):
        if not (folder / "Docs" / (guide + ".md")).is_file():
            raise ValueError(f"Missing installed guide {guide}.md")
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy")
    for app, args in (("bEngineEditor", ["--smoke-test"]),
                      ("bEngineBenchmark", ["--quick"]),
                      ("bEngineDestruction", ["--smoke-test"]),
                      ("bEngineServer", ["--compact", "--port", "0", "--ticks", "3"])):
        subprocess.run([tool(folder, app), *args], cwd=folder, env=env, check=True, timeout=120)
    server = tool(folder, "bEngineMCP")
    if server.exists():
        def request(index, method, **params):
            msg = {"jsonrpc": "2.0", "method": method, "params": params}
            if index:
                msg["id"] = index
            return json.dumps(msg) + "\n"

        messages = (request(1, "initialize", protocolVersion="2025-11-25", capabilities={},
                            clientInfo={"name": "release", "version": "1"})
                    + request(None, "notifications/initialized")
                    + request(2, "prompts/list")
                    + request(3, "tools/call", name="scene_preview", arguments={"path": "Lantern.beprefab"})
                    + request(4, "tools/call", name="wall_test", arguments={"case": "impact"})
                    + request(5, "tools/call", name="wall_replay", arguments={"workers": 2})
                    + request(6, "tools/call", name="wall_test", arguments={"case": "room", "diagnostics": True})
                    + request(7, "tools/call", name="wall_observe", arguments={"step": 240}))
        response = subprocess.run([server, "--project", folder / "Assets", "--read-only"],
                                  input=messages, stdout=subprocess.PIPE, check=True, timeout=30, encoding="utf-8")
        init, skills, preview, wall, replay, room, pin = [json.loads(line)["result"] for line in response.stdout.splitlines()]
        if (init["serverInfo"]["name"] != "bengine" or preview["isError"] or
                not wall["structuredContent"]["passed"] or not replay["structuredContent"]["matched"] or
                not room["structuredContent"]["passed"] or
                pin["structuredContent"]["actor"]["rise"]["tag"] != "7001" or
                pin["structuredContent"]["diagnostics"]["step"] != 240 or
                preview["content"][1]["mimeType"] != "image/png" or len(skills["prompts"]) != 4):
            raise ValueError("Installed MCP server failed its smoke test")
        for skill in skills["prompts"]:
            if not (folder / ".agents/skills" / skill["name"] / "SKILL.md").is_file():
                raise ValueError("Missing installed skill")
        test = subprocess.run([server, "--project", folder / "Assets", "--test", folder / "Tests/Collect.json"],
                              stdout=subprocess.PIPE, check=True, timeout=120)
        result = json.loads(test.stdout)
        if not result["passed"] or result["state"]["variables"]["loot"] != 2:
            raise ValueError("Installed player scenario failed")
        print("Verified the installed MCP server, skills, preview, wall replay and player scenario")
    if gpu:
        subprocess.run([tool(folder, "bEngineWorldSandbox"), "--smoke-test"],
                       cwd=folder, check=True, timeout=150)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, nargs="?")
    parser.add_argument("output", type=Path, nargs="?")
    parser.add_argument("--assets", type=Path, help="Cook a game directory into Content.bepack")
    parser.add_argument("--pcm", action="store_true", help="Pre-decode packed sound effects")
    parser.add_argument("--smoke", action="store_true", help="Run the installed editor, benchmark, server and optional MCP tools")
    parser.add_argument("--gpu", action="store_true", help="Also run the installed Vulkan town")
    parser.add_argument("--verify", type=Path, help="Check a ZIP without extracting it")
    args = parser.parse_args()
    if args.verify:
        verify(args.verify)
        return
    if not args.build or not args.output or args.output.suffix.lower() != ".zip":
        parser.error("Expected BUILD OUTPUT.zip or --verify FILE.zip")
    if args.pcm and not args.assets:
        parser.error("--pcm requires --assets")
    target = args.output.resolve()
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent, prefix="release-") as temp:
        root = Path(temp) / "install"
        subprocess.run(["cmake", "--install", args.build.resolve(), "--prefix", root], check=True)
        for license_file in ("bEngine.txt", "bEngine-NOTICE.txt"):
            if not (root / "Licenses" / license_file).is_file():
                raise ValueError(f"Missing {license_file}")
        if args.assets:
            assets = args.assets.resolve()
            if assets in root.parents or assets in target.parents:
                parser.error("Keep the staging area and output outside the input assets")
            cmd = [tool(root, "bEnginePack"), assets, root / "Content.bepack"]
            subprocess.run(cmd + (["--pcm"] if args.pcm else []), check=True)
        if args.smoke or args.gpu:
            smoke(root, args.gpu)
        archive = Path(temp) / target.name
        package(root, archive)
        os.replace(archive, target)
    print(target)


if __name__ == "__main__":
    main()
