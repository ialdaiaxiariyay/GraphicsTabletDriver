# GraphicsTabletDriver

A user-mode Windows driver for the **T605 pen tablet** (`VID 08F2 / PID 6811`).
It reads the tablet's HID reports in the background, maps them to the screen and injects
pen input with pressure; settings are edited in a built-in web UI, and the whole service
lives and dies with the console that started it.

- **Runs in the background** — `gtd run` has no window; `gtd install` registers a Windows service
- **Web configuration** — served at `http://127.0.0.1:10240/` by default, port is configurable and rebinds on change; UI available in Chinese and English
- **Pressure** — injected as a synthetic pen (Windows Ink); falls back to mouse events when unavailable
- **Console-bound lifetime** — the web server starts only with `gtd run` and shuts down when the console closes

## Build

Requires CMake ≥ 3.20, a C++20 compiler (MinGW-w64 g++, LLVM clang-cl or MSVC) and PowerShell.

```bat
build.cmd
```

The script picks a toolchain automatically and drives CMake; binaries land in `bin\`.
To build manually:

```bat
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

A `build/compile_commands.json` is generated as well, and `.clangd` is configured,
so VS Code with clangd works out of the box. Pass `-DGTD_BUILD_TOOLS=OFF` to skip the
diagnostic tools.

## Usage

```
gtd                run in the current console (closing it stops the driver and the web server)
gtd status         query the running instance
gtd stop           shut down a running instance
gtd install        install as a Windows service (administrator)
gtd uninstall      remove the service (administrator)
```

Common options: `--port <n>` web port, `--bind <addr>` listen address, `--config <path>`
config file, `--device <vid:pid>` force a device, `--no-web` skip the web server,
`--verbose` verbose logging.

```bat
gtd --port 8080
gtd install --port 10240
```

Settings are edited in the web UI and stored in `%LOCALAPPDATA%\GraphicsTabletDriver\config.json`
(falling back to the executable directory, `%ProgramData%` and `%TEMP%`; the console prints
the path actually used).

Drawing applications must use the Windows Ink / Windows 8+ pointer input API to receive
pressure. For Krita: Settings → Configure Krita → Tablet Settings → set the tablet input API
to **Windows 8+ Pointer Input**.

## Tools

| Binary | Purpose |
| --- | --- |
| `bin\gtd.exe` | The driver: background service, web configuration, command line |
| `bin\hidprobe.exe` | Lists every HID collection of the device and what it reports, for supporting new tablets |
| `bin\penscope.exe` | Shows what Windows Ink actually receives (pressure, flags) |
| `bin\rawinputprobe.exe` | Logs raw input events together with device names |

```bat
bin\hidprobe.exe 08F2:6811 5     :: watch for 5 seconds
bin\penscope.exe                 :: draw in the window and watch the pressure
```

## Layout

```
include/     public headers       src/     implementation
tools/       diagnostic tools     web/     web UI sources, embedded into the exe at build time
scripts/     build helpers        bin/     build output
```

## License

[MIT](LICENSE). This is an independent implementation, not affiliated with the tablet
vendor and containing none of its files; product names are used only to describe the
supported hardware.
