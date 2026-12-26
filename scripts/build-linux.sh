#!/usr/bin/env bash
# Builds, tests and packages one ST plug-in on Linux (or the shell's own tests when --plugin is left out).
# The GitHub workflows run this in an Ubuntu 22.04 container; it works the same on any PC with that or something newer.
#
#   scripts/build-linux.sh --plugin ../st-sat --tests StSatDspTests,StSatPluginTests
#   scripts/build-linux.sh                       # the shell's unit tests
#   scripts/build-linux.sh --install-packages    # first, once: compiler, libraries and a virtual screen (apt, as root)
#
#   --snapshot-test <name>   the test that takes --snapshot <dir>; default: the last of --tests
#   --skip-pluginval
#
# Results: <plugin>/dist/<Slug>-<version>-Linux.tar.gz and <plugin>/dist/test-results (logs, editor pictures).
# Every check runs even when an earlier one failed; the exit code is 1 if any did.
set -uo pipefail

SHELL_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
NEWEST_GLIBC=2.35      # what the plug-ins may need: Ubuntu 22.04's. Building there keeps the other libraries as old.
PLUGIN=""; TESTS=(); SNAPSHOT_TEST=""; PLUGINVAL=1; PACKAGES=0
while [[ $# -gt 0 ]]; do
    case "$1" in
        --plugin) PLUGIN="$2"; shift 2 ;;
        --tests) IFS=, read -ra TESTS <<< "$2"; shift 2 ;;
        --snapshot-test) SNAPSHOT_TEST="$2"; shift 2 ;;
        --skip-pluginval) PLUGINVAL=0; shift ;;
        --install-packages) PACKAGES=1; shift ;;
        *) echo "unknown option $1" >&2; exit 1 ;;
    esac
done

die() { echo "::error::$1"; exit 1; }

#----------------------------------------------------------------------------------------------------------------------
if [[ $PACKAGES -eq 1 ]]; then
    set -e
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -q
    llvm=""
    if apt-cache show clang-15 > /dev/null 2>&1; then llvm="-15"; fi    # Ubuntu 22.04's own "clang" is 14
    apt-get install -yq --no-install-recommends \
        "clang$llvm" "lld$llvm" "llvm$llvm" g++ cmake ninja-build pkg-config git ca-certificates curl unzip python3-pip \
        libasound2-dev libfreetype-dev libfontconfig1-dev fonts-dejavu-core \
        libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxi-dev libxinerama-dev libxrandr-dev libxrender-dev \
        libgl-dev libegl-dev libxtst-dev xvfb openbox gdb
    cmakeVersion="$(cmake --version | sed -n 's/^cmake version //p')"
    if [[ "$(printf '%s\n' 3.24 "$cmakeVersion" | sort -V | head -1)" != 3.24 ]]; then pip3 install -q "cmake==3.31.*"; fi
    exit 0
fi

FAILED=(); SUMMARY=()
note() { # 0 = passed, what
    if [[ $1 -eq 0 ]]; then SUMMARY+=("- pass: $2")
    else SUMMARY+=("- **FAIL**: $2"); FAILED+=("$2"); echo "::error::$2"; fi
}

# Runs a program with a time limit, output to a log that is shown folded.
run() { # name, minutes, program, arguments...
    local name="$1" minutes="$2" program="$3" log="$RESULTS/$1.log" status=0
    shift 3
    if [[ ! -x "$program" ]]; then note 1 "$name (the program was not built)"; return; fi
    timeout --kill-after=10 "${minutes}m" "$program" "$@" > "$log" 2>&1 || status=$?
    echo "::group::$name"; cat "$log"; echo "::endgroup::"
    case $status in
        0) note 0 "$name" ;;
        124|137) note 1 "$name (stopped after $minutes minutes)" ;;
        *) note 1 "$name (exit code $status)"; grep -E "FAIL|rror" "$log" | head -40 | sed 's/^/    /'
           if [[ $status -gt 128 ]]; then showCrash "$name" "$minutes" "$program" "$@"; fi ;;
    esac
}

# After a crash: runs the program again in the debugger (it may take more than one try) and shows where every thread was.
showCrash() { # name, minutes, program, arguments...
    local name="$1" minutes="$2" program="$3" log="$RESULTS/$1 crash.log"
    shift 3
    command -v gdb > /dev/null || { echo "gdb is not installed: no stack trace"; return; }
    for _ in 1 2 3; do
        timeout --kill-after=10 "${minutes}m" gdb -q -batch -iex "set debug-file-directory $BUILD/symbols:/usr/lib/debug" \
            -ex "set print thread-events off" -ex run -ex "bt 60" -ex "thread apply all bt 30" --args "$program" "$@" > "$log" 2>&1
        if grep -q "received signal" "$log"; then
            echo "::group::$name: where it crashed"; sed -n '/received signal/,$p' "$log" | cut -c1-500 | head -400; echo "::endgroup::"
            return
        fi
    done
    echo "$name did not crash again in the debugger"
}

# pluginval, inside the debugger. Version 1.0.4 has a crash of its own, in about 1 of 50 runs: when it closes the plug-in, an
# event can still reach the handlers of its run loop, which are gone by then (JUCE has fixed that since). Only that crash,
# told by the top of its stack, gets another try. Every other one is a failure, also further up from that same function: it
# is what calls the plug-in for its events.
runPluginval() { # program, arguments...
    local log="$RESULTS/pluginval.log" status result
    if ! command -v gdb > /dev/null; then run "pluginval" 15 "$@"; return; fi
    for _ in 1 2 3 4 5; do
        status=0
        timeout --kill-after=10 15m gdb -q -batch -iex "set debug-file-directory $BUILD/symbols:/usr/lib/debug" \
            -ex "set print thread-events off" -ex run -ex "bt 60" -ex "thread apply all bt 30" --args "$@" > "$log" 2>&1 || status=$?
        if grep -q "received signal" "$log"; then result="crashed"
        elif grep -q "exited normally" "$log"; then result=""
        elif [[ $status -eq 124 || $status -eq 137 ]]; then result="stopped after 15 minutes"
        else result="$(grep -o "exited with code [0-9]*" "$log" || echo "did not finish")"; fi
        if [[ "$result" != crashed ]] || ! sed -n '/received signal/,/^Thread /p' "$log" | grep -qE '^#[01] .*RunLoop::Impl::registerEventHandler'; then break; fi
        echo "pluginval crashed in its own run loop while closing the plug-in: once more"
        result="crashed in its own run loop, five times"
    done
    echo "::group::pluginval"; cut -c1-500 "$log"; echo "::endgroup::"
    [[ -z "$result" ]]; note $? "pluginval${result:+ ($result)}"
}

# Takes the names and line numbers out of what ships, and keeps them for showCrash (found by the binary's build id).
stripBinary() { # file
    local id
    id="$(readelf -n "$1" | sed -n 's/.*Build ID: //p')"
    if [[ -n "$id" ]]; then
        mkdir -p "$BUILD/symbols/.build-id/${id:0:2}"
        "$(llvm llvm-objcopy)" --only-keep-debug "$1" "$BUILD/symbols/.build-id/${id:0:2}/${id:2}.debug"
    fi
    "$(llvm llvm-strip)" --strip-unneeded "$1"
}

artefact() { # target -> its program
    find "$BUILD" -type f -path "*/$1_artefacts/*" -name "$1" -print -quit
}

llvm() { command -v "$1-15" || command -v "$1" || die "$1 is not installed (scripts/build-linux.sh --install-packages)"; }

configure() { # source folder, more options...
    local source="$1" link="-fuse-ld=lld -Wl,--build-id"; shift
    cmake -S "$source" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_COMPILER="$(llvm clang)" -DCMAKE_CXX_COMPILER="$(llvm clang++)" \
        -DCMAKE_AR="$(llvm llvm-ar)" -DCMAKE_RANLIB="$(llvm llvm-ranlib)" \
        -DCMAKE_C_FLAGS=-gline-tables-only -DCMAKE_CXX_FLAGS=-gline-tables-only \
        "-DCMAKE_EXE_LINKER_FLAGS=$link" "-DCMAKE_MODULE_LINKER_FLAGS=$link" "-DCMAKE_SHARED_LINKER_FLAGS=$link" \
        "$@" || die "CMake failed"
}

# A screen for the editors: the one there is, or a virtual one with a small window manager.
startScreen() {
    if [[ -n "${DISPLAY:-}" ]]; then return; fi
    export DISPLAY=:87
    Xvfb "$DISPLAY" -screen 0 1920x1200x24 -nolisten tcp > /dev/null 2>&1 &
    trap 'kill $(jobs -p) 2> /dev/null' EXIT
    for _ in {1..50}; do [[ -S /tmp/.X11-unix/X87 ]] && break; sleep 0.1; done
    openbox > /dev/null 2>&1 &
    sleep 1
}

# What a binary needs from the system: nothing that isn't on every desktop, and no newer C library than ours.
checkNeeds() { # file, name
    local needs newest other
    needs="$(readelf -d "$1" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' | sort | tr '\n' ' ')"
    newest="$(objdump -T "$1" | grep -o 'GLIBC_[0-9.]*' | sort -Vu | tail -1)"
    newest="${newest#GLIBC_}"
    echo "$2 needs: $needs(glibc $newest)"
    other="$(tr ' ' '\n' <<< "$needs" | grep -vE '^(lib(c|m|dl|rt|pthread|asound|freetype|fontconfig)\.so\.[0-9]+|ld-linux-x86-64\.so\.2|)$' | tr '\n' ' ')"
    [[ -z "${other// /}" ]]; note $? "$2 needs only the desktop's own libraries${other:+ (also: $other)}"
    [[ -n "$newest" && "$(printf '%s\n' "$NEWEST_GLIBC" "$newest" | sort -V | tail -1)" == "$NEWEST_GLIBC" ]]
    note $? "$2 runs with glibc $NEWEST_GLIBC (needs $newest)"
}

finish() {
    if [[ -n "${GITHUB_STEP_SUMMARY:-}" ]]; then printf '%s\n' "${SUMMARY[@]}" >> "$GITHUB_STEP_SUMMARY"; fi
    printf '\nSummary\n'; printf '%s\n' "${SUMMARY[@]}"
    if [[ ${#FAILED[@]} -gt 0 ]]; then echo "${#FAILED[@]} FAILED"; exit 1; fi
    echo "ALL PASSED"
}

export LC_ALL=C.UTF-8

#----------------------------------------------------------------------------------------------------------------------
if [[ -z "$PLUGIN" ]]; then
    BUILD="$SHELL_DIR/build-linux"
    RESULTS="$SHELL_DIR/dist/test-results"
    mkdir -p "$RESULTS"
    configure "$SHELL_DIR" -DST_SHELL_BUILD_TESTS=ON
    cmake --build "$BUILD" -- -k 0 || die "The build failed"
    startScreen
    run "ST DSP Tests" 15 "$(artefact st_dsp_tests)"
    run "ST Mod Tests" 15 "$(artefact StModTests)"
    run "ST Shell Tests" 15 "$(artefact StShellTests)"
    run "ST Reverb Tests" 15 "$(artefact StReverbTests)"
    finish
    exit
fi

ROOT="$(cd "$PLUGIN" && pwd)" || die "no such folder: $PLUGIN"
BUILD="$ROOT/build-linux"
DIST="$ROOT/dist"
RESULTS="$DIST/test-results"
VERSION="$(sed -n 's/^project([A-Za-z0-9_]* VERSION \([0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")"
TARGET="$(sed -n 's/^st_add_plugin(\([A-Za-z0-9_]*\).*/\1/p' "$ROOT/CMakeLists.txt")"
PRODUCT="$(sed -n 's/.*PRODUCT_NAME  *"\(.*\)".*/\1/p' "$ROOT/CMakeLists.txt" | head -1)"
SLUG="${PRODUCT// /-}"
[[ -n "$VERSION" && -n "$TARGET" && -n "$PRODUCT" ]] || die "can't read the plug-in's name and version from $ROOT/CMakeLists.txt"
if [[ -z "$SNAPSHOT_TEST" && ${#TESTS[@]} -gt 0 ]]; then SNAPSHOT_TEST="${TESTS[-1]}"; fi
mkdir -p "$RESULTS"

echo "==> $PRODUCT $VERSION ($TARGET)"
configure "$ROOT" "-DST_SHELL_DIR=$SHELL_DIR" "-D${TARGET^^}_BUILD_TESTS=ON" -DST_SHELL_BUILD_TESTS=ON -DST_COPY_AFTER_BUILD=OFF
cmake --build "$BUILD" --target "${TARGET}_VST3" "${TARGET}_Standalone" StVst3HostTests ${TESTS[@]+"${TESTS[@]}"} -- -k 0 || die "The build failed"

ART="$BUILD/${TARGET}_artefacts/Release"
VST3="$ART/VST3/$PRODUCT.vst3"
SO="$VST3/Contents/x86_64-linux/$PRODUCT.so"
APP="$ART/Standalone/$PRODUCT"
shopt -s nullglob
HELPERS=("$VST3/Contents/Helpers/"* "$ART/Standalone/Helpers/"*)    # ST Split's scanner
shopt -u nullglob
for f in "$SO" "$APP" ${HELPERS[@]+"${HELPERS[@]}"}; do stripBinary "$f"; done    # first: what is tested is what ships

checkNeeds "$SO" "the VST3"
checkNeeds "$APP" "the standalone program"
if [[ ${#HELPERS[@]} -gt 0 ]]; then checkNeeds "${HELPERS[0]}" "$(basename "${HELPERS[0]}")"; fi
symbols="$(nm -D --defined-only "$SO" | awk '{ print $3 }' | sort | tr '\n' ' ')"
[[ "$symbols" == "GetPluginFactory ModuleEntry ModuleExit " ]]; note $? "the VST3 exports only its entry points"
[[ "$symbols" == "GetPluginFactory ModuleEntry ModuleExit " ]] || echo "exports: ${symbols:0:2000}"

# ---- The plug-in's own tests (where kept pictures and new ones differ: testing/st_pictures.h)
export ST_TEST_PICTURES="$RESULTS/differences"
startScreen
for t in ${TESTS[@]+"${TESTS[@]}"}; do
    if [[ "$t" == StSatDspTests ]]; then run "$t" 25 "$(artefact "$t")" --test
    else run "$t" 25 "$(artefact "$t")"; fi
done
if [[ -n "$SNAPSHOT_TEST" ]]; then
    run "$SNAPSHOT_TEST snapshots" 15 "$(artefact "$SNAPSHOT_TEST")" --snapshot "$RESULTS/snapshots"
    pictures="$(find "$RESULTS/snapshots" -name '*.png' 2> /dev/null | wc -l)"
    [[ "$pictures" -gt 0 ]]; note $? "editor snapshots written ($pictures)"
fi

# ---- The built bundle, loaded like a DAW does
HOST="$(artefact StVst3HostTests)"
run "VST3 host test" 15 "$HOST" --snapshots "$RESULTS/window" "$VST3"
if [[ $PLUGINVAL -eq 1 ]]; then
    if [[ ! -x "$BUILD/pluginval/pluginval" ]]; then
        curl -fsSL -o "$BUILD/pluginval.zip" "https://github.com/Tracktion/pluginval/releases/download/v1.0.4/pluginval_Linux.zip" \
            && sha256sum "$BUILD/pluginval.zip" && unzip -qo "$BUILD/pluginval.zip" -d "$BUILD/pluginval" && chmod +x "$BUILD/pluginval/pluginval"
    fi
    runPluginval "$BUILD/pluginval/pluginval" --strictness-level 8 --validate-in-process --timeout-ms 300000 --validate "$VST3"
fi

# For the test of all plug-ins together (linux-family.yml)
mkdir -p "$DIST/test-tools"
cp "$HOST" "$DIST/test-tools/"

# ---- The standalone app starts and stays up
"$APP" > "$RESULTS/standalone.log" 2>&1 &
pid=$!
sleep 8
kill -0 $pid 2> /dev/null; note $? "standalone app starts"
kill -9 $pid 2> /dev/null
wait $pid 2> /dev/null

# ---- Package (in a new folder, so nothing old can end up in it)
stage="$(mktemp -d)" || die "no temporary folder"
folder="$stage/$PRODUCT $VERSION"
mkdir "$folder"
cp -R "$VST3" "$APP" "$folder/"
if [[ -d "$ART/Standalone/Helpers" ]]; then cp -R "$ART/Standalone/Helpers" "$folder/"; fi
install -m 755 "$SHELL_DIR/resources/linux/install.sh" "$folder/install.sh"
sed "s/@PRODUCT@/$PRODUCT/g; s/@VERSION@/$VERSION/g" "$SHELL_DIR/resources/linux/INSTALL.txt" > "$folder/INSTALL.txt"
"$SHELL_DIR/scripts/add-licenses.sh" "$folder" "$PRODUCT $VERSION" "$ROOT" || die "no license texts"
chmod -R u+rwX,go+rX,go-w "$folder"
tar -C "$stage" --owner=0 --group=0 --numeric-owner -czf "$DIST/$SLUG-$VERSION-Linux.tar.gz" "$PRODUCT $VERSION" || die "packaging failed"
rm -r "${stage:?}"
tar -tvzf "$DIST/$SLUG-$VERSION-Linux.tar.gz"
ls -lh "$DIST/$SLUG-$VERSION-Linux.tar.gz"

finish
