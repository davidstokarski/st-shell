# Linux

Every ST plug-in builds as a 64-bit (Intel / AMD) Linux **VST3** and a standalone program for a quick try. No Linux PC is
needed to build: GitHub does it on every push, as for [Windows](WINDOWS.md).

## Building and testing

`.github/workflows/linux.yml` in each plug-in repo runs [`scripts/build-linux.sh`](../scripts/build-linux.sh) from this
repo (the branch with the same name as the plug-in's, else `main`), in an Ubuntu 22.04 container. It builds with clang, as on
macOS, then runs:

| Check | What it catches |
|---|---|
| libraries and glibc the binaries need | something users would have to install; systems older than Ubuntu 22.04 are not supported |
| exported symbols | plug-ins in one DAW getting mixed up with each other's code |
| the plug-in's own tests | DSP and state differences between compilers |
| editor snapshots (`--snapshot`) | fonts, layout, drawing |
| `StVst3HostTests` ([tests/Vst3HostTests.cpp](../tests/Vst3HostTests.cpp)) | the real `.vst3` in a host: rates, block sizes, state, the editor in a real window (a virtual screen), a real click on the gear, the shared registry |
| pluginval, strictness 8 | VST3 conformance (version 1.0.4 now and then crashes by itself while closing a plug-in; the script knows that one crash by its stack and tries again) |
| the standalone program starts | missing files or libraries |

A program that crashes is run again in the debugger; its stack is in the log and in `test-results` (`<name> crash.log`).
pluginval runs in the debugger from the start, so its stack is in `pluginval.log`.

Each run has two downloads: `linux-vst3` (the archive for users) and `test-results` (logs and pictures: **look at them**
after a UI change, as on macOS). The "Linux family" workflow in this repo hosts all plug-ins in one process.

```bash
gh run list -R davidstokarski/st-sat -w Linux
gh run download <id> -R davidstokarski/st-sat -n test-results -D /tmp/st-sat-linux
```

On a Linux PC (Ubuntu / Debian for the first line) the same script works locally:

```bash
sudo scripts/build-linux.sh --install-packages
scripts/build-linux.sh --plugin ../st-sat --tests StSatDspTests,StSatPluginTests
```

## Trying the plug-ins by hand

```bash
scripts/get-linux-builds.sh     # -> dist/ST-Plugins-Linux.tar.gz: all plug-ins + install.sh
```

On the Linux side: unpack it, run `./install.sh` (copies to `~/.vst3`), rescan in the DAW (REAPER, Bitwig and Ardour have
Linux versions). What to look at is the list in [WINDOWS.md](WINDOWS.md#trying-the-plug-ins-by-hand), plus dragging files
onto ST Sample from the file manager, and a Wayland desktop (the plug-ins are X11 windows, through XWayland).

## Platform differences in the code

- **Message threads.** On macOS and Windows every plug-in in a DAW shares one message thread. On Linux JUCE gives each
  plug-in a message thread of its own until the host hands over its event loop, usually when the window opens. So two ST
  plug-ins in one process can be on different threads: whatever one asks of another goes through `callOnMessageThread` in
  `state/InstanceRegistry.cpp`, never directly.
- A host may hand over its event loop only together with a window. JUCE doesn't start its own message thread again when that
  window closes, so in such a host timers and async calls rest until a window is open. Audio must never wait for them.
- The process-wide registry hangs on a memfd (`st_shell_registry.cpp`): a small file in memory that every plug-in finds
  through `/proc/self/fd`.
- Link `st::st_portable` into everything that ships (`st_add_plugin` does): the C++ runtime goes into the binary and a
  missing symbol fails the build. `cmake/vst3-exports.map` is the list of what a VST3 shows to the outside: its entry points.
- The compiler is clang 15, the newest one Ubuntu 22.04 has. A lambda can't capture a structured binding there
  (`auto [a, b]`): use the pair itself, or plain variables.
- No global may be built from another one that is set up when the plug-in loads, such as the parameter ids: with this
  compiler the ids can come second, and the plug-in crashes on load (ST Vox did). Make it a function.
- `st::showMenu` is JUCE's menu in the ST look, as on Windows. `st::platform::` has the key names.
- Presets: `~/.config/Stokarski Studios/<Product>`. Settings: `~/.config/Stokarski Studios/settings.settings`.
- `ST_COPY_AFTER_BUILD` installs to `~/.vst3`.
- JUCE has no https here without libcurl, so the update check (`state/UpdateCheck.cpp`) runs `curl` or `wget` as a program.
- There is no graphics card involved in drawing: JUCE draws on the processor.
