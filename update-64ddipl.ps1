$ErrorActionPreference = "Stop"

$iplDir = "assets/64ddipl"
$tempDir = [System.IO.Path]::GetTempPath()
$ddiplUrl = "https://64dd.org/download/sc64_64ddipl.zip"
$ddiplZip = Join-Path $tempDir "sc64_64ddipl.zip"
$ddiplExtract = Join-Path $tempDir "sc64_64ddipl"

New-Item -ItemType Directory -Path $iplDir -Force | Out-Null
Invoke-WebRequest -Uri $ddiplUrl -OutFile $ddiplZip
Expand-Archive -Path $ddiplZip -DestinationPath $ddiplExtract -Force
Get-ChildItem -Path $ddiplExtract -Recurse -Filter "*.n64" |
    Copy-Item -Destination $iplDir -Force

Write-Host "All 64DD IPLs downloaded and placed in $iplDir."
