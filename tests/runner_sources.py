"""Exercise the CMake hook with a tiny independent project and no game inputs."""
import subprocess
import tempfile
from pathlib import Path

HOOK = Path(__file__).resolve().parents[1] / "tools/runner_sources.cmake"


def configure(root, mode, *, expect_error=False):
    build = root / "out" / ("runner-" + mode)
    private = root / "optional" if mode == "private" else ""
    result = subprocess.run([
        "cmake", "-S", str(root), "-B", str(build),
        f"-DCMAKE_PROJECT_PS2Runtime_INCLUDE:FILEPATH={HOOK}",
        f"-DAPE2_PRIVATE_ROOT:PATH={private}",
    ], capture_output=True, text=True)
    log = result.stdout + result.stderr
    if expect_error:
        assert result.returncode and "legacy decomp copies" in log, log
        return
    assert result.returncode == 0, log
    assert (build / "ape2-mode.txt").read_text() == mode
    subprocess.run(["cmake", "--build", str(build), "--config", "Release"], check=True)
    return (build / "sources.txt").read_text()


with tempfile.TemporaryDirectory(prefix="runner checks ") as tmp:
    root = Path(tmp)
    runner = root / "ps2xRuntime"
    shared = runner / "src/runner"
    shared.mkdir(parents=True)
    src = root / "optional/src"
    src.mkdir(parents=True)
    inc = root / "optional/include"
    inc.mkdir()
    (root / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.21)\nproject(Fixture CXX)\n"
        "add_subdirectory(ps2xRuntime)\n")
    (runner / "CMakeLists.txt").write_text(
        "project(PS2Runtime LANGUAGES CXX)\n"
        "add_executable(ps2EntryRunner src/runner/main.cpp)\n"
        "set_target_properties(ps2EntryRunner PROPERTIES UNITY_BUILD ON)\n"
        'file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/sources.txt" '
        'CONTENT "$<TARGET_PROPERTY:ps2EntryRunner,SOURCES>")\n')
    (shared / "main.cpp").write_text("int main() {return 0;}\n")
    (inc / "sample.h").write_text("constexpr int value = 4;\n")
    (src / "decomp_old.cpp").write_text('#include "sample.h"\nint sample() {return value;}\n')
    (src / "progress.cpp").write_text('#error "not part of the runner"\n')
    assert "decomp_old.cpp" in configure(root, "private")
    (src / "decomp_old.cpp").rename(src / "decomp_new.cpp")
    units = configure(root, "private")
    assert "decomp_old.cpp" not in units and "decomp_new.cpp" in units
    assert "decomp_" not in configure(root, "public")
    for name in ["zz_ape2_decomp_old.cpp", "decomp_old.h"]:
        old = shared / name
        old.touch()
        configure(root, "public", expect_error=True)
        old.unlink()
    print("Runner isolation checks passed")
