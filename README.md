# PingWheel

PingWheel is a small native Windows shortcut wheel. It sits in the system tray, opens with a hotkey or optional middle-mouse trigger, and launches apps from a fast radial menu.

## Features

- Lightweight native Win32 app
- System tray icon with configure, startup, and exit actions
- Radial wheel with 8 assignable app slots
- Hover feedback sound
- Customizable hotkey, defaulting to `Ctrl + Space`
- Optional middle-mouse activation
- Optional launch on Windows startup
- User settings saved in `%APPDATA%\PingWheel\shortcuts.ini`

## Downloadable EXE

Upload this folder to GitHub, then enable GitHub Actions. The included workflow builds `PingWheel.exe` on every push and uploads it as a workflow artifact.

To create a public release:

1. Push this project to GitHub.
2. Open the `Actions` tab.
3. Run or wait for `Build PingWheel`.
4. Download the `PingWheel` artifact.
5. Attach `PingWheel.exe` to a GitHub Release.

## Local Build

Install Visual Studio 2022 with the Desktop development with C++ workload, then run:

```powershell
msbuild PingWheel.sln /p:Configuration=Release /p:Platform=x64
```

The executable will be created at:

```text
x64\Release\PingWheel.exe
```

## Usage

1. Start `PingWheel.exe`.
2. Press `Ctrl + Space` to open the wheel.
3. Move over a slice and click to launch it.
4. Right-click the tray icon to configure shortcuts, enable middle mouse, enable startup, or exit.

The hotkey field accepts combinations like `Ctrl+Space`, `Alt+Q`, `Ctrl+Shift+P`, or `F8`.

## Notes

Windows may show a SmartScreen warning for unsigned apps. That is normal for early open-source releases. Code signing can be added later once the project has a stable release pipeline.
