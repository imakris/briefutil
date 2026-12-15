# Building and packaging

For a quick build and first letter, see the [README](../README.md).

## Windows installer

Save the [unsigned Windows x64 installer](https://github.com/imakris/briefutil/releases/latest/download/briefutil_windows_x64_unsigned.exe)
and its [SHA-256 checksum](https://github.com/imakris/briefutil/releases/latest/download/briefutil_windows_x64_unsigned.exe.sha256)
in the same folder. Open PowerShell in that folder and verify the download.

```powershell
$file = 'briefutil_windows_x64_unsigned.exe'
$expected = ((Get-Content "$file.sha256" -Raw -ErrorAction Stop) -split '\s+')[0]
$actual = (Get-FileHash $file -Algorithm SHA256 -ErrorAction Stop).Hash
if ($actual -and $actual -eq $expected) {
    'Checksum verified'
} else {
    throw 'Checksum mismatch'
}
```

After verification, run the installer. It installs offline for the current
user in `%LOCALAPPDATA%\Programs\briefutil` by default. Open `briefutil`
from the Start menu, or run the CLI directly.

```powershell
& "$env:LOCALAPPDATA\Programs\briefutil\bin\briefutil_cli.exe" --help
```

To remove the installation, use Windows **Installed apps** or run
`briefutil_maintenance.exe` in the installation folder. To replace a previous
installation, remove it before running the new installer. The default
[profile and PDF folders](usage.md#data-locations) are separate from the
installed programs.

## Requirements

- CMake 3.24 or newer
- a C++20 compiler
- Qt 6: `Core`, `Gui`, `Qml`, `Quick`, `QuickControls2`, and `QuickDialogs2`
- network access on first configure if a sibling `mark2haru` checkout is not
  available, because CMake fetches [mark2haru](https://github.com/imakris/mark2haru)
  from `master`

Letter layout, Markdown parsing, and PDF rendering use Qt 6 and mark2haru in
native C++. To use another local mark2haru checkout, pass
`-DBRIEFUTIL_MARK2HARU_SOURCE_DIR=<path>` when configuring.

## Desktop app and CLI

From the repository root:

```powershell
cmake -S briefutil -B briefutil/build -DCMAKE_PREFIX_PATH="C:/Qt/6.x/<toolchain>"
cmake --build briefutil/build --config Release
```

Set `CMAKE_PREFIX_PATH` to your Qt installation and use a matching compiler.
With multi-config generators such as Visual Studio, the executables are:

```text
briefutil/build/app/Release/briefutil.exe
briefutil/build/cli/Release/briefutil_cli.exe
```

With a single-config generator such as Ninja, pass `-DCMAKE_BUILD_TYPE=Release`
at configure time. The executables are directly under `briefutil/build/app/`
and `briefutil/build/cli/`, without a `Release/` subdirectory; non-Windows
executables have no `.exe` suffix.

On Windows, the GUI build runs Qt deployment steps to place the required Qt
DLLs, plugins, and QML modules in its output directory.

## CLI without the desktop app

Disable the Qt Quick app to build the core, CLI, and tests without its GUI
requirements:

```powershell
cmake -S briefutil -B briefutil/build-cli -DCMAKE_PREFIX_PATH="C:/Qt/6.x/<toolchain>" -DBRIEFUTIL_BUILD_GUI=OFF
cmake --build briefutil/build-cli --config Release --target briefutil_cli
```

The CLI requires Qt `Core` and runs without a display server. Building the
default target in this configuration also builds the tests.

## Install and package

Install a build with:

```powershell
cmake --install briefutil/build --config Release --prefix C:/apps/briefutil
```

The app and CLI are installed under `bin/`, together with bundled fonts. On
Windows, installation also deploys the Qt runtime dependencies.

For a Windows x64 installer, build the desktop app in Release with MSVC
and a shared Qt kit. The GitHub Actions build uses Visual Studio 2026,
Qt 6.10.1 for MSVC x64 and Qt Installer Framework 4.11.1. In an x64
developer shell, set the paths to those packages and use a fresh build tree.

```powershell
$qt = 'C:/Qt/6.10.1/msvc2022_64'
$creator = 'C:/Qt/Tools/QtInstallerFramework/4.11/bin/binarycreator.exe'
cmake -S briefutil -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
    "-DCMAKE_PREFIX_PATH=$qt" -DBRIEFUTIL_MARK2HARU_SOURCE_DIR=
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
cmake "-DBINARYCREATOR=$creator" -P build/package_windows.cmake
```

The empty source override selects the network checkout of `mark2haru`.
The packaging step stages both programs with `cmake --install` and writes
`build/briefutil_v<version>_windows_x64_unsigned.exe`. The installed
`licenses` folder includes the source download links for the Qt runtime
and installer engine. When changing the release kits, refresh the notices
in `briefutil/packaging/windows` from the matching upstream distributions.

On other platforms, use `cpack -C Release --config briefutil/build/CPackConfig.cmake`.

### Publish a Windows release

Set the project version in `briefutil/CMakeLists.txt` before pushing the
release commit. **CI Windows** builds the installer, checks the wizard,
tests a silent installation, starts the desktop application offscreen,
renders PDFs with the installed CLI and checks removal. The tested files
are in the `briefutil-windows-x64-<attempt>` workflow artifact.

Once **CI Windows** and **CI Linux** pass for the same commit at the tip of
`master`, pass the Windows push run ID to **Publish Windows installer**.

```powershell
gh workflow run release.yml --ref master -f windows_run_id=<id>
```

This workflow tags that commit as `v<version>` and publishes the tested
installer as `briefutil_windows_x64_unsigned.exe` alongside
`briefutil_windows_x64_unsigned.exe.sha256`. These filenames keep the
[README download links](../README.md) pointing to the latest release.

## Portable Windows package

`build_portable.bat` uses the local tool paths in `build_config.bat` to build
and assemble a distribution under `dist/portable/`, then create a ZIP in
`dist/`. Its layout is:

```text
dist/portable/
  briefutil.exe
  briefutil_cli.bat
  briefutil_runtime/
  licenses/
```

The visible top-level `briefutil.exe` is a launcher. The real Qt application
binary, CLI binary, DLLs, plugins, QML modules, and fonts live in
`briefutil_runtime/`. `briefutil_cli.bat` starts the CLI from that directory.
Keep the runtime directory with the launchers.

For output-directory overrides in this layout, see
[Data locations](usage.md#data-locations).

## Tests

After building the default target, run:

```powershell
ctest --test-dir briefutil/build -C Release --output-on-failure
```
