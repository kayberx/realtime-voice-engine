param([string]$Output="runs/regression-$(Get-Date -Format yyyyMMdd-HHmmss)", [switch]$Long)
$ErrorActionPreference='Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)
if(Test-Path -LiteralPath $Output){throw 'Use an empty output path'}
function Invoke-VoiceCheck {
    & .\build\release\voice.exe @args
    if($LASTEXITCODE){throw "voice failed: $args"}
}
ctest --preset release
if($LASTEXITCODE){throw 'CTest failed'}
Invoke-VoiceCheck demo tests/fixtures/demo.json "$Output/fixed" --fixed
Invoke-VoiceCheck demo tests/fixtures/demo.json "$Output/vad"
Invoke-VoiceCheck pauses "$Output/vad"
Invoke-VoiceCheck echo "$Output/echo" 30
Invoke-VoiceCheck interrupts "$Output/vad" 50
if($Long){
    Invoke-VoiceCheck compare "$Output/compare"
    Invoke-VoiceCheck soak 1800 "$Output/soak.json"
}
