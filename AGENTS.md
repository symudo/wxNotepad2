# AGENTS.md

Guidelines for developers and coding agents working on `wxNotepad2`.

## Project Overview

`wxNotepad2` is a lightweight Windows desktop tree-structured note-taking application written in C++23 using wxWidgets (Scintilla) and SQLite3 (FTS5), built as a single statically linked `wxNotepad2.exe` executable.

## Local Build Parity (Windows)

Before opening or updating a pull request, verify changes locally using the same Windows MSVC + CMake + Ninja + vcpkg static Release build that GitHub Actions runs in `.github/workflows/build.yml`.

### Prerequisites

- Windows (x64)
- Visual Studio 2022 with **Desktop development with C++** (MSVC x64 toolset)
- CMake 3.20+
- Ninja (`ninja.exe`, available via Visual Studio 2022 or standalone)
- vcpkg (`VCPKG_ROOT` or `VCPKG_INSTALLATION_ROOT` environment variable set, or installed at `C:\vcpkg`)

### 1. Initialize the MSVC x64 Developer Environment

Open an **x64 Native Tools Command Prompt for VS 2022** or initialize the environment in PowerShell (matching `ilammy/msvc-dev-cmd@v1` with `arch: x64`).

### 2. Configure CMake (Static Release)

Full CI parity command (from `.github/workflows/build.yml`):

```powershell
$vcpkgRoot = if ($env:VCPKG_INSTALLATION_ROOT) {
  $env:VCPKG_INSTALLATION_ROOT
} elseif ($env:VCPKG_ROOT) {
  $env:VCPKG_ROOT
} else {
  "C:\vcpkg"
}

cmake -B build -S . -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_TOOLCHAIN_FILE="$vcpkgRoot/scripts/buildsystems/vcpkg.cmake" `
  -DVCPKG_TARGET_TRIPLET=x64-windows-static `
  -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded `
  -DCMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE=TRUE `
  -DCMAKE_CXX_FLAGS_RELEASE="/Os /Ob2 /DNDEBUG" `
  -DCMAKE_EXE_LINKER_FLAGS_RELEASE="/OPT:REF /OPT:ICF /DEBUG:NONE"
```

Standard local Release command (from `README.md`, without IPO/size-optimization flags for faster local iteration):

```powershell
cmake -B build -S . -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
  -DVCPKG_TARGET_TRIPLET=x64-windows-static `
  -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded
```

> **Strict Compiler Warnings:** The `wxNotepad2` target enables `/W4 /WX /permissive-` on MSVC (and `-Wall -Wextra -Werror` on GCC/Clang) by default via `WXNOTEPAD2_WARNINGS_AS_ERRORS=ON`, with third-party headers isolated via `/external:anglebrackets /external:W0` and `SYSTEM` include directories. For temporary local debugging you can pass `-DWXNOTEPAD2_WARNINGS_AS_ERRORS=OFF` at configure time, but re-enable the default (`ON`) and fix all warnings before pushing.

### 3. Build

```powershell
cmake --build build --config Release --parallel
```

### 4. Verify Executable Output

Confirm that the static Release executable was produced at `build\wxNotepad2.exe`:

```powershell
if (-not (Test-Path "build\wxNotepad2.exe")) {
  throw "Build succeeded but build\wxNotepad2.exe was not found."
}
```

### 5. Run Tests

Run the full CTest suite (standalone C++23 tests plus the wxWidgets find/replace regression test) from the root build directory:

```powershell
ctest --test-dir build --output-on-failure
```

For fast local iteration on the standalone C++23 tests without configuring vcpkg or wxWidgets, build and run `tests/` directly:

```powershell
cmake -B build-tests -S tests -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build-tests --parallel
ctest --test-dir build-tests --output-on-failure
```

## CI Workflow Notes

- `.github/workflows/build.yml` (`Build Windows EXE`) runs automatically on `pull_request` events targeting `main` or `master`, `push` events on `main`, `master`, and `v*` tags, and manual `workflow_dispatch`, with least-privilege top-level `contents: read` permissions.
- The `test-linux` job verifies UTF-8 source encoding (`python3 scripts/check_utf8.py`), builds/runs standalone C++23 tests via CTest, and runs `node tests/test_index_accessibility.mjs`.
- The Windows `build` job runs `ctest --test-dir build --output-on-failure` and `node tests/test_index_accessibility.mjs` after verifying `build\wxNotepad2.exe`, gating artifact upload and tag release creation on passing tests.
- Superseded runs on branches and pull requests are automatically cancelled via top-level `concurrency` control; `v*` tag releases are never cancelled.
- Tag pushes (`refs/tags/v*`) trigger a separate `release` job (gated on `test-linux` and `build`) that generates/verifies `SHA256SUMS.txt`, attests build provenance, and publishes both `wxNotepad2.exe` and `SHA256SUMS.txt` to the GitHub Release.

## Pull Request Triage Policy

- **Valuable PRs (worth merging)**: Summarize findings and report to the user first; only merge after explicit user confirmation.
- **PRs with objections/issues (fixable)**: Request changes directly on the PR and clearly state what must be revised before merging.
- **PRs without merge value (duplicate, superseded, obsolete, or unnecessary)**: Close directly with a brief rationale.