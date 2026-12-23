#!/bin/sh
# Copies every .vst3 next to this file into ~/.vst3, the folder all Linux DAWs search. No administrator rights needed.
#   ./install.sh                       for you
#   sudo ./install.sh /usr/lib/vst3    for everybody on this computer
here=$(cd "$(dirname "$0")" && pwd) || exit 1
dest=${1:-${HOME:?}/.vst3}
mkdir -p "$dest" || exit 1
failed=0
for plugin in "$here"/*.vst3; do
    [ -d "$plugin" ] || continue
    name=$(basename "$plugin")
    echo "Installing $name"
    # Beside the old one first, then swapped: a DAW that is running keeps the files it has open.
    rm -rf "${dest:?}/.${name:?}.new"
    if cp -R "$plugin" "$dest/.$name.new" && rm -rf "${dest:?}/${name:?}" && mv "$dest/.$name.new" "$dest/$name"; then :; else failed=1; fi
done
if [ $failed -ne 0 ]; then echo "Something could not be copied to $dest."; exit 1; fi
echo "Done: $dest. Restart or rescan plug-ins in your DAW."
