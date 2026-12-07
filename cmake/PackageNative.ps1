[CmdletBinding()]
param(
    [Parameter(Mandatory)] [ValidateSet('win-x64','linux-x64','linux-arm64','osx-x64','osx-arm64')] [string] $Rid,
    [Parameter(Mandatory)] [string] $Executable,
    [Parameter(Mandatory)] [string] $Output,
    [Parameter(Mandatory)] [ValidatePattern('^[0-9a-f]{40}$')] [string] $SourceCommit,
    [string[]] $RuntimeDirectory = @(),
    [string[]] $RuntimeFile = @(),
    [string[]] $LicenseDirectory = @(),
    [string] $Live555Source,
    [string] $Live555Copyright
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$Executable = (Resolve-Path -LiteralPath $Executable).Path
if (-not (Test-Path -LiteralPath $Executable -PathType Leaf)) { throw 'Executable is not a file' }
if (($Rid.StartsWith('win-') -ne $IsWindows) -or ($Rid.StartsWith('linux-') -ne $IsLinux) -or ($Rid.StartsWith('osx-') -ne $IsMacOS)) { throw 'RID does not match the packaging OS' }
$actualCommit = (& git -C $root rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or $actualCommit -ne $SourceCommit) { throw 'SourceCommit does not match the checkout' }
if (& git -C $root status --porcelain --untracked-files=no) { throw 'Tracked source changes prevent a provenance claim' }
$folder = Join-Path ([IO.Path]::GetFullPath($Output)) $Rid
if (Test-Path -LiteralPath $folder) { throw 'Package destination already exists' }
$exeDirectory = Split-Path $Executable -Parent
$build = (Resolve-Path (Join-Path $exeDirectory '../..')).Path
$cache = Join-Path $build 'CMakeCache.txt'
if (-not (Select-String -LiteralPath $cache -SimpleMatch "QVN_SOURCE_COMMIT:STRING=$SourceCommit" -Quiet)) { throw 'Build provenance does not match SourceCommit' }
if (-not (Select-String -LiteralPath $cache -Pattern '^CMAKE_BUILD_TYPE:STRING=Release$|^CMAKE_BUILD_TYPE:UNINITIALIZED=Release$' -Quiet)) { throw 'Only Release binaries are packaged' }
New-Item -ItemType Directory -Path $folder | Out-Null
$runtimeRoots = @($exeDirectory) + @($RuntimeDirectory | ForEach-Object {(Resolve-Path -LiteralPath $_).Path})
$files = [Collections.Generic.Dictionary[string,string]]::new([StringComparer]::OrdinalIgnoreCase)
$inspect = [Collections.Generic.Queue[string]]::new()
function Add-PackageFile([string] $Source, [string] $Name, [bool] $Inspect = $false) {
    if ([IO.Path]::IsPathRooted($Name) -or $Name -match '(^|/|\\)\.\.($|/|\\)') { throw "Invalid package path: $Name" }
    $Source = (Resolve-Path -LiteralPath $Source).Path
    if (-not (Test-Path -LiteralPath $Source -PathType Leaf)) { throw "Missing package file: $Name" }
    if ($files.ContainsKey($Name)) {
        if ((Get-FileHash -LiteralPath $files[$Name]).Hash -ne (Get-FileHash -LiteralPath $Source).Hash) { throw "Conflicting dependency: $Name" }
        return
    }
    $destination = Join-Path $folder $Name
    New-Item -ItemType Directory -Path (Split-Path $destination -Parent) -Force | Out-Null
    Copy-Item -LiteralPath $Source -Destination $destination
    $files.Add($Name, $Source)
    if ($Inspect) { $inspect.Enqueue($destination) }
}
function Find-Runtime([string] $Name) {
    foreach ($directory in $runtimeRoots) {
        $candidate = Join-Path $directory $Name
        if (Test-Path -LiteralPath $candidate -PathType Leaf) { return $candidate }
    }
    return $null
}
$exeName = if ($IsWindows) {'qvntuner.exe'} else {'qvntuner'}
Add-PackageFile $Executable $exeName $true
$satipBridge = $false
if ($IsWindows) {
    foreach ($name in @('qvn_tsduck_bridge.dll','tsduck.dll','tscore.dll')) {
        $path = Find-Runtime $name
        if (-not $path) { throw "Missing required Windows runtime: $name" }
        Add-PackageFile $path $name $true
    }
    $satip = Find-Runtime 'qvn_satip_bridge.dll'
    if (Select-String -LiteralPath $cache -Pattern '^QVN_SATIP_BRIDGE_DIR:PATH=.+$' -Quiet) {
        if (-not $satip) { throw 'Missing configured SAT>IP bridge' }
        Add-PackageFile $satip 'qvn_satip_bridge.dll' $true
        $satipBridge = $true
    }
    $hdhr = Find-Runtime 'hdhomerun.dll'
    if (-not $hdhr) { $hdhr = Find-Runtime 'libhdhomerun.dll' }
    if (-not $hdhr) { throw 'Missing replaceable libhdhomerun DLL' }
    Add-PackageFile $hdhr (Split-Path $hdhr -Leaf) $true
    $sdk = Find-Runtime 'sentry.dll'
    if ($sdk) { Add-PackageFile $sdk 'sentry.dll' $true }
    $configs = @(Get-ChildItem -LiteralPath $exeDirectory -File | Where-Object Name -match '^ts(?:core|duck)\..+\.(xml|names)$')
    if ($configs.Count -eq 0) { throw 'Missing TSDuck runtime configuration files' }
    foreach ($config in $configs) {
        Add-PackageFile $config.FullName $config.Name
    }
} else {
    foreach ($file in $RuntimeFile) { Add-PackageFile $file (Split-Path $file -Leaf) $true }
}
foreach ($file in $RuntimeFile) { if ($IsWindows) { Add-PackageFile $file (Split-Path $file -Leaf) $true } }
while ($inspect.Count -gt 0) {
    $binary = $inspect.Dequeue()
    if ($IsWindows) {
        $dependencies = & objdump -p $binary 2>&1
        if ($LASTEXITCODE -ne 0) { throw "Cannot inspect $binary" }
        foreach ($line in $dependencies) {
            if ($line -notmatch 'DLL Name:\s*(\S+)') { continue }
            $name = $Matches[1]
            if ($name -match '^(api-ms-win-|ext-ms-win-)') { continue }
            if ($name -match '^(ucrtbased|vcruntime.*d|msvcp.*d)\.dll$') { throw "Debug runtime is not distributable: $name" }
            if ($files.ContainsKey($name)) { continue }
            $path = Find-Runtime $name
            if ($path) { Add-PackageFile $path $name $true; continue }
            if (Test-Path -LiteralPath (Join-Path $env:SystemRoot "System32/$name")) { continue }
            throw "Unresolved runtime DLL: $name"
        }
    } elseif ($IsLinux) {
        $dependencies = & ldd $binary 2>&1
        if ($LASTEXITCODE -ne 0) { throw "Cannot inspect $binary" }
        foreach ($line in $dependencies) {
            if ($line -match '=>\s+not found') { throw "Unresolved ELF dependency: $line" }
            if ($line -notmatch '^\s*(\S+)\s+=>\s+(/\S+)\s+') { continue }
            $name = $Matches[1]; $path = $Matches[2]
            if ($name -match '^(lib(c|m|pthread|dl|rt|resolv|util|anl)\.so\.|ld-linux)') { continue }
            if (-not $files.ContainsKey($name)) { Add-PackageFile $path $name $true }
        }
    } else {
        $dependencies = & otool -L $binary 2>&1
        if ($LASTEXITCODE -ne 0) { throw "Cannot inspect $binary" }
        foreach ($line in $dependencies) {
            if ($line -notmatch '^\s*(.+?)\s+\(compatibility version') { continue }
            $reference = $Matches[1]
            if ($reference.StartsWith('/usr/lib/') -or $reference.StartsWith('/System/Library/')) { continue }
            $name = Split-Path $reference -Leaf
            if ($name -eq (Split-Path $binary -Leaf)) { continue }
            if (-not $files.ContainsKey($name)) {
                $path = if ($reference.StartsWith('/')) {$reference} else {Find-Runtime $name}
                if (-not $path) { throw "Unresolved Mach-O dependency: $reference" }
                Add-PackageFile $path $name $true
            }
            & install_name_tool -change $reference "@loader_path/$name" $binary
            if ($LASTEXITCODE -ne 0) { throw "Cannot relocate $name" }
        }
    }
}
if ($IsLinux) {
    foreach ($name in $files.Keys | Where-Object {$_ -eq $exeName -or $_ -match '\.so($|\.)'}) {
        & patchelf --set-rpath '$ORIGIN' (Join-Path $folder $name)
        if ($LASTEXITCODE -ne 0) { throw "Cannot relocate $name" }
    }
    if (-not $files.ContainsKey('libhdhomerun.so')) { throw 'Missing replaceable libhdhomerun.so' }
} elseif ($IsMacOS) {
    foreach ($name in $files.Keys | Where-Object {$_ -eq $exeName -or $_ -like '*.dylib'}) {
        & codesign --force --sign - (Join-Path $folder $name)
        if ($LASTEXITCODE -ne 0) { throw "Cannot apply local loader signature to $name" }
    }
    if (-not $files.ContainsKey('libhdhomerun.dylib')) { throw 'Missing replaceable libhdhomerun.dylib' }
}
foreach ($name in @('LICENSE','NOTICE','THIRD_PARTY.md')) { Add-PackageFile (Join-Path $root $name) $name }
Add-PackageFile (Join-Path $build '_deps/httplib-src/LICENSE') 'licenses/cpp-httplib/LICENSE'
$sourceName = 'libhdhomerun_20261204.tgz'
$sourceArchive = Join-Path $build "_deps/libhdhomerun-tmp/$sourceName"
if ((Get-FileHash -LiteralPath $sourceArchive -Algorithm SHA256).Hash.ToLowerInvariant() -ne '75882951e4be9f558ad43706f2818cf1e87ba4fb46b01b468f5401d6a3e1bc11') { throw 'libhdhomerun corresponding source checksum mismatch' }
Add-PackageFile $sourceArchive "sources/$sourceName"
Add-PackageFile (Join-Path $build '_deps/libhdhomerun-src/LICENSE') 'licenses/libhdhomerun/LICENSE'
$live555 = Select-String -LiteralPath $cache -Pattern '^unofficial-live555_DIR:PATH=(.+)$' | Select-Object -First 1
$nativeLive555 = $live555 -and -not $live555.Matches[0].Groups[1].Value.EndsWith('-NOTFOUND')
if ($nativeLive555 -or $satipBridge) {
    if (-not $Live555Copyright -and $nativeLive555) {
        $Live555Copyright = Join-Path (Split-Path $live555.Matches[0].Groups[1].Value -Parent) 'live555/copyright'
    }
    if (-not $Live555Copyright) { throw 'LIVE555 copyright notice required for the SAT>IP bridge' }
    Add-PackageFile $Live555Copyright 'licenses/live555/copyright'
    $liveArchiveName = 'live.2026.11.27.tar.gz'
    $sourceDirectory = Join-Path $root 'third-party/live555'
    if (-not $Live555Source) { $Live555Source = Join-Path $sourceDirectory $liveArchiveName }
    if ((Get-FileHash -LiteralPath $Live555Source -Algorithm SHA512).Hash.ToLowerInvariant() -ne 'e347f3170560652d3ed155eaa35e671f4a9f0b68043f366cb87d7a8876175f001a1015a785d22dd8906f0d77257b97314452ff86c478cf75239ad2c11cd25864') { throw 'LIVE555 corresponding source checksum mismatch' }
    Add-PackageFile $Live555Source "sources/$liveArchiveName"
    $licenseHashes = @{
        'COPYING' = '8ceb4b9ee5adedde47b31e975c1d90c73ad27b6b165a1dcd80c7c545eb65b903'
        'COPYING.LESSER' = 'da7eabb7bafdf7d3ae5e9f223aa5bdc1eece45ac569dc21b3b037520b4464768'
    }
    foreach ($name in $licenseHashes.Keys) {
        $text = Join-Path $sourceDirectory $name
        if ((Get-FileHash -LiteralPath $text -Algorithm SHA256).Hash.ToLowerInvariant() -ne $licenseHashes[$name]) { throw "LIVE555 licence checksum mismatch: $name" }
        Add-PackageFile $text "licenses/live555/$name"
    }
}
if ($IsWindows) {
    $tsduck = if ($env:TSDUCK) {$env:TSDUCK} else {Join-Path $env:ProgramFiles 'TSDuck'}
    foreach ($name in @('LICENSE.txt','OTHERS.txt')) { Add-PackageFile (Join-Path $tsduck $name) "licenses/tsduck/$name" }
} else {
    $prefix = if ($env:TSDUCK) {$env:TSDUCK} else {'/usr'}
    $configDirectory = Join-Path $prefix 'share/tsduck'
    $configs = @(Get-ChildItem -LiteralPath $configDirectory -File | Where-Object Name -match '^ts(?:core|duck)\..+\.(xml|names)$')
    if ($configs.Count -eq 0) { throw 'Missing TSDuck runtime configuration files' }
    foreach ($config in $configs) { Add-PackageFile $config.FullName $config.Name }
    foreach ($name in @('LICENSE.txt','OTHERS.txt')) {
        $candidates = @((Join-Path $prefix "share/doc/tsduck/$name"),(Join-Path $prefix $name),(Join-Path $prefix "share/tsduck/$name"))
        $license = $candidates | Where-Object {Test-Path -LiteralPath $_ -PathType Leaf} | Select-Object -First 1
        if (-not $license) { throw "Missing TSDuck licence notice: $name" }
        Add-PackageFile $license "licenses/tsduck/$name"
    }
}
foreach ($directory in $LicenseDirectory) {
    $directory = (Resolve-Path -LiteralPath $directory).Path
    $component = Split-Path $directory -Leaf
    foreach ($license in Get-ChildItem -LiteralPath $directory -File | Where-Object Name -match '^(copyright|licen[cs]e|notice|copying)(\..+)?$') {
        Add-PackageFile $license.FullName "licenses/$component/$($license.Name)"
    }
}
if (Get-ChildItem -LiteralPath $folder -Recurse -File | Where-Object Name -match '^crashpad_handler') { throw 'Crashpad must not be packaged' }
$names = [string[]]@($files.Keys)
[Array]::Sort($names, [StringComparer]::Ordinal)
$manifest = [ordered]@{schema=1;rid=$Rid;sourceCommit=$SourceCommit;apiVersion=1;files=@()}
foreach ($name in $names) {
    $path = Join-Path $folder $name
    $manifest.files += [ordered]@{path=$name.Replace('\','/');size=(Get-Item -LiteralPath $path).Length;sha256=(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()}
}
$manifest | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $folder 'manifest.json') -Encoding utf8
Write-Output $folder
