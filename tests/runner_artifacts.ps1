$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
. "$repo\tools\runner_artifacts.ps1"

function Expect-Rejection([scriptblock]$Action, [string]$Reason) {
    try { & $Action } catch {
        if ($_.Exception.Message -notlike "*$Reason*") { throw }
        return
    }
    throw "Expected rejection: $Reason"
}

foreach ($script in 'build_windows.ps1', 'package_release.ps1') {
    $errors = $null
    [void][System.Management.Automation.Language.Parser]::ParseFile("$repo\tools\$script", [ref]$null, [ref]$errors)
    if ($errors) { throw ($errors | Out-String) }
}
$tmp = Join-Path ([IO.Path]::GetTempPath()) ("runner test " + [guid]::NewGuid())
try {
    $public = Get-RunnerLayout $tmp Release public
    $private = Get-RunnerLayout $tmp Release private
    foreach ($layout in $public, $private) {
        New-Item -ItemType Directory -Path $layout.Directory -Force | Out-Null
        Set-Content -LiteralPath $layout.Exe -Value $layout.Mode
    }
    Write-RunnerReceipt $private
    Expect-Rejection { Assert-RunnerFiles $public $public.Directory } 'Missing runner receipt'
    Copy-Item $private.Receipt $public.Receipt
    Expect-Rejection { Assert-RunnerFiles $public $public.Directory } 'mode or configuration mismatch'
    $dll = Join-Path $public.Directory 'sample.dll'
    Set-Content $dll 'data'
    Write-RunnerReceipt $public
    Assert-RunnerFiles $public $public.Directory
    $debug = Get-RunnerLayout $tmp Debug public
    New-Item -ItemType Directory -Path $debug.Directory -Force | Out-Null
    Copy-Item $public.Receipt $debug.Receipt
    Expect-Rejection { Assert-RunnerFiles $debug $debug.Directory } 'configuration mismatch'
    Set-Content $dll 'replaced'
    Expect-Rejection { Assert-RunnerFiles $public $public.Directory } 'file changed'
    Remove-Item $dll
    Expect-Rejection { Assert-RunnerFiles $public $public.Directory } 'file list changed'
    Set-Content $dll 'data'
    # Package dummy files inside an isolated fake checkout.
    $mock = Join-Path $tmp 'fixture'
    foreach ($folder in 'tools','out\setup\Release','setup\assets\fonts') {
        New-Item -ItemType Directory -Path "$mock\$folder" -Force | Out-Null
    }
    Copy-Item "$repo\tools\runner_artifacts.ps1","$repo\tools\package_release.ps1" "$mock\tools"
    foreach ($file in 'out\setup\Release\Ape2Setup.exe','setup\assets\fonts\notice.txt','setup\THIRD_PARTY.txt') {
        Set-Content "$mock\$file" 'fixture'
    }
    Set-Content "$tmp\LICENSE" 'fixture'
    $pack = { & "$mock\tools\package_release.ps1" -Version test -Config Release -Ps2RecompDir $tmp }
    & $pack
    Expand-Archive "$mock\dist\Ape2Recomp-test.zip" -DestinationPath "$tmp\check"
    Assert-RunnerFiles $public "$tmp\check\game"
    Copy-Item $private.Exe $public.Exe -Force
    Expect-Rejection $pack 'file changed'
    Write-Host 'Runner packaging checks passed'
} finally {
    if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Force -Recurse }
}
