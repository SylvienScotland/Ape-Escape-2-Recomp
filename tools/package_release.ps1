<#
  Ape Escape 2 Recomp - makes the release download: dist\Ape2Recomp-<version>.zip with
    Ape2Setup.exe        setup + launcher (setup\, built with CMake)
    game\                ps2EntryRunner.exe and its DLLs (no debug files, logs or saves)
    fonts\, THIRD_PARTY.txt, LICENSE-PS2Recomp.txt, README.txt
    launcher.ini         the version, shown by the launcher and used by its update check
  Players unzip it anywhere and run Ape2Setup.exe, which installs the game from their own disc image.
  No game disc data goes in.

    .\tools\package_release.ps1 -Version v1.0.0
#>
param(
    [Parameter(Mandatory = $true)][string]$Version,
    [string]$Ps2RecompDir = "$PSScriptRoot\..\..\PS2Recomp",
    [ValidateSet("Debug", "RelWithDebInfo", "Release")][string]$Config = "RelWithDebInfo"
)
$ErrorActionPreference = "Stop"
$Repo = (Resolve-Path "$PSScriptRoot\..").Path
$Ps2RecompDir = (Resolve-Path $Ps2RecompDir).Path
. "$PSScriptRoot\runner_artifacts.ps1"
$Layout = Get-RunnerLayout $Ps2RecompDir $Config public
Assert-RunnerFiles $Layout $Layout.Directory
$Setup = "$Repo\out\setup\Release\Ape2Setup.exe"
if (-not (Test-Path $Setup)) { throw "Build the setup first (cmake -S setup -B out\setup; cmake --build out\setup --config Release)" }

$Name = "Ape2Recomp-$Version"
$Stage = "$Repo\dist\$Name"
if (Test-Path $Stage) { Remove-Item -Recurse -Force $Stage }
New-Item -ItemType Directory -Force "$Stage\game", "$Stage\fonts" | Out-Null

Copy-Item $Setup "$Stage\Ape2Setup.exe"
foreach ($file in Get-RunnerFiles $Layout.Directory) {
    Copy-Item -LiteralPath $file.FullName -Destination "$Stage\game"
}
Assert-RunnerFiles $Layout "$Stage\game"
Copy-Item "$Repo\setup\assets\fonts\*.txt" "$Stage\fonts\"
Copy-Item "$Repo\setup\THIRD_PARTY.txt" "$Stage\"
Copy-Item "$Ps2RecompDir\LICENSE" "$Stage\LICENSE-PS2Recomp.txt"
Set-Content -Path "$Stage\launcher.ini" -Value "version = $Version" -Encoding ascii
@"
Ape Escape 2 Recompiled $Version
================================

1. Unzip this folder where you want the game to live (not in Program Files).
2. Run Ape2Setup.exe and choose your Ape Escape 2 disc image (.iso, USA version, SLUS-20685).
3. Play! Afterwards, Ape2Setup.exe (or the "Ape Escape 2 Launcher" shortcut) has the settings, save import
   from PCSX2, and updates.

In the game: F6 switches 4:3 / widescreen, F11 fullscreen, F2 takes a screenshot.

Ape Escape is a trademark of Sony Interactive Entertainment. Unofficial fan project; see THIRD_PARTY.txt.
"@ | Set-Content -Path "$Stage\README.txt" -Encoding utf8

$Zip = "$Repo\dist\$Name.zip"
if (Test-Path $Zip) { Remove-Item -Force $Zip }
Compress-Archive -Path "$Stage\*" -DestinationPath $Zip -CompressionLevel Optimal
$mb = [math]::Round((Get-Item $Zip).Length / 1MB, 1)
Write-Host "Made $Zip ($mb MB)"
