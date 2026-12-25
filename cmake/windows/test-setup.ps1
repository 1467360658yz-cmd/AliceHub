param([Parameter(Mandatory)][string]$Installer)
$ErrorActionPreference = 'Stop'
$destination = Join-Path $env:RUNNER_TEMP "AliceHub Setup $([guid]::NewGuid())"
$save = Join-Path $destination 'AliceHub-data\saves\test.sav'
$backup = Join-Path $destination 'AliceHub-data\backups\test.zip'

function Invoke-Setup([string]$Program, [string]$Options) {
    $log = Join-Path $env:RUNNER_TEMP "setup-$([guid]::NewGuid()).log"
    $Options += " /LOG=`"$log`""
    $process = Start-Process -FilePath $Program -Wait -PassThru -ArgumentList "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART $Options"
    if (Test-Path $log) {
        Select-String -LiteralPath $log -Pattern 'Preserving modified|Removing original|Skipping unreadable' | ForEach-Object { $_.Line }
    }
    if ($process.ExitCode -ne 0) { throw "$Program exited with $($process.ExitCode)" }
}

function Assert-Data {
    foreach ($path in $save, $backup) {
        if ([IO.File]::ReadAllText($path) -cne 'preserve') { throw "Changed user file $path" }
    }
}

$dirOption = "/DIR=`"$destination`""
Invoke-Setup $Installer $dirOption
foreach ($path in $save, $backup) {
    New-Item -ItemType Directory -Path (Split-Path $path) -Force | Out-Null
    [IO.File]::WriteAllText($path, 'preserve')
}
if (Get-ChildItem $destination -Filter '*.pdb' -Recurse -File) { throw 'Debug symbols installed' }
$share = Join-Path $destination 'engines\share'
if (Test-Path (Join-Path $share 'alicehub\fonts\mincho.ttf')) { throw 'Redundant mincho.ttf installed' }
if (Test-Path (Join-Path $share 'alicehub\artwork')) { throw 'Unused SDL Hub artwork installed' }
$legacy = Join-Path $share 'system3\fonts\MTLc3m.ttf'
$custom = Join-Path $share 'xsystem35\fonts\MTLc3m.ttf'
foreach ($path in $legacy, $custom) {
    if (Test-Path $path) { throw "Redundant font installed: $path" }
    New-Item -ItemType Directory -Path (Split-Path $path) -Force | Out-Null
}
Copy-Item (Join-Path $share 'alicehub\fonts\MTLc3m.ttf') $legacy
# Simulate a same-size local change to a legacy font.
$bytes = [IO.File]::ReadAllBytes((Join-Path $share 'alicehub\fonts\MTLc3m.ttf'))
$bytes[-1] = $bytes[-1] -bxor 1
[IO.File]::WriteAllBytes($custom, $bytes)
$modifiedHash = (Get-FileHash -LiteralPath $custom).Hash
Remove-Item (Join-Path $destination 'engines\system3.exe')
Invoke-Setup $Installer $dirOption
Assert-Data
if (Test-Path $legacy) { throw 'Unmodified legacy font left behind' }
if ((Get-FileHash -LiteralPath $custom).Hash -cne $modifiedHash) { throw 'Custom font changed' }
$files = 'AliceHub.exe', 'engines\system3.exe', 'engines\xsystem35.exe', 'engines\xsystem4.exe', 'engines\alicehub_sync_transport.dll'
foreach ($file in $files) {
    if (!(Test-Path (Join-Path $destination $file))) { throw "Missing $file" }
}
$launcher = Start-Process (Join-Path $destination 'AliceHub.exe') -ArgumentList '--version' -PassThru -Wait
if ($launcher.ExitCode -ne 0) { throw 'Installed launcher failed' }
Invoke-Setup (Join-Path $destination 'unins000.exe') ''
Assert-Data
foreach ($file in $files) {
    if (Test-Path (Join-Path $destination $file)) { throw "Failed to uninstall $file" }
}
