param([string]$Build='build/release')
$ErrorActionPreference='Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)
$dir='dist/voice-win-x64'
if((Test-Path $dir) -or (Test-Path "$dir.zip")){throw 'Select a fresh release location'}
New-Item -ItemType Directory "$dir/tests" -Force | Out-Null
Copy-Item tests/fixtures "$dir/tests/" -Recurse
Copy-Item "$Build/voice.exe","$Build/sherpa-onnx-c-api.dll","$Build/onnxruntime.dll",README.md,.env.example $dir
Copy-Item docs "$dir/" -Recurse
Copy-Item scripts/run.ps1 $dir
if(Test-Path "$dir/.env"){throw 'Unexpected config file'}
& "$dir/run.ps1"
if($LASTEXITCODE){throw 'Release demo failed'}
Set-Location (Split-Path $PSScriptRoot -Parent)
Compress-Archive -Path "$dir/voice.exe","$dir/*.dll","$dir/tests","$dir/docs","$dir/README.md","$dir/run.ps1","$dir/.env.example" -DestinationPath "$dir.zip"
