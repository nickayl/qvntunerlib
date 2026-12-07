[CmdletBinding()]
param(
    [Parameter(Mandatory)] [ValidateSet('win-x64','linux-x64','linux-arm64','osx-x64','osx-arm64')] [string] $Rid,
    [Parameter(Mandatory)] [string] $Executable,
    [Parameter(Mandatory)] [string] $Output,
    [Parameter(Mandatory)] [ValidatePattern('^[0-9a-f]{40}$')] [string] $SourceCommit,
    [string[]] $RuntimeDirectory = @(),
    [string[]] $RuntimeFile = @(),
    [string[]] $LicenseDirectory = @(),
    [hashtable] $NamedLicenseDirectory = @{},
    [string] $Live555Source,
    [string] $Live555Copyright,
    [string] $BridgeBuild,
    [version] $MinimumGlibc = [version]'2.35',
    [ValidatePattern('^sha256:[0-9a-f]{64}$')] [string] $ContainerDigest
)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'NativePackageContracts.psm1') -Force
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$Executable = (Resolve-Path -LiteralPath $Executable).Path
if (-not (Test-Path -LiteralPath $Executable -PathType Leaf)) { throw 'Executable is not a file' }
if (($Rid.StartsWith('win-') -ne $IsWindows) -or ($Rid.StartsWith('linux-') -ne $IsLinux) -or ($Rid.StartsWith('osx-') -ne $IsMacOS)) { throw 'RID does not match the packaging OS' }
Assert-NativeMachine $Executable $Rid
$actualCommit = (& git -C $root rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or $actualCommit -cne $SourceCommit) { throw 'SourceCommit does not match the checkout' }
if (& git -C $root status --porcelain) { throw 'Source changes or untracked inputs prevent a provenance claim' }
$exeDirectory = Split-Path $Executable -Parent
$build = (Resolve-Path (Join-Path $exeDirectory '../..')).Path
$cache = Join-Path $build 'CMakeCache.txt'
$metadata = Read-NativeBuildMetadata $build
if ($metadata.SourceCommit -cne $SourceCommit) { throw 'Build provenance does not match SourceCommit' }
$productVersion = $metadata.Version
$bridgeMetadata = $null
if ($IsWindows) {
    if (-not $BridgeBuild) { throw 'MSVC bridge build provenance is required' }
    $bridgeMetadata = Read-NativeBuildMetadata (Resolve-Path -LiteralPath $BridgeBuild).Path
    if ($bridgeMetadata.SourceCommit -cne $SourceCommit -or $bridgeMetadata.Version -cne $productVersion) {
        throw 'MSVC bridge build does not match the host revision'
    }
}
$publishedFolder = Join-Path ([IO.Path]::GetFullPath($Output)) $Rid
$folder = New-NativePackageStage $publishedFolder
$published = $false
try {
    $runtimeRoots = @($exeDirectory) + @($RuntimeDirectory | ForEach-Object {(Resolve-Path -LiteralPath $_).Path})
    $files = [Collections.Generic.Dictionary[string,string]]::new([StringComparer]::OrdinalIgnoreCase)
    $runtimeNames = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $inspect = [Collections.Generic.Queue[string]]::new()
    function Add-PackageFile([string] $Source, [string] $Name, [bool] $Inspect = $false, [bool] $Runtime = $false) {
        if ([string]::IsNullOrWhiteSpace($Name) -or [IO.Path]::IsPathRooted($Name) -or $Name -match '(^|/)\.\.?(/|$)|\\') { throw "Invalid package path: $Name" }
        $Source = (Resolve-Path -LiteralPath $Source).Path
        if (-not (Test-Path -LiteralPath $Source -PathType Leaf)) { throw "Missing package file: $Name" }
        if ($Inspect -or $Runtime) { $null = $runtimeNames.Add($Name) }
        if ($files.ContainsKey($Name)) {
            Assert-SameNativeFile $files[$Name] $Source $Name
            return
        }
        if ($Inspect) { Assert-NativeMachine $Source $Rid }
        $destination = Join-Path $folder $Name
        New-Item -ItemType Directory -Path (Split-Path $destination -Parent) -Force | Out-Null
        [IO.File]::Copy($Source, $destination, $false)
        if (-not $IsWindows -and $Inspect) {
            [IO.File]::SetUnixFileMode($destination, [IO.File]::GetUnixFileMode($Source) -band [IO.UnixFileMode]511)
        }
        $files.Add($Name, $Source)
        if ($Inspect) { $inspect.Enqueue($destination) }
    }
    function Find-Runtime([string] $Name) { Resolve-NativeRuntime $Name $runtimeRoots }
    $exeName = if ($IsWindows) {'qvntuner.exe'} else {'qvntuner'}
    Add-PackageFile $Executable $exeName $true
    $satipBridge = $false
    if ($IsWindows) {
        foreach ($name in @('qvn_tsduck_bridge.dll','tsduck.dll','tscore.dll')) {
            $path = Find-Runtime $name
            if (-not $path) { throw "Missing required Windows runtime: $name" }
            Add-PackageFile $path $name $true
        }
        if (Select-String -LiteralPath $cache -Pattern '^QVN_SATIP_BRIDGE_DIR:PATH=.+$' -Quiet) {
            $satip = Find-Runtime 'qvn_satip_bridge.dll'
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
        foreach ($config in $configs) { Add-PackageFile $config.FullName $config.Name $false $true }
    }
    foreach ($file in $RuntimeFile) { Add-PackageFile $file (Split-Path $file -Leaf) $true }
    while ($inspect.Count -gt 0) {
        $binary = $inspect.Dequeue()
        if ($IsWindows) {
            $dependencies = & objdump -p $binary 2>&1
            if ($LASTEXITCODE -ne 0) { throw "Cannot inspect $binary" }
            foreach ($line in $dependencies) {
                if ($line -notmatch 'DLL Name:\s*(\S+)') { continue }
                $name = $Matches[1]
                if (Test-DebugRuntimeName $name) { throw "Debug runtime is not distributable: $name" }
                if (Test-WindowsOsLibrary $name) { continue }
                $path = Find-Runtime $name
                if (-not $path) { throw "Unresolved runtime DLL: $name" }
                Add-PackageFile $path $name $true
            }
        } elseif ($IsLinux) {
            $dependencies = & ldd $binary 2>&1
            if ($LASTEXITCODE -ne 0) { throw "Cannot inspect $binary" }
            foreach ($line in $dependencies) {
                if ($line -match '=>\s+not found') { throw "Unresolved ELF dependency: $line" }
                if ($line -notmatch '^\s*(\S+)\s+=>\s+(/\S+)\s+') { continue }
                $name = $Matches[1]; $path = $Matches[2]
                if ($name -match '^(lib(c|m|pthread|dl|rt|resolv|util|anl)\.so\.|ld-linux)') { continue }
                Add-PackageFile $path $name $true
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
                $path = if ($reference.StartsWith('/')) {$reference} else {Find-Runtime $name}
                if (-not $path) { throw "Unresolved Mach-O dependency: $reference" }
                Add-PackageFile $path $name $true
                & install_name_tool -change $reference "@loader_path/$name" $binary
                if ($LASTEXITCODE -ne 0) { throw "Cannot relocate $name" }
            }
        }
    }
    $requiredGlibc = [version]'0.0'
    if ($IsLinux) {
        foreach ($name in $runtimeNames | Where-Object {$_ -eq $exeName -or $_ -match '\.so($|\.)'}) {
            $binary = Join-Path $folder $name
            & patchelf --set-rpath '$ORIGIN' $binary
            if ($LASTEXITCODE -ne 0) { throw "Cannot relocate $name" }
            $versions = & readelf --version-info $binary 2>&1
            if ($LASTEXITCODE -ne 0) { throw "Cannot inspect ELF symbol versions: $name" }
            $required = Get-GlibcRequirement $versions
            if ($required -gt $requiredGlibc) { $requiredGlibc = $required }
        }
        Assert-GlibcFloor $requiredGlibc $MinimumGlibc
        if (-not $files.ContainsKey('libhdhomerun.so')) { throw 'Missing replaceable libhdhomerun.so' }
    } elseif ($IsMacOS) {
        foreach ($name in $runtimeNames | Where-Object {$_ -eq $exeName -or $_ -like '*.dylib'}) {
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
        $sourceDirectory = Join-Path $root 'third-party/live555'
        $liveMetadata = Get-Content -LiteralPath (Join-Path $sourceDirectory 'VERSION.json') -Raw | ConvertFrom-Json -AsHashtable
        if (-not $Live555Source) { $Live555Source = Join-Path $sourceDirectory $liveMetadata.archive }
        if ((Get-FileHash -LiteralPath $Live555Source -Algorithm SHA512).Hash.ToLowerInvariant() -cne $liveMetadata.sha512) { throw 'LIVE555 corresponding source checksum mismatch' }
        Add-PackageFile $Live555Source "sources/$($liveMetadata.archive)"
        Add-PackageFile (Join-Path $sourceDirectory 'VERSION.json') 'third-party/live555/VERSION.json'
        foreach ($name in $liveMetadata.licenseSha256.Keys) {
            $text = Join-Path $sourceDirectory $name
            if ((Get-FileHash -LiteralPath $text -Algorithm SHA256).Hash.ToLowerInvariant() -cne $liveMetadata.licenseSha256[$name]) { throw "LIVE555 licence checksum mismatch: $name" }
            Add-PackageFile $text "licenses/live555/$name"
        }
    }
    if ($IsWindows) {
        $tsduck = if ($env:TSDUCK) {$env:TSDUCK} else {Join-Path $env:ProgramFiles 'TSDuck'}
        foreach ($name in @('LICENSE.txt','OTHERS.txt')) { Add-PackageFile (Join-Path $tsduck $name) "licenses/tsduck/$name" }
        Add-PackageFile (Join-Path $root 'third-party/msvc-redist/NOTICE.txt') 'licenses/msvc-redist/NOTICE.txt'
    } else {
        $prefix = if ($env:TSDUCK) {$env:TSDUCK} else {'/usr'}
        $configDirectory = Join-Path $prefix 'share/tsduck'
        $configs = @(Get-ChildItem -LiteralPath $configDirectory -File | Where-Object Name -match '^ts(?:core|duck)\..+\.(xml|names)$')
        if ($configs.Count -eq 0) { throw 'Missing TSDuck runtime configuration files' }
        foreach ($config in $configs) { Add-PackageFile $config.FullName $config.Name $false $true }
        foreach ($name in @('LICENSE.txt','OTHERS.txt')) {
            $candidates = @((Join-Path $prefix "share/doc/tsduck/$name"),(Join-Path $prefix $name),(Join-Path $prefix "share/tsduck/$name"))
            $license = $candidates | Where-Object {Test-Path -LiteralPath $_ -PathType Leaf} | Select-Object -First 1
            if (-not $license) { throw "Missing TSDuck licence notice: $name" }
            Add-PackageFile $license "licenses/tsduck/$name"
        }
    }
    function Add-LicenseDirectory([string] $Component, [string] $Directory) {
        if ($Component -notmatch '^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$') { throw "Invalid licence component: $Component" }
        $Directory = (Resolve-Path -LiteralPath $Directory).Path
        $notices = @(Get-ChildItem -LiteralPath $Directory -File | Where-Object Name -match '^(copyright|licen[cs]e|notice|copying)(?:[._-].+|[0-9]+)?$')
        if ($notices.Count -eq 0) { throw "Missing licence notice: $Component" }
        foreach ($notice in $notices) { Add-PackageFile $notice.FullName "licenses/$Component/$($notice.Name)" }
    }
    foreach ($directory in $LicenseDirectory) { Add-LicenseDirectory (Split-Path $directory -Leaf) $directory }
    foreach ($component in $NamedLicenseDirectory.Keys) { Add-LicenseDirectory $component $NamedLicenseDirectory[$component] }

    function Resolve-UnixRuntimeNotice([string] $Name) {
        if ($Name -ceq 'qvntuner') { return 'LICENSE' }
        if ($Name -match '^libts(core|duck)\.|^ts(core|duck)\..+\.(xml|names)$') { return 'licenses/tsduck/LICENSE.txt' }
        if ($Name -match '^libhdhomerun\.') { return 'licenses/libhdhomerun/LICENSE' }
        if ($Name -match '^libsentry\.') { return 'licenses/sentry-native/copyright' }
        if ($Name -match '^libstdc\+\+\.so') { return 'licenses/libstdcxx/copyright' }
        if ($Name -match '^libgcc_s\.so') { return 'licenses/libgcc/copyright' }
        if (-not $IsLinux) { throw "No licence mapping for runtime: $Name" }
        $source = $files[$Name]
        $owners = @(& dpkg-query -S $source 2>$null)
        if ($LASTEXITCODE -ne 0) {
            $resolved = (& readlink -f $source).Trim()
            $owners = @(& dpkg-query -S $resolved 2>$null)
        }
        if ($LASTEXITCODE -ne 0 -or $owners.Count -ne 1 -or $owners[0] -notmatch '^([^:]+)(?::[^:]+)?:\s') {
            throw "No package licence ownership for runtime: $Name"
        }
        $package = $Matches[1]
        $component = $package -replace '[^A-Za-z0-9._-]','_'
        $notice = "licenses/system-$component/copyright"
        Add-PackageFile "/usr/share/doc/$package/copyright" $notice
        return $notice
    }
    $closureNotices = [Collections.Generic.Dictionary[string,string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($name in $runtimeNames) {
        $notice = if ($IsWindows) {Resolve-WindowsRuntimeNotice $name} else {Resolve-UnixRuntimeNotice $name}
        if (-not $files.ContainsKey($notice)) { throw "Missing runtime licence notice: $name -> $notice" }
        $closureNotices.Add($name, $notice)
    }

    $packaged = Join-Path $folder $exeName
    if ((Invoke-NativeProbe $packaged '--version') -cne "qvntuner $productVersion") { throw 'Packaged product version mismatch' }
    Assert-NativeBuildInfo (Invoke-NativeProbe $packaged '--build-info') $productVersion $SourceCommit
    if ((Invoke-NativeProbe $packaged '--check-runtime') -cne 'runtime ready') { throw 'Packaged backend runtime probe failed' }
    if (Get-ChildItem -LiteralPath $folder -Recurse -File | Where-Object Name -match '^crashpad_handler') { throw 'Crashpad must not be packaged' }
    $names = [string[]]@($files.Keys)
    [Array]::Sort($names, [StringComparer]::Ordinal)
    $baseline = (Get-Content -LiteralPath (Join-Path $root 'vcpkg.json') -Raw | ConvertFrom-Json).'builtin-baseline'
    if ($baseline -cnotmatch '^[0-9a-f]{40}$') { throw 'Invalid vcpkg baseline' }
    $tools = [ordered]@{ compiler=$metadata.Compiler; cmake=$metadata.CMake; vcpkgBaseline=$baseline;
        containerDigest= $(if ($ContainerDigest) {$ContainerDigest} else {$null}) }
    if ($bridgeMetadata) { $tools.bridgeCompiler = $bridgeMetadata.Compiler }
    $manifest = [ordered]@{schema=1;repository='https://github.com/nickayl/qvntunerlib';rid=$Rid;sourceCommit=$SourceCommit;
        version=$productVersion;apiVersion=1;tools=$tools;files=@();closure=@()}
    if ($IsLinux) {
        $manifest.minimumGlibc = $MinimumGlibc.ToString()
        $manifest.requiredGlibc = $requiredGlibc.ToString()
    }
    foreach ($name in $names) {
        $path = Join-Path $folder $name
        $digest = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()
        $manifest.files += [ordered]@{path=$name;size=(Get-Item -LiteralPath $path).Length;sha256=$digest}
        if ($closureNotices.ContainsKey($name)) {
            $manifest.closure += [ordered]@{path=$name;sha256=$digest;licence=$closureNotices[$name]}
        }
    }
    $manifest | ConvertTo-Json -Depth 7 | Set-Content -LiteralPath (Join-Path $folder 'manifest.json') -Encoding utf8
    Assert-NativeManifest $folder ([string[]]@($runtimeNames))
    Complete-NativePackageStage $folder $publishedFolder
    $published = $true
    Write-Output $publishedFolder
} finally {
    if (-not $published) { Remove-NativePackageStage $folder $publishedFolder }
}
