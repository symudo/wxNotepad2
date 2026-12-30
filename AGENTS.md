# AGENTS.md

Guidance for contributors and automated agents working on `wxNotepad2`.

## Project Overview

- **Target platform**: Windows x64 desktop application (`wxNotepad2.exe`), statically linked (`/MT`, `x64-windows-static`).
- **Build system**: CMake 3.20+, Ninja, MSVC (Visual Studio 2022 C++23), and vcpkg (`vcpkg.json` + `CMakeLists.txt`).
- **CI/CD workflow**: `.github/workflows/build.yml` splits compilation (`build` job on `windows-latest` with `contents: read`) from release publishing (`release` job on `ubuntu-latest`, tag-only `v*`, consuming the `wxNotepad2-win64` artifact).

## Local Windows Build (CMake + Ninja + vcpkg)

Prerequisites on Windows:
- Visual Studio 2022 (Desktop development with C++) with MSVC x64 developer environment initialized
- CMake 3.20+
- Ninja (`ninja.exe` on `PATH`)
- vcpkg (`VCPKG_ROOT` or `VCPKG_INSTALLATION_ROOT` set)

### Standard Static Release Build (matching `README.md`)

```powershell
cmake -B build -S . -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
  -DVCPKG_TARGET_TRIPLET=x64-windows-static `
  -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded

cmake --build build --config Release --parallel
```

### CI-Equivalent Static Release Build (matching `.github/workflows/build.yml`)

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

Verify the executable was produced:

```powershell
Test-Path "build\wxNotepad2.exe"
```

## SHA-256 Checksums and Provenance Verification

### Generate `SHA256SUMS.txt`

On Linux / GitHub Actions (`ubuntu-latest`):

```bash
sha256sum wxNotepad2.exe > SHA256SUMS.txt
sha256sum -c SHA256SUMS.txt
```

On Windows (PowerShell):

```powershell
$hash = (Get-FileHash -Algorithm SHA256 -Path "build\wxNotepad2.exe").Hash.ToLowerInvariant()
"$hash  wxNotepad2.exe" | Set-Content -Path "build\SHA256SUMS.txt" -Encoding ascii
```

### Verify Downloaded Release Assets

On Windows (PowerShell), compare `Get-FileHash` output against `SHA256SUMS.txt`:

```powershell
Get-FileHash -Algorithm SHA256 -Path .\wxNotepad2.exe
Get-Content .\SHA256SUMS.txt
```

On Linux / macOS:

```bash
sha256sum -c SHA256SUMS.txt
```

Verify the SLSA build provenance attestation with GitHub CLI:

```bash
gh attestation verify wxNotepad2.exe --repo symudo/wxNotepad2
```

## Workflow Syntax & Guardrail Checks

When editing `.github/workflows/build.yml`:

1. Keep top-level `permissions` set to `contents: read` only.
2. Never grant `contents: write`, `id-token: write`, or `attestations: write` to the `build` job.
3. Never run `actions/checkout` or third-party compilation inside the `release` job; it must only consume the `wxNotepad2-win64` artifact uploaded by `build`.
4. Preserve static Release build flags (`x64-windows-static`, `MultiThreaded`, LTO/size flags) and `vcpkg` binary cache logic.

Validate workflow YAML syntax locally:

```bash
python3 -c "import yaml; yaml.safe_load(open('.github/workflows/build.yml'))"
```

If `actionlint` or `yamllint` is installed:

```bash
actionlint .github/workflows/build.yml
yamllint .github/workflows/build.yml
```
