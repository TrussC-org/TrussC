#!/usr/bin/env python3
"""Static include graph, standalone checks, and M1 costs (Python stdlib only).

Run --check through tcbuild.sh: the script invokes compilers. It never configures
or downloads anything. Static edges include inactive #if branches. Trace costs
and external include sets describe first-parse ownership in this one include order.
"""
import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import posixpath
import re
import shlex
import subprocess
import tempfile
import time


def core_command(database):
    entry = next(row for row in json.loads(Path(database).read_text())
                 if row["file"].endswith("/tcGlobal.cpp"))
    command = entry.get("arguments") or shlex.split(entry["command"])
    flags, skip = [], False
    for item in command[1:]:
        if skip:
            skip = False
        elif item in ("-o", "-MF", "-MT", "-MQ"):
            skip = True
        elif item not in ("-c", "-MD", "-MMD", entry["file"]) and not item.startswith("-ftime-trace"):
            flags.append(item)
    return entry, command[0], flags


def header_graph(root):
    include = root / "core/include"
    # Root bridge headers (tcMath.h, tcColor.h, ...) carry real tc-to-tc paths.
    paths = sorted(set((include / "tc").rglob("*.h")) | set(include.glob("tc*.h")) | {include / "TrussC.h"})
    nodes = {path.resolve(): path.relative_to(include).as_posix() for path in paths}
    graph, external = {}, {}
    pattern = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]', re.MULTILINE)
    for path in paths:
        key = nodes[path.resolve()]
        graph[key], external[key] = [], []
        # Remove comments so commented-out directives do not create edges.
        source = re.sub(r'/\*.*?\*/|//[^\n]*', '', path.read_text(), flags=re.DOTALL)
        for name in pattern.findall(source):
            candidates = (path.parent / name, include / name)
            target = next((p.resolve() for p in candidates if p.exists()), None)
            if target in nodes:
                graph[key].append(nodes[target])
            else:
                external[key].append(name)
        graph[key] = sorted(set(graph[key]))
        external[key] = sorted(set(external[key]))
    return graph, external


def blocker(error):
    error = error.split("error:", 1)[-1]
    if "file not found" in error:
        return "missing include file / include path"
    if any(word in error for word in ("sg_", "sgl_", "sapp_", "SOKOL_", "sokol_gfx")):
        return "sokol setup / declarations"
    if any(word in error for word in ("'std'", "std::", "'size_t'")):
        return "missing standard-library includes"
    if any(word in error for word in ("Color", "Vec2", "Vec3", "Vec4", "Mat4", "'Rect'", "Rectangle", "Ray", "Quaternion", "Direction")):
        return "tc math / color / geometry declaration"
    if any(word in error for word in ("getCurrent", "getElapsed", "logWarning", "logError", "BlendMode", "getDefaultContext", "currentTarget", "findWindowApiContext", "getRender", "internal::", "isHeadless")):
        return "umbrella globals / graphics context"
    if "AudioFileID" in error or "ma_data_source_base" in error:
        return "platform / implementation prerequisites"
    if "expected class name" in error or "incomplete type" in error:
        return "incomplete resource / base type"
    return "other tc declaration / include order"


def check_headers(graph, database, scratch, jobs):
    entry, compiler, flags = core_command(database)
    scratch.mkdir(parents=True, exist_ok=True)

    def check(header):
        source = scratch / (header.replace("/", "_") + ".cpp")
        source.write_text(f"#include <{header}>\n")
        command = [compiler, *flags, "-fsyntax-only", "-ferror-limit=1", str(source.resolve())]
        start = time.monotonic()
        process = subprocess.run(command, cwd=entry["directory"], text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        errors = process.stdout.splitlines()
        error = next((line for line in errors if "error:" in line), "" if process.returncode == 0 else process.stdout[:1000])
        return {"header": header, "passed": process.returncode == 0,
                "returncode": process.returncode, "seconds": time.monotonic() - start,
                "first_error": error, "blocker": "pass" if process.returncode == 0 else blocker(error),
                "diagnostic": process.stdout}

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        return list(pool.map(check, sorted(graph)))


def trace_costs(path, root):
    events = json.loads(Path(path).read_text())["traceEvents"]
    sources = sorted((e for e in events if e.get("name") == "Source" and e.get("ph") == "X"), key=lambda e: (e["ts"], -e["dur"]))
    prefix = str(root / "core/include") + "/"
    costs, stack = {}, []
    for event in sources:
        detail = posixpath.normpath(event.get("args", {}).get("detail", ""))
        while stack and stack[-1]["ts"] + stack[-1]["dur"] <= event["ts"]:
            stack.pop()
        is_tc = detail.startswith(prefix + "tc/") or (detail.startswith(prefix) and Path(detail).name.startswith("tc")) or detail == prefix + "TrussC.h"
        if is_tc:
            key = detail[len(prefix):]
            row = costs.setdefault(key, {"inclusive_ms": 0, "external_includes": set()})
            row["inclusive_ms"] += event["dur"] / 1000
        else:
            for parent in stack:
                name = posixpath.normpath(parent.get("args", {}).get("detail", ""))
                if name.startswith(prefix) and name[len(prefix):] in costs:
                    costs[name[len(prefix):]]["external_includes"].add(detail)
        stack.append(event)
    return {key: {**row, "external_includes": sorted(row["external_includes"])} for key, row in sorted(costs.items(), key=lambda item: -item[1]["inclusive_ms"])}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[3])
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--check", type=Path, metavar="COMPILE_COMMANDS_JSON")
    parser.add_argument("--scratch", type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--trace", type=Path)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    root = args.root.resolve()
    graph, external = header_graph(root)
    result = {"graph": graph, "direct_external_includes": external,
              "nodes": len(graph), "edges": sum(map(len, graph.values()))}
    if args.check:
        if args.scratch:
            result["checks"] = check_headers(graph, args.check, args.scratch, args.jobs)
        else:
            with tempfile.TemporaryDirectory(prefix="tc-depmap-") as directory:
                result["checks"] = check_headers(graph, args.check, Path(directory), args.jobs)
        result["blockers"] = dict(Counter(row["blocker"] for row in result["checks"]))
    if args.trace:
        result["trace_costs"] = trace_costs(args.trace, root)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n")
    dot = args.output.with_suffix(".dot")
    lines = ["digraph tc_headers {"]
    for source, targets in graph.items():
        lines.append(f"  {json.dumps(source)};")
        lines.extend(f"  {json.dumps(source)} -> {json.dumps(target)};" for target in targets)
    dot.write_text("\n".join(lines + ["}"]) + "\n")
    print(json.dumps({key: result[key] for key in ("nodes", "edges", "blockers") if key in result}, indent=2))
    print(f"Graph: {dot}")


if __name__ == "__main__":
    main()
