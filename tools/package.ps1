[CmdletBinding()]
param([switch]$SkipBuild)

$ErrorActionPreference='Stop'
Set-StrictMode -Version 3.0
$root=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Push-Location -LiteralPath $root
try {
    if(!$SkipBuild){
        & (Join-Path $root 'tools\build.cmd')
        if($LASTEXITCODE -ne 0){throw "Build or tests failed ($LASTEXITCODE)."}
    }
    Add-Type -AssemblyName System.IO.Compression
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $out=(New-Item -Path (Join-Path $root 'dist') -ItemType Directory -Force).FullName
    $stage=(Resolve-Path -LiteralPath '.work\stage').Path
    $setup=Get-Item -LiteralPath (Join-Path $stage 'TempoAxisSetup.exe')
    $version=$setup.VersionInfo.ProductVersion
    if($version -notmatch '^\d+\.\d+\.\d+$'){throw 'Invalid package version'}
    $tag="TempoAxis-$version"
    $win="$tag-Windows-x64"
    $src="$tag-Source"
    $exe=Join-Path $out 'TempoAxisSetup.exe'
    Copy-Item -LiteralPath $setup.FullName -Destination $exe -Force
    function Write-TempoAxisArchive([string]$Tag,[System.Collections.IDictionary]$Files) {
        $to=Join-Path $out ($Tag+'.zip')
        $tmp=Join-Path $out ($Tag+'.'+[guid]::NewGuid().ToString('N')+'.tmp')
        $zip=[IO.Compression.ZipFile]::Open($tmp,[IO.Compression.ZipArchiveMode]::Create)
        try {
            foreach($entry in ($Files.Keys|Sort-Object)){
                $file=Get-Item -LiteralPath $Files[$entry]
                $name=$Tag+'/'+$entry.Replace('\','/')
                $item=$zip.CreateEntry($name,[IO.Compression.CompressionLevel]::Optimal)
                $item.LastWriteTime=[DateTimeOffset]::new(2000,1,1,0,0,0,[TimeSpan]::Zero)
                $srcStream=$file.OpenRead()
                try {
                    $destStream=$item.Open()
                    try {$srcStream.CopyTo($destStream)} finally {$destStream.Dispose()}
                } finally {$srcStream.Dispose()}
            }
        } finally {$zip.Dispose()}
        $check=[IO.Compression.ZipFile]::OpenRead($tmp)
        try {
            if($check.Entries.Count -ne $Files.Count){throw 'Entry count mismatch'}
            foreach($e in $check.Entries){
                $path=$e.FullName.Substring($Tag.Length+1)
                if(!$Files.Contains($path)){throw "Unexpected entry $path"}
                $s=$e.Open()
                try {$hash=(Get-FileHash -InputStream $s -Algorithm SHA256).Hash} finally {$s.Dispose()}
                if($hash -ne (Get-FileHash -LiteralPath $Files[$path]).Hash){throw "Re-read mismatch $path"}
            }
        } finally {$check.Dispose()}
        Move-Item -LiteralPath $tmp -Destination $to -Force
        return $to
    }
    $release=[ordered]@{'TempoAxisSetup.exe'=$exe}
    foreach ($path in 'README.md','LICENSE','THIRD-PARTY.txt','docs/BUILDING.md','docs/tempoaxis.png'){
        $release[$path]=Join-Path $root $path
    }
    $source=[ordered]@{}
    # Keep the archive independent of local media, build products and ignored files.
    foreach ($path in (Get-Content -LiteralPath 'tools/source-files.txt' -Encoding UTF8)) {
        if ($path -notmatch '^(?:(?:src|tools|docs|runtime|tests|installer)/)?[A-Za-z0-9_.-]+$' -or
            $path -match '\.\.' -or $source.Contains($path)) {throw "Invalid source manifest entry"}
        $file=Get-Item -LiteralPath (Join-Path $root $path) -Force
        if ($file.PSIsContainer -or ($file.Attributes -band [IO.FileAttributes]::ReparsePoint)){
            throw "Expected a regular source file at $path"
        }
        $source[$path]=$file.FullName
    }
    $binary=Write-TempoAxisArchive $win $release
    $code=Write-TempoAxisArchive $src $source
    $lines=foreach($file in $exe,$binary,$code){
        $hash=Get-FileHash -LiteralPath $file -Algorithm SHA256
        $hash.Hash.ToLowerInvariant()+'  '+[IO.Path]::GetFileName($file)
    }
    [IO.File]::WriteAllLines((Join-Path $out 'SHA256SUMS.txt'),[string[]]$lines,[Text.Encoding]::ASCII)
    $lines
} finally {Pop-Location}
