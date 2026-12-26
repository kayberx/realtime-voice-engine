param([switch]$CleanCheck,[switch]$NoSpeech)
$ErrorActionPreference='Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)
$dir='build/release'
if($CleanCheck){$dir='build/check-'+[guid]::NewGuid().ToString('N').Substring(0,8)}
$local=if($NoSpeech){'OFF'}else{'ON'}
cmake --preset release -B $dir "-DVOICE_LOCAL=$local"
if($LASTEXITCODE){throw 'Configure failed'}
cmake --build $dir
if($LASTEXITCODE){throw 'Build failed'}
ctest --test-dir $dir --output-on-failure
if($LASTEXITCODE){throw 'CTest failed'}
& "$dir/voice.exe" demo tests/fixtures/demo.json "$dir/demo" --fixed
if($LASTEXITCODE){throw 'Demo failed'}
Write-Host "Release ready in $dir"
