# Windows

Every ST plug-in builds as a 64-bit Windows **VST3** (and a standalone `.exe` for a quick try). There is no VST2:
Steinberg no longer licenses it. No Windows PC is needed to build: GitHub's Windows machines do it on every push.

## Building and testing

`.github/workflows/windows.yml` in each plug-in repo runs [`scripts/build-windows.ps1`](../scripts/build-windows.ps1) from this
repo (the branch with the same name as the plug-in's, else `main`). It builds with Visual Studio's compiler, then runs:

| Check | What it catches |
|---|---|
| the plug-in's own tests | DSP and state differences between compilers |
| editor snapshots (`--snapshot`) | fonts, layout, drawing |
| `StVst3HostTests` ([tests/Vst3HostTests.cpp](../tests/Vst3HostTests.cpp)) | the real `.vst3` in a host: rates, block sizes, state, the editor in a real window, the shared registry |
| pluginval, strictness 8 | VST3 conformance |
| the standalone program starts | missing files or DLLs |
| `Install.cmd`, over a lone copied file and over an older version | an installation that isn't complete |
| `dumpbin /dependents` | no Visual C++ runtime to install |

Each run has two downloads: `windows-vst3` (the zip for users) and `test-results` (logs and pictures: **look at them**
after a UI change, as on macOS).

```bash
gh run list -R davidstokarski/st-sat -w Windows
gh run download <id> -R davidstokarski/st-sat -n test-results -D /tmp/st-sat-windows
```

On a Windows PC with Visual Studio's C++ tools, CMake and Ninja the same script works locally:
`pwsh scripts/build-windows.ps1 -Plugin ../st-sat -Tests StSatDspTests,StSatPluginTests`.

## Trying the plug-ins by hand

```bash
scripts/get-windows-builds.sh     # -> dist/ST-Plugins-Windows.zip: all plug-ins + Install.cmd
```

On the Windows side: copy the zip to the desktop, choose Extract All, double-click `Install.cmd`, rescan in the DAW.

**On a Mac with Apple silicon** use Windows 11 (Arm) in a virtual machine. The plug-ins and the DAW are Intel programs that Windows
translates, so use this for how things look and behave, not for CPU load, audio latency or (in UTM) smoothness.

- *Parallels Desktop* (paid, has a trial): installs Windows for you and has graphics acceleration.
- *UTM* (free): `brew install --cask utm`, then create a Windows VM from Microsoft's Windows 11 Arm64 ISO. No graphics acceleration.

In the VM install the **x64** version of a DAW (REAPER is small and has a free trial): an Arm DAW can't load Intel plug-ins.

What to look at, since the automatic checks can't judge it:

1. Every menu (preset menu, gear, right-click on a knob): dark, the right size, next to what was clicked, closes when clicking away.
2. Knobs: drag, Shift-drag, Ctrl-click, Alt-click, double-click, wheel; the pointer is back where the drag began (also on a
   second monitor and with display scaling); typing a value while the DAW has shortcuts on those keys.
3. Resizing from the corner, at 100 % and 150 % Windows display scaling, and moving the window between screens.
4. Two different ST plug-ins on different tracks: open the multiview, both should be there.
5. Save the project, close the DAW, open it: same settings. Save a user preset and show it in Explorer.
6. ST Split: scan, add a VST3 to each band, open its window, save and reopen. ST Sample: drop samples on pads.

**"VST3 scanning unavailable" in ST Split** (0.3.3 and older say no more than that): `ST Split Scanner.exe` isn't where the
plug-in looks for it, `ST Split.vst3\Contents\Helpers`. Ask whether `C:\Program Files\Common Files\VST3\ST Split.vst3` is a
folder. If it is a file, only the plug-in's binary was copied (it has the folder's name); every other ST plug-in works like
that, ST Split can't scan. If it is a folder without the scanner in it, antivirus software removed it.

## Platform differences in the code

- `st::showMenu` is an NSMenu on macOS and JUCE's menu in the ST look elsewhere (`st_shell_menus.mm` / `.cpp`).
- The process-wide registry hangs on the Objective-C runtime on macOS and on a named section on Windows
  (`st_shell_registry.mm` / `.cpp`). Its lock is `st::shared::SharedMutex`: never use pthread directly.
- `st::platform::` (`core/Platform.h`) has the key names and "Show in Finder / Explorer" for tooltips and menus. Don't write
  "Cmd" or "Option" in a string. `ModifierKeys::isCommandDown()` is already Ctrl on Windows.
- Presets: `%APPDATA%\Stokarski Studios\<Product>`. Settings: `%APPDATA%\Stokarski Studios\settings.settings`.
- `ST_COPY_AFTER_BUILD` is off by default on Windows (the VST3 folder needs administrator rights).
- The C++ runtime is linked statically; sources are compiled as UTF-8.
- Builds are not code-signed: a downloaded `.exe` or `Install.cmd` shows a SmartScreen warning. DAWs load the VST3s regardless.
- Every `juce::Image` is a Direct2D picture on the graphics card (GitHub's machines have none: a software rasteriser draws,
  on the processor). Direct2D draws later, on its own, and when a `juce::Graphics` on a picture ends JUCE reads the picture
  back into memory, which waits until it is drawn. Paint-time tests therefore paint into **ARGB** pictures: an RGB one is
  converted pixel by pixel on the way back (about 20 ms for a whole window at 2x on GitHub's machine, 2.4 ms on an M3),
  which is no part of what a window costs. ST Vox's `--paint-profile` times each component that way.
