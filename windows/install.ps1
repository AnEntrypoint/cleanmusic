$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$vst3 = Join-Path $env:LOCALAPPDATA 'Programs\Common\VST3'
$clap = Join-Path $env:LOCALAPPDATA 'Programs\Common\CLAP'
$lv2 = Join-Path $env:APPDATA 'LV2'
$app = Join-Path $env:LOCALAPPDATA 'Programs\CleanMusic'
New-Item -ItemType Directory -Force -Path $vst3, $clap, $lv2, $app | Out-Null
Copy-Item -Recurse -Force (Join-Path $here 'cleanmusic*.vst3') $vst3
Copy-Item -Recurse -Force (Join-Path $here 'cleanmusic*.clap') $clap
Copy-Item -Recurse -Force (Join-Path $here 'cleanmusic*.lv2') $lv2
Copy-Item -Force (Join-Path $here 'cleanmusic-app.exe'), (Join-Path $here 'cleanmusic-cli.exe') $app
Write-Host "Installed to $app. For a virtual microphone install VB-CABLE from https://vb-audio.com/Cable/"
