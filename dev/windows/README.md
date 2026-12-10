# Building Jellyfin Desktop on Windows

## Quick Start

### Setup and build
```cmd
dev\windows\setup.bat   # First time: download dependencies
dev\windows\build.bat   # Build
```
### Run the application
```cmd
dev\windows\run.bat
```
### Run the unit tests
```cmd
dev\windows\test.bat
```

### Package a portable build

After building, run `dev\windows\bundle.bat` from the repository root. The portable ZIP is written to `build/`. The `build-windows.yml` workflow publishes it as the `windows-x64-portable` artifact. On this fork it runs on pushes to `master`, `codex/windows-*`, and `claude/**`, and can also be dispatched manually.

## Prerequisites

- **winget** (Windows Package Manager)

`setup.bat` installs everything else:
- Visual Studio 2022 Build Tools (v143 toolset)
- CMake, Ninja, 7-Zip, Inno Setup
- aqtinstall, Qt 6.9.3
- libmpv (AVX2 + fallback), VC++ redistributable
- MinGW, WiX (for packaging)

## Directory Structure

- `dev/windows/deps/` - Downloaded dependencies (Qt, mpv, etc.)
- `build/` - Build output (safe to delete)
- `build/src/Jellyfin Desktop.exe` - Built executable

## Scripts

- `setup.bat` - Download all dependencies
- `build.bat` - Configure and build
- `bundle.bat` - Create installer and portable ZIP
- `run.bat` - Run executable (sets up Qt/mpv in PATH)
- `test.bat` - Run unit tests (sets up Qt/mpv in PATH)
- `common.bat` - Shared variables (sourced by other scripts)

## Clean Build

```cmd
rmdir /s /q build
dev\windows\build.bat
```

## Troubleshooting

### Black Screen / GPU Issues

Try software rendering:
```cmd
dev\windows\run.bat --software-rendering
```

Common causes:
- Outdated GPU drivers
- Missing DirectX components
- Hardware acceleration incompatibility

### Log Files

```
%LOCALAPPDATA%\Jellyfin Desktop\logs\jellyfin-desktop.log
```

## Notes

- Use the Qt MSVC 2022 build with the VS 2022 toolset (v143).
- The local Qt and mpv pins in `common.bat` match the Windows workflow.
- `run.bat` adds Qt/mpv to PATH; `bundle.bat` creates standalone packages
