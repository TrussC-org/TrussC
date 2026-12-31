#!/usr/bin/env python3
"""Unsupported typed MCP arguments must fail at declaration with a useful diagnostic."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def main():
    compiler = os.environ.get("CXX") or shutil.which("c++")
    if not compiler:
        raise SystemExit("A C++ compiler is required")
    with tempfile.TemporaryDirectory(prefix="mcp-argument-types-") as directory:
        source = Path(directory) / "unsupported.cpp"
        source.write_text('''#include "tc/utils/tcMCP.h"
struct Unsupported {};
void declareArgument() {
    trussc::mcp::tool("unsupported", "test").arg<Unsupported>("value", "Value");
}
''', encoding="utf-8")
        result = subprocess.run([compiler, "-std=c++20", "-fsyntax-only", "-I",
                                 str(ROOT / "core/include"), str(source)],
                                capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=60)
        assert result.returncode != 0, "Unsupported argument type compiled"
        assert "Unsupported MCP argument type" in result.stderr, result.stderr
    print("Unsupported MCP argument type: compile-error diagnostic PASS")


if __name__ == "__main__":
    main()
