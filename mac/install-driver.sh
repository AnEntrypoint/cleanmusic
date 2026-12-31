#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
sudo mkdir -p /Library/Audio/Plug-Ins/HAL
sudo cp -R "$here/CleanMusic.driver" /Library/Audio/Plug-Ins/HAL/
sudo chown -R root:wheel /Library/Audio/Plug-Ins/HAL/CleanMusic.driver
sudo xattr -dr com.apple.quarantine /Library/Audio/Plug-Ins/HAL/CleanMusic.driver 2>/dev/null || true
sudo killall -9 coreaudiod || true
echo "CleanMusic device installed."
