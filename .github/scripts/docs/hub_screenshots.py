#!/usr/bin/env python3
"""Regenerate the TrussC Hub screenshots in docs/images/hub/.

Usage:
  python3 .github/scripts/docs/hub_screenshots.py --hub "<path to TrussC Hub binary>"

The Hub must be a build with MCP enabled so its tools answer at Control level. After
tools/build_mac.command, reconfigure its build folder:
  cmake -S tools/trusscli -B tools/trusscli/build -DTRUSSC_MCP_DEV=ON && cmake --build tools/trusscli/build
and pass tools/trusscli/bin/TrussC Hub.app/Contents/MacOS/TrussC Hub. The flag stays in that
build folder's cache, so switch it back afterwards for a normal Hub (-DTRUSSC_MCP_DEV=OFF, same commands).
It runs with a temporary HOME that holds the demo project (myApp/, created from
myApp/src next to this script) and a local clone of this TrussC commit, so the shots show neither
your recent projects nor paths with your user name. It drives the UI through the Hub's own MCP endpoint: widgets are found by label, so small
layout changes don't break the script. macOS only for now (the profiler samples on macOS).

The window must stay visible while the script runs: a covered window renders no frames.
"""
import argparse
import base64
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parents[3]
OUT = ROOT / "docs/images/hub"
PORT = 47899


def call(name, args=None, timeout=30):
    body = {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": name, "arguments": args or {}}}
    request = urllib.request.Request(f"http://127.0.0.1:{PORT}/mcp", json.dumps(body).encode(),
                                     {"Content-Type": "application/json"})
    reply = json.load(urllib.request.urlopen(request, timeout=timeout))
    if "error" in reply:
        raise RuntimeError(f"{name}: {reply['error']}")
    return reply["result"]["content"]


def text(name, args=None):
    content = call(name, args)
    return json.loads(content[0]["text"]) if content and content[0].get("type") == "text" else {}


def widgets():
    return text("tcx_imgui_get_widgets").get("widgets", [])


def matches_label(widget, label):
    # A "##name" id has no visible label; the widget list reports it under "id" instead.
    return widget.get("label") == label or widget.get("id") == label


def find(label, index=0, wait=30.0):
    deadline = time.time() + wait
    while time.time() < deadline:
        matches = [w for w in widgets() if matches_label(w, label)]
        matches.sort(key=lambda w: (w["rect"]["y"], w["rect"]["x"]))
        if len(matches) > index:
            return matches[index]
        time.sleep(0.5)
    raise RuntimeError(f"widget not found: {label}")


def click(label, index=0, wait=30.0, button=0):
    rect = find(label, index, wait)["rect"]
    call("tc_mouse_click", {"x": rect["x"] + rect["w"] / 2, "y": rect["y"] + rect["h"] / 2, "button": button})
    time.sleep(0.6)


def move_away():
    call("tc_mouse_move", {"x": 2, "y": 2})
    time.sleep(0.4)


def shot(name):
    move_away()
    content = call("tc_get_screenshot", {"format": "png"})
    for item in content:
        if item.get("type") == "image":
            OUT.mkdir(parents=True, exist_ok=True)
            (OUT / f"{name}.png").write_bytes(base64.b64decode(item["data"]))
            print("saved", OUT / f"{name}.png")
            return
    detail = "; ".join(item.get("text", "")[:200] for item in content if item.get("type") == "text")
    raise RuntimeError(f"screenshot failed for {name}: {detail or 'no image in reply'}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--hub", required=True)
    parser.add_argument("--profile-seconds", type=float, default=8)
    options = parser.parse_args()

    home = pathlib.Path(tempfile.mkdtemp(prefix="hub-shots-"))
    env = dict(os.environ, HOME=str(home), TRUSSC_MCP_PORT=str(PORT))
    # A local clone of this commit (objects shared, nothing downloaded) rather than a link: the Hub
    # resolves links, which would show this checkout's real path instead of ~/TrussC.
    subprocess.run(["git", "clone", "-q", "--shared", str(ROOT), str(home / "TrussC")], check=True)
    subprocess.run(["git", "-C", str(home / "TrussC"), "checkout", "-q", "--detach",
                    subprocess.run(["git", "-C", str(ROOT), "rev-parse", "HEAD"], check=True,
                                   capture_output=True, text=True, encoding='utf-8').stdout.strip()], check=True)
    shdc = ROOT / "core/tools/sokol-shdc"
    if shdc.is_dir():  # reuse the shader compiler this checkout already has instead of fetching it
        shutil.copytree(shdc, home / "TrussC/core/tools/sokol-shdc")
    # Point the Hub at the clone so the shots show ~/TrussC.
    (home / ".trussc").mkdir()
    (home / ".trussc/gui2.json").write_text(json.dumps({"framework": str(home / "TrussC")}), encoding='utf-8')
    project = home / "myApp"
    subprocess.run([options.hub, "new", str(project), "--tc-root", str(home / "TrussC")], env=env, check=True,
                   stdout=subprocess.DEVNULL)
    for source in (pathlib.Path(__file__).parent / "myApp/src").iterdir():
        shutil.copy(source, project / "src" / source.name)
    hub = subprocess.Popen([options.hub, "--hub-open", str(project)], env=env,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        deadline = time.time() + 30
        while True:
            try:
                text("tc_get_health")
                break
            except Exception:
                if time.time() > deadline:
                    raise
                time.sleep(0.5)
        time.sleep(1.5)
        shot("project")

        click("##run-button")
        find("Log", wait=600)           # the HEALTH card's Log link shows once the app runs
        time.sleep(4)
        shot("overview")                # the Monitor screen as it opens after RUN: HEALTH and the running app's console
        click("##monitor-layout")       # two columns
        time.sleep(1)
        shot("monitor")

        tab("PROFILER")
        click("START")
        time.sleep(options.profile_seconds)
        shot("profiler-callstack")
        click("Nodes")
        time.sleep(1.5)
        shot("profiler-nodes")
        click("Classes")
        time.sleep(1.5)
        shot("profiler-classes")
        click("Callstack")

        tab("STRUCTURE")
        click("Files")
        time.sleep(2)
        shot("structure-files")
        click("Classes")
        time.sleep(2)
        shot("structure-classes")

        click("STOP")
        time.sleep(2)
    finally:
        try:
            call("tc_quit", timeout=5)
        except Exception:
            pass
        try:
            hub.wait(timeout=10)
        except subprocess.TimeoutExpired:
            hub.kill()
        shutil.rmtree(home, ignore_errors=True)


TABS = ["CONSOLE", "PROFILER", "STRUCTURE"]


def tab(name):
    # The Monitor card's tabs are unlabeled buttons; they are the right column's tabs, left to right.
    window = find("##hub")["rect"]
    tabs = [w for w in widgets() if matches_label(w, "##section-tab") and w["rect"]["x"] > window["w"] * 0.35]
    tabs.sort(key=lambda w: w["rect"]["x"])
    rect = tabs[TABS.index(name)]["rect"]
    call("tc_mouse_click", {"x": rect["x"] + rect["w"] / 2, "y": rect["y"] + rect["h"] / 2})
    time.sleep(0.8)


if __name__ == "__main__":
    sys.exit(main())
