$ErrorActionPreference='Stop'
Set-Location $PSScriptRoot
& .\voice.exe demo tests/fixtures/demo.json runs/offline --fixed
if($LASTEXITCODE){throw 'Demo failed'}
