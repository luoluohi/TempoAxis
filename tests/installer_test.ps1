[CmdletBinding()]
param(
    [string] $Stage = (Join-Path $PSScriptRoot '..\.work\stage')
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version 3.0
$Stage=(Resolve-Path -LiteralPath $Stage).Path
$installer=(Get-Item -LiteralPath (Join-Path $Stage 'TempoAxisSetup.exe')).FullName
$run=(Join-Path $Stage ('..\setup-tests\用户 带空格 ' + [guid]::NewGuid().ToString('N').Substring(0,10)))
$run=(New-Item -Path $run -ItemType Directory -Force).FullName
$roaming=(New-Item -Path (Join-Path $run 'Roaming') -ItemType Directory).FullName
$local=(New-Item -Path (Join-Path $run 'Local') -ItemType Directory).FullName
$scripts=Join-Path $roaming 'Blackmagic Design\DaVinci Resolve\Support\Fusion\Scripts'
$base=Join-Path $local 'TempoAxis'
$runtime=Join-Path $base 'Runtime'
$timeline=Join-Path $base 'Timelines\mine.json'
$hook=Join-Path $scripts 'TempoAxis.scriptlib'
function Invoke-TempoAxisTestInstaller([string]$Action, [int]$Expected=0) {
    $info=[Diagnostics.ProcessStartInfo]::new($installer,$Action)
    $info.UseShellExecute=$false
    $info.CreateNoWindow=$true
    $info.WindowStyle=[Diagnostics.ProcessWindowStyle]::Hidden
    $info.EnvironmentVariables['APPDATA']=$roaming
    $info.EnvironmentVariables['LOCALAPPDATA']=$local
    $proc=[Diagnostics.Process]::Start($info)
    if(!$proc.WaitForExit(15000)){throw "Timeout $Action"}
    if($proc.ExitCode -ne $Expected){throw "$Action exit code $($proc.ExitCode), expected $Expected"}
    Write-Output "$Action passed ($Expected)"
}
function Assert-TempoAxisTestHash([string]$A,[string]$B) {
    if((Get-FileHash -LiteralPath $A).Hash -ne (Get-FileHash -LiteralPath $B).Hash) {
        throw "Unexpected file content in $A"
    }
}
if(Get-Process -Name Resolve -ErrorAction SilentlyContinue){
    Invoke-TempoAxisTestInstaller --install 4
    throw "Exit Resolve before testing the remaining installer operations."
}
New-Item -ItemType Directory -Path (Split-Path $timeline),$scripts -Force | Out-Null
[IO.File]::WriteAllText($timeline,'{"user":true}')
[IO.File]::WriteAllText((Join-Path $scripts 'Other.scriptlib'),'-- other plugin')
Invoke-TempoAxisTestInstaller --check 2
[IO.File]::WriteAllText($hook,'-- foreign content')
Invoke-TempoAxisTestInstaller --install 3
if((Test-Path -LiteralPath $runtime) -or [IO.File]::ReadAllText($hook) -ne '-- foreign content'){throw 'Conflict changed files'}
Remove-Item -LiteralPath $hook
Invoke-TempoAxisTestInstaller --install
Invoke-TempoAxisTestInstaller --check
Invoke-TempoAxisTestInstaller --install
foreach($n in 'TempoAxis.dll','Bridge.lua','Calibrations.json','THIRD-PARTY.txt'){
    Assert-TempoAxisTestHash (Join-Path $runtime $n) (Join-Path $Stage ('Runtime\'+$n))
}
Assert-TempoAxisTestHash $hook (Join-Path $Stage 'TempoAxis.scriptlib')
Assert-TempoAxisTestHash (Join-Path $scripts 'Utility\TempoAxis.lua') (Join-Path $Stage 'Utility\TempoAxis.lua')
Invoke-TempoAxisTestInstaller --manual
Invoke-TempoAxisTestInstaller --check
if(Test-Path -LiteralPath $hook){throw 'Automatic startup unexpectedly enabled in manual mode'}
Invoke-TempoAxisTestInstaller --install
Invoke-TempoAxisTestInstaller --check
[IO.File]::WriteAllText((Join-Path $runtime 'Other.txt'),'keep')
[IO.File]::WriteAllText((Join-Path $runtime 'Bridge.lua'),'-- locally changed')
Invoke-TempoAxisTestInstaller --check 3
Invoke-TempoAxisTestInstaller --uninstall 3
if(!(Test-Path -LiteralPath $hook)){throw 'Partial uninstall on conflict'}
Copy-Item -LiteralPath (Join-Path $Stage 'Runtime\Bridge.lua') -Destination $runtime -Force
# Force one remove operation to fail after earlier changes. Test rollback.
$lock=[IO.File]::Open((Join-Path $runtime 'TempoAxis.dll'),'Open','Read','Read')
try { Invoke-TempoAxisTestInstaller --uninstall 5 } finally { $lock.Close() }
Invoke-TempoAxisTestInstaller --check
Invoke-TempoAxisTestInstaller --uninstall
Invoke-TempoAxisTestInstaller --check 2
Invoke-TempoAxisTestInstaller --uninstall
if((Test-Path -LiteralPath $hook) -or (Test-Path -LiteralPath (Join-Path $runtime 'TempoAxis.dll'))){throw 'Incomplete removal'}
if([IO.File]::ReadAllText($timeline) -ne '{"user":true}' -or
   [IO.File]::ReadAllText((Join-Path $runtime 'Other.txt')) -ne 'keep' -or
   [IO.File]::ReadAllText((Join-Path $scripts 'Other.scriptlib')) -ne '-- other plugin') {
    throw 'Unmanaged data was modified'
}
Write-Output 'Installer tests passed, including rollback and non-ASCII user path'
