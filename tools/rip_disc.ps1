# Your own Castlevania: Curse of Darkness disc (original Xbox) to an ISO, checked against Redump's dump of the release
# and the README's default.xbe, so you know the copy is untouched. Nothing here goes in the repository: the image and
# redumper's other files go to ISO\Disc dump (git-ignored), redumper itself to .local\redumper (git-ignored).
# A PC drive reads only the video partition of an Xbox disc; see docs\dumping-your-disc.md for the drives that work.
#
#   Rip with a Kreon or OmniDrive drive (from an Administrator PowerShell, as redumper talks to the drive directly):
#     powershell -NoProfile -ExecutionPolicy Bypass -File tools\rip_disc.ps1 -Drive E:
#   Check the files copied off a modded Xbox by FTP (and pack them into an xiso with extract-xiso, when it is there):
#     powershell -NoProfile -ExecutionPolicy Bypass -File tools\rip_disc.ps1 -Folder <folder>
#   Check an image you already have:
#     powershell -NoProfile -ExecutionPolicy Bypass -File tools\rip_disc.ps1 -Iso <image.iso>
#
# Exit code 0: an untouched USA copy. 1: anything else, with the reason printed.
[CmdletBinding(DefaultParameterSetName = 'Iso')]
param(
    [Parameter(ParameterSetName = 'Drive', Mandatory = $true)] [string] $Drive,
    [Parameter(ParameterSetName = 'Folder', Mandatory = $true)] [string] $Folder,
    [Parameter(ParameterSetName = 'Iso', Mandatory = $true)] [string] $Iso,
    [string] $Out,                                          # where the dump goes; ISO\Disc dump by default
    [string] $Name = 'Castlevania - Curse of Darkness (USA)', # Redump's name for it
    [string] $Redumper,                                     # redumper.exe; found or downloaded when not given
    [int] $Retries = 100,                                   # rereads of a sector that fails, as Redump asks
    [switch] $KreonPartialSS,                               # for the Samsung/Toshiba drives whose Kreon has the SS bug
    [switch] $Overwrite,                                    # let redumper replace an earlier dump of the same name
    [string] $ExtractXiso                                   # extract-xiso.exe, for -Folder; else looked for on PATH
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
if (-not $Out) { $Out = Join-Path $repo 'ISO\Disc dump' }
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)

# Redump's dumps (redump.org, the "Microsoft - Xbox" datfile): the whole disc, video partition and security sectors
# included, as redumper writes it
$redump = @(
    @{ Region = 'USA'; Size = 7825162240; Crc = 'DD38DE06'; Md5 = 'C076C2B37C0165CB9EA73C44AB7C70A6'; Sha1 = 'DA14B42B84CE62AC610AA0E103938FD0BB5C1DB5' },
    @{ Region = 'Europe'; Size = 7825162240; Crc = '8F1ACE99'; Md5 = '4154AEB1B3B5DC89DF41A7366FA277DA'; Sha1 = 'EAE45C29D4170F120484B22CEDEEE1B3D7526BE1' }
)
# default.xbe of each release, as the README lists them
$xbes = @(
    @{ Region = 'USA'; Size = 7352320; Md5 = '92176FDDF071667F596680DF64DED7FE'; Sha1 = '423BC19B7CED263570DCE5E7CD5D81954DFBE13C' },
    @{ Region = 'Europe'; Size = 7385088; Md5 = '3AD73BED2302CB60EFEED4E8721959AB'; Sha1 = 'B1910AAA4897CC9CA9627190289BF18D6A0943BD' }
)

function Read-At($file, [long] $at, [int] $len) {
    $buf = New-Object byte[] $len
    $file.Position = $at
    $got = 0
    while ($got -lt $len) {
        $n = $file.Read($buf, $got, $len - $got)
        if ($n -le 0) { throw 'the image ends early' }
        $got += $n
    }
    return , $buf
}

# SHA-1 and MD5 of a file, or of a part of one, in one read
function Get-Hashes([string] $path, [long] $offset = 0, [long] $length = -1) {
    $file = [IO.File]::OpenRead($path)
    try {
        if ($length -lt 0) { $length = $file.Length - $offset }
        $file.Position = $offset
        $sha = [Security.Cryptography.SHA1]::Create()
        $md5 = [Security.Cryptography.MD5]::Create()
        $buf = New-Object byte[] (4MB)
        [long] $left = $length
        $big = $length -gt 256MB
        $tick = 0
        while ($left -gt 0) {
            $n = $file.Read($buf, 0, [int] [Math]::Min([long] $buf.Length, $left))
            if ($n -le 0) { throw "$path ends early" }
            [void] $sha.TransformBlock($buf, 0, $n, $null, 0)
            [void] $md5.TransformBlock($buf, 0, $n, $null, 0)
            $left -= $n
            if ($big -and (++$tick % 64) -eq 0) {
                Write-Progress -Activity "Hashing $([IO.Path]::GetFileName($path))" -PercentComplete ([int] (100 * ($length - $left) / $length))
            }
        }
        [void] $sha.TransformFinalBlock($buf, 0, 0)
        [void] $md5.TransformFinalBlock($buf, 0, 0)
        if ($big) { Write-Progress -Activity 'Hashing' -Completed }
        return [pscustomobject] @{
            Size = $length
            Sha1 = [BitConverter]::ToString($sha.Hash) -replace '-', ''
            Md5  = [BitConverter]::ToString($md5.Hash) -replace '-', ''
        }
    } finally { $file.Dispose() }
}

# Where default.xbe sits in an Xbox image: the game partition (XDVDFS) starts the image in an xiso, and comes after
# the video partition in a whole disc (XGD1 at 0x18300000, XGD2 at 0xFD90000); read as tools\extract_iso.ps1 does
function Find-Xbe([string] $path) {
    $sector = 2048
    $magic = 'MICROSOFT*XBOX*MEDIA'
    $file = [IO.File]::OpenRead($path)
    try {
        foreach ($p in 0, 0x18300000, 0xFD90000) {
            if ($p + 33 * $sector -gt $file.Length) { continue }
            $v = Read-At $file ($p + 32 * $sector) $sector
            if ([Text.Encoding]::ASCII.GetString($v, 0, $magic.Length) -ne $magic -or
                [Text.Encoding]::ASCII.GetString($v, 0x7EC, $magic.Length) -ne $magic) { continue }
            $root = [BitConverter]::ToUInt32($v, 0x14)
            $size = [BitConverter]::ToUInt32($v, 0x18)
            $table = Read-At $file ($p + [long] $root * $sector) $size
            # entries in a binary tree: +0 left, +2 right (4-byte units), +4 sector, +8 size, +0xD name length, +0xE name
            $todo = New-Object System.Collections.Stack
            $todo.Push(0)
            $seen = @{}
            while ($todo.Count) {
                $at = [int] $todo.Pop()
                if ($at + 0xE -gt $size -or $seen.ContainsKey($at)) { continue }
                $seen[$at] = $true
                $left = [BitConverter]::ToUInt16($table, $at)
                $right = [BitConverter]::ToUInt16($table, $at + 2)
                if ($left -eq 0xFFFF) { continue }
                $length = $table[$at + 0xD]
                if ($at + 0xE + $length -gt $size) { continue }
                if ($left) { $todo.Push([int] $left * 4) }
                if ($right) { $todo.Push([int] $right * 4) }
                $name = [Text.Encoding]::ASCII.GetString($table, $at + 0xE, $length)
                if ($name -ieq 'default.xbe') {
                    return [pscustomobject] @{
                        Partition = [long] $p
                        Offset    = [long] $p + [long] [BitConverter]::ToUInt32($table, $at + 4) * $sector
                        Size      = [long] [BitConverter]::ToUInt32($table, $at + 8)
                    }
                }
            }
            return $null
        }
        return $null
    } finally { $file.Dispose() }
}

function Show([string] $label, [string] $text, [string] $color = 'Gray') {
    Write-Host ('  {0,-16}' -f $label) -NoNewline
    Write-Host $text -ForegroundColor $color
}

# default.xbe's hashes against the README's; $true for the untouched USA one
function Test-Xbe($hash) {
    Show 'default.xbe' ('{0:N0} bytes, SHA-1 {1}' -f $hash.Size, $hash.Sha1)
    $known = $xbes | Where-Object { $_.Sha1 -eq $hash.Sha1 -and $_.Md5 -eq $hash.Md5 -and $_.Size -eq $hash.Size }
    if ($known -and $known.Region -eq 'USA') {
        Show '' 'matches the USA release in the README: untouched' Green
        return $true
    }
    if ($known) {
        Show '' "matches the $($known.Region) release: untouched, but not the USA one" Yellow
        return $false
    }
    $usa = $xbes[0]
    if ($hash.Size -eq $usa.Size) {
        Show '' 'the USA size, other bytes: a patched xbe (a widescreen or trainer patch, say), or a bad read' Red
    } else {
        Show '' 'matches no release this port knows' Red
    }
    return $false
}

# An image: the whole file against Redump, default.xbe against the README; $true for an untouched USA copy
function Test-Image([string] $path) {
    $path = (Resolve-Path -LiteralPath $path).Path
    Write-Host ''
    Write-Host "Checking $path"
    $xbe = Find-Xbe $path
    if (-not $xbe) {
        $len = (Get-Item -LiteralPath $path).Length
        Show 'image' ('{0:N0} bytes, no Xbox game partition in it' -f $len) Red
        if ($len -lt 1GB) {
            Show '' 'only the video partition, which any PC drive reads: the drive needs Kreon or OmniDrive firmware' Red
        }
        return $false
    }
    $xbeOk = Test-Xbe (Get-Hashes $path $xbe.Offset $xbe.Size)
    if ($xbe.Partition -eq 0) {
        Show 'image' 'an xiso (the game partition alone): Redump lists the whole disc, so only default.xbe can be checked' Yellow
        return $xbeOk
    }
    $whole = Get-Hashes $path
    Show 'image' ('{0:N0} bytes, SHA-1 {1}' -f $whole.Size, $whole.Sha1)
    Show '' "MD5 $($whole.Md5)"
    $known = $redump | Where-Object { $_.Sha1 -eq $whole.Sha1 -and $_.Md5 -eq $whole.Md5 -and $_.Size -eq $whole.Size }
    if ($known) {
        $color = if ($known.Region -eq 'USA') { 'Green' } else { 'Yellow' }
        Show '' "matches Redump's $($known.Region) dump bit for bit (CRC32 $($known.Crc))" $color
        return $xbeOk -and $known.Region -eq 'USA'
    }
    if ($xbeOk) {
        Show '' "not Redump's dump, though the game's code is untouched: the security sectors or the video partition" Yellow
        Show '' 'read differently (an older tool, a stock 360 drive, a scratched disc). The game plays from it as it is.' Yellow
    } else {
        Show '' "not Redump's dump" Red
    }
    return $false
}

function Find-Redumper {
    if ($Redumper) { return (Resolve-Path -LiteralPath $Redumper).Path }
    $local = Join-Path $repo '.local\redumper'
    $found = Get-ChildItem -LiteralPath $local -Recurse -Filter redumper.exe -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($found) { return $found.FullName }
    $cmd = Get-Command redumper.exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }

    # the newest Windows build from redumper's GitHub releases, into .local (git-ignored), checked against the size and
    # SHA-256 GitHub gives for it
    Write-Host 'Downloading redumper from github.com/superg/redumper ...'
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
    $arch = if ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') { 'arm64' } else { 'x64' }
    $releases = Invoke-RestMethod 'https://api.github.com/repos/superg/redumper/releases?per_page=5' -Headers @{ 'User-Agent' = 'rip_disc.ps1' }
    $asset = $null
    foreach ($r in $releases) {
        $asset = $r.assets | Where-Object { $_.name -like "*-windows-$arch.zip" } | Select-Object -First 1
        if ($asset) { Write-Host "  redumper $($r.tag_name)"; break }
    }
    if (-not $asset) { throw 'no Windows build of redumper on its releases page; download it by hand and pass -Redumper' }
    [IO.Directory]::CreateDirectory($local) | Out-Null
    $zip = Join-Path $local $asset.name
    $old = $ProgressPreference
    $ProgressPreference = 'SilentlyContinue'  # Invoke-WebRequest is slow with its progress bar
    try { Invoke-WebRequest $asset.browser_download_url -OutFile $zip -UseBasicParsing -Headers @{ 'User-Agent' = 'rip_disc.ps1' } }
    finally { $ProgressPreference = $old }
    if ((Get-Item -LiteralPath $zip).Length -ne $asset.size) { Remove-Item -LiteralPath $zip; throw 'the redumper download is cut short; run again' }
    if ($asset.digest -and $asset.digest -like 'sha256:*') {
        $want = $asset.digest.Substring(7)
        if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ne $want) { Remove-Item -LiteralPath $zip; throw 'the redumper download does not match GitHub''s SHA-256' }
    }
    Expand-Archive -LiteralPath $zip -DestinationPath $local -Force
    Remove-Item -LiteralPath $zip
    $found = Get-ChildItem -LiteralPath $local -Recurse -Filter redumper.exe | Select-Object -First 1
    if (-not $found) { throw "no redumper.exe in $($asset.name)" }
    return $found.FullName
}

$clean = $false
switch ($PSCmdlet.ParameterSetName) {
    'Iso' {
        $clean = Test-Image $Iso
    }
    'Folder' {
        $Folder = (Resolve-Path -LiteralPath $Folder).Path
        $xbePath = Join-Path $Folder 'default.xbe'
        if (-not (Test-Path -LiteralPath $xbePath)) { throw "no default.xbe in $Folder" }
        Write-Host ''
        Write-Host "Checking $Folder"
        $complete = $true
        foreach ($sub in 'data', 'movie', 'sound') {
            if (-not (Test-Path -LiteralPath (Join-Path $Folder $sub))) {
                Show 'missing' "the $sub folder: copy the whole disc" Red
                $complete = $false
            }
        }
        $clean = (Test-Xbe (Get-Hashes $xbePath)) -and $complete
        $tool = if ($ExtractXiso) { (Resolve-Path -LiteralPath $ExtractXiso).Path } else { (Get-Command extract-xiso.exe -ErrorAction SilentlyContinue).Source }
        if ($tool) {
            [IO.Directory]::CreateDirectory($Out) | Out-Null
            $xiso = Join-Path $Out "$Name (xiso).iso"
            Write-Host ''
            Write-Host "Packing into $xiso ..."
            & $tool -c $Folder $xiso
            if ($LASTEXITCODE) { throw "extract-xiso failed ($LASTEXITCODE)" }
            $clean = (Test-Image $xiso) -and $clean
        } else {
            Write-Host ''
            Write-Host '  The folder plays as it is (put it in assets). For an .iso of it, get extract-xiso'
            Write-Host '  (github.com/XboxDev/extract-xiso) and pass -ExtractXiso <path to extract-xiso.exe>.'
        }
    }
    'Drive' {
        $Drive = $Drive.TrimEnd('\').TrimEnd(':') + ':'
        $admin = ([Security.Principal.WindowsPrincipal] [Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
            [Security.Principal.WindowsBuiltInRole]::Administrator)
        if (-not $admin) {
            Write-Host 'Not an Administrator PowerShell: Windows may refuse redumper the drive. If it does, run this again' -ForegroundColor Yellow
            Write-Host 'from PowerShell opened with "Run as administrator".' -ForegroundColor Yellow
        }
        $exe = Find-Redumper
        [IO.Directory]::CreateDirectory($Out) | Out-Null
        $iso = Join-Path $Out "$Name.iso"
        if ((Test-Path -LiteralPath $iso) -and -not $Overwrite) {
            throw "$iso is there already: check it with -Iso, or pass -Overwrite to rip again"
        }
        $redumperArgs = @('disc', "--drive=$Drive", "--image-path=$Out", "--image-name=$Name", "--retries=$Retries")
        if ($KreonPartialSS) { $redumperArgs += '--kreon-partial-ss' }
        if ($Overwrite) { $redumperArgs += '--overwrite' }
        Write-Host ''
        Write-Host "Ripping $Drive with redumper into $Out (about 7.3 GB; 20 to 40 minutes on a Kreon drive) ..."
        Write-Host "  $exe $($redumperArgs -join ' ')"
        & $exe @redumperArgs
        if ($LASTEXITCODE) { throw "redumper failed ($LASTEXITCODE); its log is $(Join-Path $Out "$Name.log")" }
        if (-not (Test-Path -LiteralPath $iso)) {
            throw "redumper wrote no $Name.iso. A drive without Kreon or OmniDrive firmware cannot read an Xbox disc; see docs\dumping-your-disc.md"
        }
        $clean = Test-Image $iso
        Write-Host ''
        Write-Host "  redumper's log, with the CRC32 Redump lists: $(Join-Path $Out "$Name.log")"
    }
}

Write-Host ''
if ($clean) {
    Write-Host 'Result: an untouched copy of the USA release. Put it in assets to play.' -ForegroundColor Green
    exit 0
}
Write-Host 'Result: not an untouched USA copy (see above).' -ForegroundColor Red
exit 1
