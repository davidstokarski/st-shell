# Releasing a plugin

Every ST plugin repo ships its binaries as a GitHub Release with one zip containing only the plugin bundles:

```
ST <Name> <version>/
  INSTALL.txt
  LICENSE.txt                 # the AGPL, with links to the source code of exactly this build
  THIRD-PARTY-LICENSES.txt    # JUCE, Inter and the libraries inside JUCE
  ST <Name>.vst3
  ST <Name>.component
```

The README links to the stable asset name so the link never changes:
`https://github.com/davidstokarski/<repo>/releases/latest/download/<Slug>-macOS.zip`

## How (copy ST Sat's script)

`st-sat/scripts/release.sh` is the template — copy it and change `PRODUCT`, `SLUG`, `TARGET`. It:

1. configures `build-release` with `-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DST_BUILD_STANDALONE=OFF -DST_COPY_AFTER_BUILD=OFF`
   and the minimum macOS (11.0)
2. builds the `<Target>_VST3` and `<Target>_AU` targets, and stops unless every binary has both slices and really
   runs from macOS 11 on (`vtool -show-build`, "minos")
3. stages the bundles, ad-hoc signs them (`codesign --force --deep --sign -`), writes `INSTALL.txt`
   and adds the license texts with the shell's `scripts/add-licenses.sh`
4. zips with `ditto -c -k --norsrc --noextattr --noqtn --keepParent` (no `__MACOSX` clutter) as both
   `<Slug>-<version>-macOS.zip` and `<Slug>-macOS.zip`
5. creates the GitHub release `v<version>` or replaces its assets (`gh release upload --clobber`)

`CMAKE_OSX_DEPLOYMENT_TARGET` and `CMAKE_OSX_ARCHITECTURES` must be set *before* `project()` in the plug-in's `CMakeLists.txt`.
After it they do nothing, and the plug-in then only loads on the macOS version of the Mac that built it, or newer.

Bump `project(<Name> VERSION x.y.z)` in the plugin's `CMakeLists.txt` before releasing a new version.

## Windows

GitHub builds and tests the Windows zip on every push ([WINDOWS.md](WINDOWS.md)). After the macOS release, add it to the
same release: `st-shell/scripts/release-windows.sh st-<name>`. It only takes a build that passed for the release's own
commit, and uploads `<Slug>-<version>-Windows.zip` and the stable `<Slug>-Windows.zip`.

`--ref main` takes the newest commit of `main` instead (its version must still be the release's). `release-windows.sh
--bundle` adds the public plug-ins in one Windows zip to st-shell's latest bundle release; run it after the plug-ins'
own.

## Linux

The same with `scripts/release-linux.sh` ([LINUX.md](LINUX.md)): `<Slug>-<version>-Linux.tar.gz` and the stable
`<Slug>-Linux.tar.gz`, `--ref` and `--bundle` as above.

The website offers macOS, Windows and Linux for every plug-in, so a release isn't finished until it has all three. Make it a
draft, add the files, then publish: its links point at the latest release.

## License

The plug-ins and the shell are under the AGPL-3.0. Whoever gets a build must also get the license and the way to its source
code, so every package has `LICENSE.txt` and `THIRD-PARTY-LICENSES.txt`: `scripts/add-licenses.sh` writes them
(`build-windows.ps1` on Windows). The links in it name the commits that were built, so push before you release.

After a JUCE update, or when a plug-in starts using a library or a JUCE module that brings one, bring
`resources/licenses/THIRD-PARTY-LICENSES.txt` up to date. JUCE lists what is inside it in `JUCE.spdx.json`. Only take in code
whose license goes together with the AGPL-3.0 (MIT, BSD, ISC, zlib, Apache 2.0, GPL-3.0 do).

## Notes

- Builds are ad-hoc signed, not notarised: users may need
  `xattr -dr com.apple.quarantine <bundle>` (documented in INSTALL.txt and the README). Notarisation would need an
  Apple Developer ID.
- Run the plugin's tests and `auval` before releasing.
- `dist/` and `build-release/` are git-ignored.

## Telling users: the last step

Installed plug-ins read their newest version from the website (`/api/versions`, made from `version` in its
`src/lib/plugins.ts`) and show an update popup that leads to "Download all" ([COMPONENTS.md](COMPONENTS.md)). So change the
versions there **last**, when the release and the bundle with it are out for all three systems. The `version` must equal the
plug-in's `project(... VERSION)`: a higher one would offer the update forever.

## The all-plug-ins bundle

`scripts/release-bundle.sh` (in st-shell) downloads every plug-in's latest release zip, puts all the bundles in one
`ST Plugins <date>/` folder with an INSTALL.txt, and publishes it as an st-shell release `bundle-<date>` (marked latest),
assets `ST-Plugins-<date>-macOS.zip` and `ST-Plugins-macOS.zip`. Run it after releasing any plug-in; for a second
bundle on the same day set `ST_BUNDLE_DATE=<date>-2`, or the first one's files are replaced. The website's
"Download all" button links to the stable
`https://github.com/davidstokarski/st-shell/releases/latest/download/ST-Plugins-macOS.zip`, and each plug-in's button to
`https://github.com/davidstokarski/<repo>/releases/latest/download/<Slug>-macOS.zip` (through its `/api/download/<slug>`
route, which counts the download), so a release shows up on the site without touching it (its version number and the update popup
excepted, see above).
