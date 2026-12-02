#!/usr/bin/env python3
"""Compile the empty M1 TU and inventory its symbols. Invoke through tcbuild.sh.

Uses tcGlobal.cpp's exact common flags, changing only input/output and compiler;
GCC omits clang-only trace options. No PCH, linker, configure, or downloads.
"""
import argparse
from collections import defaultdict
import importlib.util
import json
from pathlib import Path
import statistics
import subprocess
import time


def symbol_group(name):
    if "guard variable for trussc::colors::" in name:
        return "colors guards"
    if "trussc::colors::" in name:
        return "colors storage"
    if "JsonWriteReflector" in name:
        return "JsonWriteReflector"
    if "_Function_handler" in name or "_Function_base" in name:
        return "std::function handlers"
    if "_Sp_counted" in name:
        return "shared_ptr control blocks"
    if any(value in name for value in ("EventTree", "EventListener", "EventConnection", "trussc::Event<")):
        return "EventTree / listeners"
    if "nlohmann" in name:
        return "nlohmann JSON"
    if "guard variable" in name:
        return "other inline static guards"
    if any(value in name for value in ("shaderWriter", "sglWriter")) or ("trussc::typeName" in name and any(value in name for value in ("::cache", "::mutex"))):
        return "inline static storage / writers"
    if "_GLOBAL__sub_I" in name or "__cxx_global_var_init" in name or "__static_initialization_and_destruction" in name:
        return "global initialization functions"
    if "tcReflectFields_" in name or "Reflector" in name:
        return "other tc reflection"
    if "RenderContext" in name:
        return "graphics context"
    if any(value in name for value in ("Shader::", "ShaderWriter::", "SglWriter::")):
        return "shader / vertex writer code"
    if any(value in name for value in ("vtable for trussc::", "typeinfo for trussc::", "typeinfo name for trussc::")):
        return "tc polymorphic metadata"
    if "trussc::App::" in name:
        return "App event adapters / lifecycle"
    if "trussc::Node::" in name or "trussc::RectNode::" in name:
        return "Node code"
    if any(value in name for value in ("trussc::Log", "reportImportError")):
        return "logging / error reporting"
    if "runOnMainThread" in name:
        return "main-thread dispatch"
    if "trussc::" in name:
        return "other tc symbols"
    if "std::" in name or "__gnu_cxx::" in name:
        return "other standard library"
    return "other / compiler symbols"


def inventory(path):
    listing = subprocess.check_output(["nm", "-S", "-C", "--defined-only", "--size-sort", str(path)], text=True)
    path.with_suffix(".nm.txt").write_text(listing)
    groups = defaultdict(lambda: {"count": 0, "bytes": 0, "symbols": []})
    for line in listing.splitlines():
        parts = line.split(None, 3)
        if len(parts) != 4:
            continue
        _, size, kind, name = parts
        row = groups[symbol_group(name)]
        row["count"] += 1
        row["bytes"] += int(size, 16)
        row["symbols"].append({"name": name, "bytes": int(size, 16), "kind": kind})
    for row in groups.values():
        row["symbols"].sort(key=lambda item: -item["bytes"])
    return dict(sorted(groups.items(), key=lambda item: -item[1]["bytes"]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("database", type=Path)
    parser.add_argument("--scratch", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--runs", type=int, default=3)
    args = parser.parse_args()
    if args.runs < 1:
        parser.error("--runs must be positive")
    spec = importlib.util.spec_from_file_location("depmap", Path(__file__).resolve().parents[1] / "depmap/depmap.py")
    depmap = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(depmap)
    entry, clang, flags = depmap.core_command(args.database)
    scratch = args.scratch.resolve()
    scratch.mkdir(parents=True, exist_ok=True)
    source = scratch / "m1.cpp"
    source.write_text("#include <TrussC.h>\n")
    results = {"reference_entry": entry, "compilers": {}}
    for label, compiler in (("clang", clang), ("gcc", "g++-13")):
        row = {"version": subprocess.check_output([compiler, "--version"], text=True).splitlines()[0], "runs": []}
        for index in range(args.runs):
            output = scratch / f"m1-{label}.o"
            command = [compiler, *flags]
            if label == "clang":
                command += ["-ftime-trace", "-ftime-trace-granularity=50"]
            command += ["-c", str(source), "-o", str(output)]
            start = time.monotonic()
            process = subprocess.run(command, cwd=entry["directory"], text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            seconds = time.monotonic() - start
            print(f"{label} run {index + 1}: exit={process.returncode} seconds={seconds:.3f}", flush=True)
            row["runs"].append({"seconds": seconds, "command": command, "returncode": process.returncode, "diagnostic": process.stdout})
            if process.returncode:
                raise RuntimeError(process.stdout)
        row["median_seconds"] = statistics.median(run["seconds"] for run in row["runs"])
        row["object_bytes"] = output.stat().st_size
        row["groups"] = inventory(output)
        results["compilers"][label] = row
    args.output.write_text(json.dumps(results, indent=2) + "\n")


if __name__ == "__main__":
    main()
