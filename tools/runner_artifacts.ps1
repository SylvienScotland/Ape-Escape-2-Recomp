# Local checks against stale and mixed outputs. No signing keys or game files involved.
function Get-RunnerLayout {
    param([string]$Root, [ValidateSet('Debug','RelWithDebInfo','Release')][string]$Config,
          [ValidateSet('private','public')][string]$Mode)
    $build = Join-Path $Root "out\runner-$Mode"
    $dir = Join-Path $build "ps2xRuntime\$Config"
    [pscustomobject]@{
        Build = $build
        Directory = $dir
        Exe = Join-Path $dir 'ps2EntryRunner.exe'
        Receipt = Join-Path $dir 'ape2-build.json'
        Config = $Config
        Mode = $Mode
    }
}

function Get-RunnerFiles([string]$Directory) {
    Get-Item -LiteralPath (Join-Path $Directory 'ps2EntryRunner.exe') -ErrorAction Stop
    Get-ChildItem -LiteralPath $Directory -File -Filter '*.dll' -ErrorAction Stop
}

function Write-RunnerReceipt($Layout) {
    $files = @(foreach ($file in Get-RunnerFiles $Layout.Directory) {
        [pscustomobject]@{ name = $file.Name; sha256 = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash }
    })
    [pscustomobject]@{ mode = $Layout.Mode; config = $Layout.Config; files = $files } |
        ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $Layout.Receipt -Encoding UTF8
}

function Assert-RunnerFiles($Layout, [string]$Directory) {
    if (-not (Test-Path -LiteralPath $Layout.Receipt -PathType Leaf)) {
        throw "Missing runner receipt. Rebuild $($Layout.Mode) $($Layout.Config) with build_windows.ps1."
    }
    $record = Get-Content -LiteralPath $Layout.Receipt -Raw | ConvertFrom-Json
    if ($record.mode -cne $Layout.Mode -or $record.config -cne $Layout.Config) {
        throw 'Runner mode or configuration mismatch.'
    }
    $files = @(Get-RunnerFiles $Directory)
    if ($files.Count -ne @($record.files).Count) { throw 'Runner file list changed.' }
    foreach ($file in $files) {
        $entry = @($record.files | Where-Object { $_.name -ceq $file.Name })
        if ($entry.Count -ne 1 -or $entry[0].sha256 -cne (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash) {
            throw "Runner file changed: $($file.Name)"
        }
    }
}
