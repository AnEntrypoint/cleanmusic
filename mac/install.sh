#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$HOME/Library/Audio/Plug-Ins/VST3" "$HOME/Library/Audio/Plug-Ins/CLAP" "$HOME/Library/Audio/Plug-Ins/LV2" "$HOME/Applications"
cp -R "$here/cleanmusic.vst3" "$HOME/Library/Audio/Plug-Ins/VST3/"
cp -R "$here/cleanmusic.clap" "$HOME/Library/Audio/Plug-Ins/CLAP/"
cp -R "$here/cleanmusic.lv2" "$HOME/Library/Audio/Plug-Ins/LV2/"
cp -R "$here/CleanMusic.app" "$HOME/Applications/"
xattr -dr com.apple.quarantine "$HOME/Applications/CleanMusic.app" "$HOME/Library/Audio/Plug-Ins/VST3/cleanmusic.vst3" "$HOME/Library/Audio/Plug-Ins/CLAP/cleanmusic.clap" "$HOME/Library/Audio/Plug-Ins/LV2/cleanmusic.lv2" 2>/dev/null || true
echo "Installed. For the virtual microphone run install-driver.sh from the macos-driver download."
