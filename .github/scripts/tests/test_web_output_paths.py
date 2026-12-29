#!/usr/bin/env python3
"""Build real Web examples and reject machine paths and unexpanded HTML tokens.

Run in the Web lane after emsdk setup. Local callers can wrap this whole script
in their build guard and pass --work-dir to retain artifacts and --cmake-arg
for offline/cache settings. No trusscli project regeneration is involved.
"""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[3]
EXAMPLES = (
    ("examples/input_output/imageLoaderExample", True),
    ("examples/graphics/textureExample", False),
    ("addons/tcxLut/example-lut", True),
)


def run(*args):
    print("+", *map(str, args), flush=True)
    subprocess.run(list(map(str, args)), check=True, text=True, encoding="utf-8")


def check_outputs(project, build, has_data):
    needles = {str(ROOT), str(project), str(build), str(build.resolve()), str(Path.home())}
    files = [path for path in (project / "bin").rglob("*")
             if path.is_file() and "data" not in path.relative_to(project / "bin").parts[:-1]]
    for suffix in (".html", ".js", ".wasm"):
        assert any(path.suffix == suffix for path in files), f"missing {suffix}: {project}"
    assert any(path.suffix == ".data" for path in files) == has_data, project
    for path in files:
        content = path.read_bytes()
        if path.suffix == ".html":
            assert b"{{{" not in content, f"{path}: contains an unexpanded shell placeholder"
            assert f"<title>{project.name}</title>".encode("utf-8") in content, \
                f"{path}: missing project title"
        for needle in needles:
            # Also check Windows paths serialized in JavaScript/JSON strings.
            for spelling in {needle, needle.replace("\\", "/"), needle.replace("\\", "\\\\")}:
                assert spelling.encode("utf-8") not in content, f"{path}: contains {spelling}"
    print(f"PASS {project.name}: {len(files)} generated files contain no machine paths; "
          "HTML has a project title and no shell placeholders", flush=True)


def check(work, cmake_args):
    emcc = shutil.which("emcc")
    if not emcc:
        raise RuntimeError("emcc is required; activate emsdk first")
    toolchain = Path(emcc).resolve().parent / "cmake/Modules/Platform/Emscripten.cmake"
    generator = "Ninja" if shutil.which("ninja") else "Unix Makefiles"
    for backend, config in (("WGPU", "MinSizeRel"), ("GLES3", "Release")):
        for relative, has_data in EXAMPLES:
            original = ROOT / relative
            project = work / backend / original.name
            if project.exists():
                shutil.rmtree(project)
            # Only source inputs; never copy cached builds or output binaries.
            (project / "bin").mkdir(parents=True)
            shutil.copytree(original / "src", project / "src")
            shutil.copyfile(original / "addons.make", project / "addons.make")
            # Read and enforce the offline switch even for examples that never
            # include FetchContent (CMake otherwise warns it was unused).
            (project / "CMakeLists.txt").write_text(
                'if(NOT FETCHCONTENT_FULLY_DISCONNECTED)\n'
                '  message(FATAL_ERROR "Web path checks require disconnected dependencies")\n'
                'endif()\n' + (original / "CMakeLists.txt").read_text(encoding="utf-8"),
                encoding="utf-8")
            if has_data:
                shutil.copytree(original / "bin/data", project / "bin/data")
            # Keep a live __FILE__ use so optimization cannot hide a regression.
            with (project / "src/tcApp.cpp").open("a", encoding="utf-8") as source:
                source.write('\nnamespace { struct PathProbe { PathProbe() { '
                             'tc::logNotice("Web path probe") << __FILE__; } } pathProbe; }\n')
            build = project / "build"
            run("cmake", "-S", project, "-B", build, "-G", generator,
                f"-DCMAKE_TOOLCHAIN_FILE={toolchain}", f"-DTRUSSC_DIR={ROOT / 'core'}",
                f"-DTRUSSC_CORE_DIR={work / ('core-' + backend)}",
                f"-DCMAKE_BUILD_TYPE={config}", f"-DTC_WEB_BACKEND={backend}",
                "-DFETCHCONTENT_FULLY_DISCONNECTED=ON", *cmake_args)
            run("cmake", "--build", build)
            check_outputs(project, build, has_data)
            if has_data:
                run("node", Path(__file__).with_name("fixtures") / "web_data_package.cjs",
                    build / f"{project.name}-data.js", project / "bin")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-dir", type=Path)
    parser.add_argument("--cmake-arg", action="append", default=[])
    args = parser.parse_args()
    if args.work_dir:
        args.work_dir.mkdir(parents=True, exist_ok=True)
        check(args.work_dir.resolve(), args.cmake_arg)
    else:
        with tempfile.TemporaryDirectory(prefix="trussc-web-paths-") as temporary:
            check(Path(temporary), args.cmake_arg)


if __name__ == "__main__":
    main()
