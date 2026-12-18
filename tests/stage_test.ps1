[CmdletBinding()]
param(
    [string] $Stage = (Join-Path $PSScriptRoot '..\.work\stage')
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version 3.0
$Stage=(Resolve-Path -LiteralPath $Stage).Path
$setup=Join-Path $Stage 'TempoAxisSetup.exe'
$root=New-Item -ItemType Directory -Path (Join-Path $Stage ('..\setup-tests\运行中升级 '+[guid]::NewGuid().ToString('N').Substring(0,10)))
$roaming=(New-Item -Path (Join-Path $root.FullName 'Roaming') -ItemType Directory).FullName
$local=(New-Item -Path (Join-Path $root.FullName 'Local') -ItemType Directory).FullName
$base=Join-Path $local 'TempoAxis'
$runtime=Join-Path $base 'Runtime'
$scripts=Join-Path $roaming 'Blackmagic Design\DaVinci Resolve\Support\Fusion\Scripts'
$auto=Join-Path $scripts 'TempoAxis.scriptlib'
$receipt=Join-Path $runtime 'installed.v1'
$dll=Join-Path $runtime 'TempoAxis.dll'
function Invoke-TempoAxisStageTest([string]$Option,[int]$Expected){
    $start=[Diagnostics.ProcessStartInfo]::new($setup,$Option)
    $start.UseShellExecute=$false
    $start.CreateNoWindow=$true
    $start.WindowStyle=[Diagnostics.ProcessWindowStyle]::Hidden
    $start.EnvironmentVariables['APPDATA']=$roaming
    $start.EnvironmentVariables['LOCALAPPDATA']=$local
    $proc=[Diagnostics.Process]::Start($start)
    if(!$proc.WaitForExit(15000)){throw "Timeout $Option"}
    if($proc.ExitCode -ne $Expected){throw "$Option code $($proc.ExitCode), expected $Expected"}
}
function Get-TempoAxisHash([string]$Path) {
    (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}
function Write-TempoAxisFixtureReceipt {
    $lines=@('TempoAxis / windows-x64 / receipt v1')
    foreach($p in $files){$lines+=Get-TempoAxisHash $p}
    [IO.File]::WriteAllText($receipt,($lines -join [char]10)+[char]10,[Text.Encoding]::ASCII)
}
Invoke-TempoAxisStageTest --stage 4
New-Item -ItemType Directory -Path $runtime,(Join-Path $scripts 'Utility'),(Join-Path $base 'Timelines') -Force | Out-Null
$timeline=Join-Path $base 'Timelines\test.json'
[IO.File]::WriteAllText($timeline,'{"offsetMs":125.25}')
Copy-Item -Path (Join-Path $Stage 'Runtime\*') -Destination $runtime
Copy-Item -LiteralPath (Join-Path $Stage 'Utility\TempoAxis.lua') -Destination (Join-Path $scripts 'Utility')
Copy-Item -LiteralPath (Join-Path $Stage 'TempoAxis.scriptlib') -Destination $scripts
$files=@($dll,(Join-Path $runtime 'Bridge.lua'),(Join-Path $runtime 'Calibrations.json'),(Join-Path $runtime 'THIRD-PARTY.txt'),(Join-Path $scripts 'Utility\TempoAxis.lua'),$auto)
[IO.File]::AppendAllText($dll,'test-previous-image')
$prior=Get-TempoAxisHash $dll
Write-TempoAxisFixtureReceipt
# Never accept a changed hook or reconfigure an installation with different auxiliary files.
[IO.File]::AppendAllText($auto,'-- unrelated change')
Invoke-TempoAxisStageTest --stage 3
Write-TempoAxisFixtureReceipt
Invoke-TempoAxisStageTest --stage 4
if((Get-TempoAxisHash $dll) -ne $prior){throw 'Modified binary before validation'}
Copy-Item -LiteralPath (Join-Path $Stage 'TempoAxis.scriptlib') -Destination $scripts -Force
$bridge=Join-Path $runtime 'Bridge.lua'
[IO.File]::AppendAllText($bridge,'-- unrecognized variant')
Write-TempoAxisFixtureReceipt
Invoke-TempoAxisStageTest --stage 4
if((Get-TempoAxisHash $dll) -ne $prior){throw 'Modified binary before checking bridge'}
Copy-Item -LiteralPath (Join-Path $Stage 'Runtime\Bridge.lua') -Destination $bridge -Force
Write-TempoAxisFixtureReceipt
$backup=Join-Path $base ("Backups\TempoAxis-"+$prior+'.dll.bak')
New-Item -ItemType Directory -Path (Split-Path $backup) -Force |Out-Null
[IO.File]::WriteAllText($backup,'user fixture')
Invoke-TempoAxisStageTest --stage 3
if([IO.File]::ReadAllText($backup) -ne 'user fixture'){throw 'Backup collision overwritten'}
Remove-Item -LiteralPath $backup
# Keep an open mapping while testing the update. This mimics a host retaining
# the old module without starting Resolve or affecting the user's installation.
$share=[IO.FileShare]::Read -bor [IO.FileShare]::Delete
$held=[IO.File]::Open($dll,[IO.FileMode]::Open,[IO.FileAccess]::Read,$share)
try {
    Invoke-TempoAxisStageTest --stage 0
    Invoke-TempoAxisStageTest --check 0
    if($held.Length -ne (Get-Item -LiteralPath $backup).Length){throw 'Old mapping lost'}
    if((Get-TempoAxisHash $backup) -ne $prior){throw 'Previous image missing'}
    if((Get-TempoAxisHash $dll) -ne (Get-TempoAxisHash (Join-Path $Stage 'Runtime\TempoAxis.dll'))){throw 'Wrong new image'}
}finally{$held.Dispose()}
Invoke-TempoAxisStageTest --stage 0
if([IO.File]::ReadAllText($timeline) -ne '{"offsetMs":125.25}'){throw 'Timeline preference lost'}
Write-Output 'Staging checks passed (missing receipt, changed hook, incompatible payload, backup conflict, live handle, idempotence, preferences).'
