#!/usr/bin/env python3
"""Summarize clang -ftime-trace JSON (stdlib only; times are milliseconds).

Source durations are inclusive and overlap: never add them to estimate wall time.
Compiler Total events are used once per TU, not added to their child events.
"""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import posixpath


def normalize(path):
    return posixpath.normpath(str(path).replace("\\", "/"))


def origin(path):
    path = normalize(path)
    if "/c++/" in path:
        return "libstdc++"
    if "/nlohmann/" in path:
        return "nlohmann"
    if "/sokol/" in path:
        return "sokol"
    if "/core/include/tc/" in path or ("/core/include/" in path and (Path(path).name.startswith("tc") or Path(path).name == "TrussC.h")):
        return "tc headers"
    if "/core/include/" in path:
        return "other core/include"
    return "system"


def summarize(paths):
    headers, groups = Counter(), Counter()
    templates = defaultdict(lambda: {"us": 0, "count": 0})
    phases, files = Counter(), []
    for path in paths:
        events = json.loads(Path(path).read_text())["traceEvents"]
        totals = {e["name"][6:]: e["dur"] for e in events
                  if e.get("ph") == "X" and e.get("name", "").startswith("Total ")}
        for event in events:
            if event.get("ph") != "X" or "dur" not in event:
                continue
            name, duration = event["name"], event["dur"]
            detail = event.get("args", {}).get("detail", "")
            if name == "Source":
                detail = normalize(detail)
                headers[detail] += duration
                groups[origin(detail)] += duration
            if name in ("InstantiateClass", "InstantiateFunction"):
                key = name + ": " + detail
                templates[key]["us"] += duration
                templates[key]["count"] += 1
        row = {"file": str(path)}
        for phase in ("ExecuteCompiler", "Frontend", "Backend", "OptModule", "CodeGenPasses", "CodeGen Function"):
            # Fallback for traces without compiler-emitted aggregate totals.
            value = totals.get(phase, sum(e.get("dur", 0) for e in events if e.get("name") == phase and e.get("ph") == "X"))
            row[phase + "_ms"] = value / 1000
            phases[phase] += value / 1000
        files.append(row)
    return {"files": files, "phases_ms": dict(phases),
            "origins_inclusive_ms": {k: v / 1000 for k, v in groups.most_common()},
            "headers": [{"header": k, "inclusive_ms": v / 1000, "origin": origin(k)} for k, v in headers.most_common()],
            "templates": [{"name": k, "ms": v["us"] / 1000, "count": v["count"]} for k, v in sorted(templates.items(), key=lambda pair: -pair[1]["us"])]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("traces", nargs="+", type=Path)
    parser.add_argument("--json", type=Path, help="Also save the complete summary")
    parser.add_argument("--top", type=int, default=25)
    args = parser.parse_args()
    result = summarize(args.traces)
    if args.json:
        args.json.write_text(json.dumps(result, indent=2) + "\n")
    print("Inclusive Source times overlap; template counts exclude events below trace granularity.")
    print("\nOrigin | Inclusive ms\n--- | ---:")
    for name, value in result["origins_inclusive_ms"].items():
        print(f"{name} | {value:.3f}")
    print("\nHeader | Inclusive ms\n--- | ---:")
    for row in result["headers"][:args.top]:
        print(f"{row['header']} | {row['inclusive_ms']:.3f}")
    print("\nTemplate | ms | Count\n--- | ---: | ---:")
    for row in result["templates"][:args.top]:
        print(f"{row['name']} | {row['ms']:.3f} | {row['count']}")
    print("\nTemplate (by count) | Count | ms\n--- | ---: | ---:")
    for row in sorted(result["templates"], key=lambda row: (-row["count"], -row["ms"]))[:args.top]:
        print(f"{row['name']} | {row['count']} | {row['ms']:.3f}")
    print("\nPhase | ms\n--- | ---:")
    for name, value in result["phases_ms"].items():
        print(f"{name} | {value:.3f}")
    print("\nTrace | ExecuteCompiler ms | Frontend ms | Backend ms | OptModule ms | CodeGenPasses ms | CodeGen Function ms\n--- | ---: | ---: | ---: | ---: | ---: | ---:")
    for row in result["files"]:
        print(row["file"] + " | " + " | ".join(f"{value:.3f}" for key, value in row.items() if key != "file"))


if __name__ == "__main__":
    main()
