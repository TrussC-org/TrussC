#!/usr/bin/env python3
"""Render saved tc_get_node_tree(includeClasses=true) and tc_get_profile replies.

No connection is opened. Both files must come from the same running process.
Accepts tool payloads, MCP result objects, or complete JSON-RPC replies.
"""
import argparse
import json
from pathlib import Path


def payload(path):
    value = json.loads(Path(path).read_text(encoding="utf-8"))
    value = value.get("result", value)
    if "content" in value:
        value = json.loads(next(c["text"] for c in value["content"] if c.get("type") == "text"))
    return value


def render(tree, profile=None):
    if tree.get("status") != "ok" or "classes" not in tree:
        raise ValueError("Save tc_get_node_tree with includeClasses=true")
    profile = profile or {}
    usable = profile.get("status") == "ok" and profile.get("supported", True)
    nodes = {str(n["id"]): n for n in profile.get("nodes", [])} if usable else {}
    heat = {c["type"]: c for c in profile.get("classes", [])} if usable else {}
    samples = profile.get("samples", 0)

    def percent(row):
        return f"{100 * row['samples'] / samples:.1f}%" if usable and samples and row is not None else "n/a"

    lines = ["Scene tree (selected subtree; exact live counts)"]
    if usable:
        lines.append(f"Profile: {profile.get('seconds', 0):g}s, samples={samples}, "
                     f"dropped={profile.get('dropped', 0)}, truncated={profile.get('truncated', 0)}")
    else:
        lines.append("Heat unavailable: " + profile.get("message", "no supported profile supplied"))
    lines.append("Heat uses the process profile window; missing/topN-omitted rows are n/a.")

    def visit(node, depth):
        label = node["type"] + (f" ({node['name']})" if node.get("name") else "")
        sample = nodes.get(str(node["id"]))
        # A reload/deletion between queries must not join an ID to another type.
        if sample is not None and sample["type"] != node["type"]:
            sample = None
        lines.append(f"{'  ' * depth}{label} #{node['id']} {percent(sample)}")
        for child in node.get("children", []):
            visit(child, depth + 1)
        if "childCount" in node:
            lines.append(f"{'  ' * (depth + 1)}... {node['childCount']} children omitted")

    visit(tree["tree"], 0)
    lines += ["", "Classes: type ×live  heat  : direct bases"]
    observed = {c["type"]: c for c in tree["classes"]}
    for name in sorted(observed.keys() | heat.keys()):
        row = observed.get(name)
        if row is None:
            lines.append(f"{name} ×? {percent(heat[name])} : unavailable (profile only; detached/retired/outside subtree)")
            continue
        bases = ", ".join(row["bases"]) or "(none)"
        if not row["inheritanceAvailable"]:
            bases = "unavailable"
        lines.append(f"{name} ×{row['instances']} {percent(heat.get(name))} : {bases}")
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tree", help="Saved tc_get_node_tree reply with includeClasses=true")
    parser.add_argument("profile", nargs="?", help="Saved tc_get_profile reply (same process)")
    args = parser.parse_args()
    try:
        print(render(payload(args.tree), payload(args.profile) if args.profile else None))
    except (OSError, ValueError, KeyError, StopIteration, TypeError) as error:
        parser.exit(1, f"codegraph: {error}\n")


if __name__ == "__main__":
    main()
