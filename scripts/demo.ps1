$ErrorActionPreference='Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)
& .\build\release\voice.exe demo tests/fixtures/demo.json runs/offline --fixed
if($LASTEXITCODE){throw 'Demo failed'}
Write-Host "runs/offline/answer.wav  runs/offline/stats.json  runs/offline/events.jsonl"
