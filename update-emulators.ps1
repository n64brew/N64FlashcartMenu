$ErrorActionPreference = "Stop"

$emulatorDir = "assets/emulators"
$tempDir = [System.IO.Path]::GetTempPath()
New-Item -ItemType Directory -Path $emulatorDir -Force | Out-Null

# URLs for the emulators using the latest versions as of the time of writing.
# If the URLs change or versions need updating, you will need to update them accordingly.
$neon64Url = "https://github.com/hcs64/neon64v2/releases/download/v2.0-beta.4/neon64v2b4.zip"
$sodium64Url = "https://github.com/Hydr8gon/sodium64/releases/download/release/sodium64.zip"
$smsplus64Url = "https://github.com/fhoedemakers/smsplus64/releases/download/v0.14/smsPlus64.z64"
$pressfUrl = "https://github.com/celerizer/Press-F-Ultra/releases/download/r5/Press-F.z64"
$gb64Url = "https://github.com/forkymcforkface/gb64/releases/download/v3.3/gb64-v3.3.z64"

# Get neon64
$neon64Zip = Join-Path $tempDir "neon64v2b4.zip"
Invoke-WebRequest -Uri $neon64Url -OutFile $neon64Zip
$neon64Extract = Join-Path $tempDir "neon64v2b4"
Expand-Archive -Path $neon64Zip -DestinationPath $neon64Extract -Force
Copy-Item -Path (Get-ChildItem -Path $neon64Extract -Recurse -Filter "neon64bu.rom").FullName -Destination $emulatorDir -Force

# Get sodium64
$sodium64Zip = Join-Path $tempDir "sodium64.zip"
Invoke-WebRequest -Uri $sodium64Url -OutFile $sodium64Zip
$sodium64Extract = Join-Path $tempDir "sodium64"
Expand-Archive -Path $sodium64Zip -DestinationPath $sodium64Extract -Force
Copy-Item -Path (Get-ChildItem -Path $sodium64Extract -Recurse -Filter "sodium64.z64").FullName -Destination $emulatorDir -Force

# Get smsPlus64
Invoke-WebRequest -Uri $smsplus64Url -OutFile "$emulatorDir/smsplus64.z64"

# Get Press-F Ultra
Invoke-WebRequest -Uri $pressfUrl -OutFile "$emulatorDir/Press-F.z64"

# Get gb64
# The v3.3 release is published as a raw ROM image, not a zip archive.
$gb64Download = Join-Path $tempDir "gb64-v3.3.z64"
Invoke-WebRequest -Uri $gb64Url -OutFile $gb64Download
Copy-Item -Path $gb64Download -Destination "$emulatorDir/gb.v64" -Force
Copy-Item -Path $gb64Download -Destination "$emulatorDir/gbc.v64" -Force

Write-Host "All emulators downloaded and placed in $emulatorDir."

# # Delete .gitkeep file if it exists as the directory is now populated
# $gitkeep = Join-Path $emulatorDir ".gitkeep"
# if (Test-Path $gitkeep) {
#     Remove-Item $gitkeep
# }
