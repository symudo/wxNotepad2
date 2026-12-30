# AGENTS.md

Guidelines for contributors and coding agents working in `symudo/wxNotepad2`.

## Coding and Formatting Conventions

- **Standard**: C++23 (`CMAKE_CXX_STANDARD 23`).
- **Encoding**: All `.cpp`, `.h`, and `.rc` files must be valid UTF-8 (matching `/utf-8` in `CMakeLists.txt`).
- **Style**: Defined in `.clang-format` and `.editorconfig` (4-space indentation, attached braces, LF line endings, `SortIncludes: Never` to preserve Windows/wxWidgets header order such as `pch.h` first and `<WinSock2.h>` before `<windows.h>`).

## Pre-commit Hooks

Install and enable the local pre-commit hooks once per clone:

```bash
pip install pre-commit
pre-commit install
```

Run all hooks manually across the repository:

```bash
pre-commit run --all-files
```

## Local Verification Checks (Exact CI Equivalents)

Run these checks before committing or opening a pull request:

1. **UTF-8 encoding check** (validates all tracked `.cpp`, `.h`, and `.rc` files):

   ```bash
   python3 scripts/check_utf8.py
   ```

2. **C++ formatting check** (strict, exits non-zero on any violation; CI runs `clang-format-18` to match `.pre-commit-config.yaml`):

   ```bash
   git ls-files -z '*.cpp' '*.h' | xargs -0 -r clang-format --dry-run --Werror
   ```

   To auto-format all tracked `.cpp` and `.h` files in place:

   ```bash
   git ls-files -z '*.cpp' '*.h' | xargs -0 -r clang-format -i
   ```

## CMake Build (Windows MSVC with `/W4` and `/permissive-`)

`CMakeLists.txt` attaches `/W4`, `/permissive-`, `/external:anglebrackets`, and `/external:W0` to the `wxNotepad2` target (and `-Wall -Wextra` on GCC/Clang) while preserving Release optimization flags (`/Os /Ob2 /DNDEBUG`).

From a Visual Studio 2022 x64 developer PowerShell (matching `.github/workflows/build.yml`):

```powershell
cmake -B build -S . -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
  -DVCPKG_TARGET_TRIPLET=x64-windows-static `
  -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded `
  -DCMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE=TRUE `
  -DCMAKE_CXX_FLAGS_RELEASE="/Os /Ob2 /DNDEBUG" `
  -DCMAKE_EXE_LINKER_FLAGS_RELEASE="/OPT:REF /OPT:ICF /DEBUG:NONE"

cmake --build build --config Release --parallel
```

Verify that `build\wxNotepad2.exe` is produced cleanly.
