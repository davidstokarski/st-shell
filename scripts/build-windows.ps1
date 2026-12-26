<#
  Builds, tests and packages one ST plug-in on Windows (or the shell's own tests when -Plugin is left out).
  The GitHub workflows run this; it works the same on any Windows PC with Visual Studio's C++ tools, CMake and Ninja.

    pwsh scripts/build-windows.ps1 -Plugin ../st-sat -Tests StSatDspTests,StSatPluginTests
    pwsh scripts/build-windows.ps1                       # the shell's unit tests

  Results: <plugin>/dist/<Slug>-<version>-Windows.zip and <plugin>/dist/test-results (logs, editor pictures).
  Every check runs even when an earlier one failed; the exit code is 1 if any did.
#>
param (
    [string]   $Plugin = "",
    [string[]] $Tests = @(),             # test executables to build and run (targets of the plug-in's tests/CMakeLists.txt)
    [string]   $SnapshotTest = "",       # the one that takes --snapshot <dir>; default: the last of -Tests
    [switch]   $SkipPluginval
)

$ErrorActionPreference = "Stop"
$PSNativeCommandUseErrorActionPreference = $false
$shell = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$failed = [System.Collections.Generic.List[string]]::new()
$summary = [System.Collections.Generic.List[string]]::new()

function Note ([bool] $ok, [string] $what) {
    $script:summary.Add($(if ($ok) { "- pass: $what" } else { "- **FAIL**: $what" }))
    if (-not $ok) { $script:failed.Add($what); Write-Host "::error::$what" }
}

# Visual Studio's compiler environment (a no-op inside a developer prompt).
if (-not $env:VCINSTALLDIR) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw "Visual Studio's C++ tools are not installed" }
    cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" > nul && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
    }
}

# Runs a program with a time limit, output to a log that is shown folded. Returns $true for exit code 0.
function Run ([string] $name, [string] $exe, [string[]] $arguments, [int] $minutes = 15) {
    if (-not $exe) { Note $false "$name (the program was not built)"; return $false }
    $log = Join-Path $results "$name.log"
    $quoted = $arguments | ForEach-Object { if ($_ -match '\s') { "`"$_`"" } else { $_ } }
    $start = @{ FilePath = $exe; PassThru = $true; NoNewWindow = $true; RedirectStandardOutput = $log; RedirectStandardError = "$log.err" }
    if ($quoted) { $start.ArgumentList = $quoted }
    $p = Start-Process @start
    $null = $p.Handle   # keeps the exit code readable after it ends
    $inTime = $p.WaitForExit($minutes * 60000)
    if (-not $inTime) { $p.Kill($true) }
    else { $p.WaitForExit() }
    if ((Get-Item "$log.err").Length -gt 0) { Get-Content "$log.err" | Add-Content $log }
    Remove-Item "$log.err"
    Write-Host "::group::$name"
    Get-Content $log | Write-Host
    Write-Host "::endgroup::"
    $ok = $inTime -and $p.ExitCode -eq 0
    Note $ok ($name + $(if (-not $inTime) { " (stopped after $minutes minutes)" } elseif (-not $ok) { " (exit code $($p.ExitCode), 0x$('{0:X8}' -f $p.ExitCode))" } else { "" }))
    if (-not $ok) { Get-Content $log | Select-String "FAIL|rror" | Select-Object -First 40 | ForEach-Object { Write-Host "    $_" } }
    return $ok
}

function Artefact ([string] $build, [string] $target) {
    Get-ChildItem -Path $build -Recurse -Filter "$target.exe" | Where-Object { $_.FullName -match [regex]::Escape("${target}_artefacts") } |
        Select-Object -First 1 -ExpandProperty FullName
}

function SourceLink ([string] $repo) {   # the commit that is built, on GitHub
    $url = git -C $repo remote get-url origin
    if ($LASTEXITCODE -ne 0) { throw "no git remote in $repo" }
    $commit = git -C $repo rev-parse HEAD
    if ($LASTEXITCODE -ne 0) { throw "no git commit in $repo" }
    $url = $url -replace '^git@github\.com:', 'https://github.com/' -replace '^https://[^@/]*@', 'https://' -replace '\.git$', ''
    "$url/tree/$commit"
}

#---------------------------------------------------------------------------------------------------------------------
if ($Plugin -eq "") {
    $root = $shell; $build = Join-Path $root "build-windows"
    $results = Join-Path $root "dist\test-results"
    New-Item -ItemType Directory -Force $results | Out-Null
    cmake -S $root -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release -DST_SHELL_BUILD_TESTS=ON
    if ($LASTEXITCODE -ne 0) { throw "CMake failed" }
    cmake --build $build -- -k 0
    if ($LASTEXITCODE -ne 0) { throw "The build failed" }
    $null = Run "ST DSP Tests" (Artefact $build "st_dsp_tests") @()
    $null = Run "ST Mod Tests" (Artefact $build "StModTests") @()
    $null = Run "ST Shell Tests" (Artefact $build "StShellTests") @()
    $null = Run "ST Reverb Tests" (Artefact $build "StReverbTests") @()
}
else {
    $root = (Resolve-Path $Plugin).Path
    $cmakeText = Get-Content (Join-Path $root "CMakeLists.txt") -Raw
    $version = [regex]::Match($cmakeText, 'project\(\w+ VERSION ([0-9.]+)').Groups[1].Value
    $target  = [regex]::Match($cmakeText, 'st_add_plugin\((\w+)').Groups[1].Value
    $product = [regex]::Match($cmakeText, 'PRODUCT_NAME\s+"([^"]+)"').Groups[1].Value
    $slug = $product -replace ' ', '-'
    $build = Join-Path $root "build-windows"
    $dist = Join-Path $root "dist"
    $results = Join-Path $dist "test-results"
    New-Item -ItemType Directory -Force $results | Out-Null
    if ($SnapshotTest -eq "" -and $Tests.Count -gt 0) { $SnapshotTest = $Tests[-1] }

    Write-Host "==> $product $version ($target)"
    cmake -S $root -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DST_SHELL_DIR=$shell" `
          "-D$($target.ToUpper())_BUILD_TESTS=ON" -DST_SHELL_BUILD_TESTS=ON
    if ($LASTEXITCODE -ne 0) { throw "CMake failed" }
    cmake --build $build --target "${target}_VST3" "${target}_Standalone" StVst3HostTests @Tests -- -k 0
    if ($LASTEXITCODE -ne 0) { throw "The build failed" }

    $art = Join-Path $build "${target}_artefacts\Release"
    $vst3 = Join-Path $art "VST3\$product.vst3"
    $app = Join-Path $art "Standalone\$product.exe"
    $dll = Join-Path $vst3 "Contents\x86_64-win\$product.vst3"

    # ---- What the binary needs from the system: no Visual C++ runtime to install.
    $deps = (dumpbin /nologo /dependents $dll | Select-String '^\s+\S+\.dll\s*$' | ForEach-Object { $_.Line.Trim() })
    Write-Host "Depends on: $($deps -join ', ')"
    Note (-not ($deps -match '(?i)^(vcruntime|msvcp|concrt)')) "no Visual C++ runtime needed"

    # ---- The plug-in's own tests (where kept pictures and new ones differ: testing/st_pictures.h)
    $env:ST_TEST_PICTURES = Join-Path $results "differences"
    foreach ($t in $Tests) {
        $arguments = if ($t -eq "StSatDspTests") { @("--test") } else { @() }
        $null = Run $t (Artefact $build $t) $arguments 25
    }
    if ($SnapshotTest -ne "") {
        $null = Run "$SnapshotTest snapshots" (Artefact $build $SnapshotTest) @("--snapshot", (Join-Path $results "snapshots"))
        $pictures = @(Get-ChildItem (Join-Path $results "snapshots") -Filter *.png -ErrorAction SilentlyContinue).Count
        Note ($pictures -gt 0) "editor snapshots written ($pictures)"
    }

    # ---- The built bundle, loaded like a DAW does
    $null = Run "VST3 host test" (Artefact $build "StVst3HostTests") @("--snapshots", (Join-Path $results "window"), $vst3)
    if (-not $SkipPluginval) {
        $pluginval = Join-Path $build "pluginval\pluginval.exe"
        if (-not (Test-Path $pluginval)) {
            $zip = Join-Path $build "pluginval.zip"
            Invoke-WebRequest "https://github.com/Tracktion/pluginval/releases/download/v1.0.4/pluginval_Windows.zip" -OutFile $zip
            Write-Host "pluginval sha256: $((Get-FileHash $zip).Hash)"
            Expand-Archive $zip (Join-Path $build "pluginval") -Force
        }
        $null = Run "pluginval" $pluginval @("--strictness-level", "8", "--validate-in-process", "--timeout-ms", "300000", "--validate", $vst3)
    }

    # For a second machine (see ST Sat's "arm" job): the tools, without the build
    $tools = Join-Path $dist "test-tools"
    New-Item -ItemType Directory -Force $tools | Out-Null
    Copy-Item (Artefact $build "StVst3HostTests") $tools
    if (-not $SkipPluginval) { Copy-Item (Join-Path $build "pluginval\pluginval.exe") $tools }

    # ---- The standalone app starts and stays up
    $p = Start-Process $app -PassThru
    Start-Sleep 8
    $up = -not $p.HasExited
    Note $up "standalone app starts"
    if ($up) { $p.Kill() }

    # ---- Package
    $stage = Join-Path $dist "$product $version"
    if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
    New-Item -ItemType Directory $stage | Out-Null
    Copy-Item $vst3 $stage -Recurse
    Copy-Item $app $stage
    $helpers = Join-Path $art "Standalone\Helpers"
    if (Test-Path $helpers) { Copy-Item $helpers $stage -Recurse }
    Copy-Item (Join-Path $shell "resources\windows\Install.cmd") $stage
    (Get-Content (Join-Path $shell "resources\windows\INSTALL.txt") -Raw).Replace("@PRODUCT@", $product).Replace("@VERSION@", $version) |
        Set-Content (Join-Path $stage "INSTALL.txt") -NoNewline
    # The license texts, as in add-licenses.sh
    $source = "  $(SourceLink $root)`n  $(SourceLink $shell)"
    $licenses = Join-Path $shell "resources\licenses"
    (Get-Content (Join-Path $licenses "PACKAGE.txt") -Raw).Replace("@PRODUCT@", "$product $version").Replace("@SOURCE@", $source) +
        (Get-Content (Join-Path $shell "LICENSE") -Raw) | Set-Content (Join-Path $stage "LICENSE.txt") -NoNewline
    Copy-Item (Join-Path $licenses "THIRD-PARTY-LICENSES.txt") $stage

    # ---- Install.cmd, on GitHub's machines only (it writes to the system's VST3 folder). It has to put the whole bundle
    # there even if somebody had copied just the file from inside it, which has the same name.
    if ($env:GITHUB_ACTIONS) {
        $installed = Join-Path $env:CommonProgramFiles "VST3\$product.vst3"
        New-Item -ItemType Directory -Force (Split-Path $installed) | Out-Null
        if (Test-Path $installed) { Remove-Item $installed -Recurse -Force }
        Copy-Item $dll $installed
        foreach ($over in "a lone file", "an older version") {
            cmd /c "`"$(Join-Path $stage 'Install.cmd')`" < nul" | Write-Host
            $files = @($vst3, $installed) | ForEach-Object {
                $top = $_
                (Get-ChildItem $top -Recurse -File -ErrorAction SilentlyContinue |
                    ForEach-Object { "$($_.FullName.Substring($top.Length)) $((Get-FileHash $_.FullName).Hash)" } | Sort-Object) -join "`n"
            }
            Note ($files[0] -ne "" -and $files[0] -eq $files[1]) "Install.cmd installs the whole bundle over $over"
        }
        Remove-Item $installed -Recurse -Force -ErrorAction SilentlyContinue
    }

    Compress-Archive $stage (Join-Path $dist "$slug-$version-Windows.zip") -Force
    Remove-Item $stage -Recurse -Force
    Get-ChildItem $dist -Filter *.zip | Format-Table Name, Length
}

if ($env:GITHUB_STEP_SUMMARY) { $summary | Add-Content $env:GITHUB_STEP_SUMMARY }
Write-Host "`nSummary"; $summary | Write-Host
if ($failed.Count -gt 0) { Write-Host "$($failed.Count) FAILED"; exit 1 }
Write-Host "ALL PASSED"
