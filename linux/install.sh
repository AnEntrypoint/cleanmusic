#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$HOME/.lv2" "$HOME/.vst3" "$HOME/.clap" "$HOME/.local/bin" "$HOME/.local/share/applications"
cp -R "$here"/cleanmusic*.lv2 "$HOME/.lv2/"
cp -R "$here"/cleanmusic*.vst3 "$HOME/.vst3/"
cp -R "$here"/cleanmusic*.clap "$HOME/.clap/"
install -m 755 "$here/cleanmusic-app" "$here/cleanmusic-cli" "$HOME/.local/bin/"
printf '[Desktop Entry]\nType=Application\nName=CleanMusic\nExec=%s\nCategories=AudioVideo;Audio;\n' "$HOME/.local/bin/cleanmusic-app" > "$HOME/.local/share/applications/cleanmusic.desktop"
echo "Installed. Start CleanMusic and press Create virtual mic."
