Set-StrictMode -Version Latest

function Read-NativeMachine([string] $Path) {
    $stream = [IO.File]::OpenRead($Path)
    $reader = [IO.BinaryReader]::new($stream)
    try {
        if ($stream.Length -lt 20) { throw 'Truncated binary header' }
        $magic = $reader.ReadUInt32()
        if (($magic -band 0xffff) -eq 0x5a4d) {
            if ($stream.Length -lt 64) { throw 'Truncated PE header' }
            $stream.Position = 0x3c
            $offset = $reader.ReadUInt32()
            if ($offset -lt 64 -or [uint64]$offset + 26 -gt [uint64]$stream.Length) { throw 'Invalid PE offset' }
            $stream.Position = $offset
            if ($reader.ReadUInt32() -ne 0x4550) { throw 'Invalid PE signature' }
            $machine = $reader.ReadUInt16()
            $stream.Position = [uint64]$offset + 20
            $optionalSize = $reader.ReadUInt16()
            if ($optionalSize -lt 2 -or [uint64]$offset + 24 + $optionalSize -gt [uint64]$stream.Length) { throw 'Truncated PE optional header' }
            $stream.Position = [uint64]$offset + 24
            if ($reader.ReadUInt16() -ne 0x20b) { throw 'Unsupported PE optional header' }
            $architecture = switch ($machine) { 0x8664 {'x64'} 0xaa64 {'arm64'} default {throw 'Unsupported PE machine'} }
            return @{ Format='PE'; Architecture=$architecture }
        }
        if ($magic -eq 0x464c457f) {
            if ($stream.Length -lt 64) { throw 'Truncated ELF64 header' }
            $class = $reader.ReadByte()
            $encoding = $reader.ReadByte()
            $version = $reader.ReadByte()
            if ($class -ne 2 -or $encoding -ne 1 -or $version -ne 1) { throw 'Unsupported ELF class, encoding or version' }
            $stream.Position = 18
            $machine = $reader.ReadUInt16()
            $architecture = switch ($machine) { 62 {'x64'} 183 {'arm64'} default {throw 'Unsupported ELF machine'} }
            return @{ Format='ELF'; Architecture=$architecture }
        }
        if ($magic -eq [uint32]0xfeedfacfL) {
            if ($stream.Length -lt 32) { throw 'Truncated Mach-O header' }
            $machine = $reader.ReadUInt32()
            $architecture = switch ($machine) { 0x01000007 {'x64'} 0x0100000c {'arm64'} default {throw 'Unsupported Mach-O machine'} }
            return @{ Format='Mach-O'; Architecture=$architecture }
        }
        throw 'Unrecognized native binary'
    } finally { $reader.Dispose(); $stream.Dispose() }
}

function Assert-NativeMachine([string] $Path, [string] $Rid) {
    $parts = $Rid.Split('-')
    if ($parts.Length -ne 2) { throw 'Invalid RID' }
    $format = switch ($parts[0]) { 'win' {'PE'} 'linux' {'ELF'} 'osx' {'Mach-O'} default {throw 'Unsupported RID'} }
    $machine = Read-NativeMachine $Path
    if ($machine.Format -cne $format -or $machine.Architecture -cne $parts[1]) { throw "Binary machine does not match RID: $Rid" }
}

function Invoke-NativeProbe([string] $Executable, [string[]] $Arguments, [int] $TimeoutMilliseconds = 10000) {
    if ($IsWindows) { . (Join-Path $PSScriptRoot 'NoNativeDialogs.ps1') }
    $info = [Diagnostics.ProcessStartInfo]::new($Executable)
    $info.WorkingDirectory = Split-Path $Executable -Parent
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    foreach ($argument in $Arguments) { $info.ArgumentList.Add($argument) }
    if ($IsWindows) { $info.Environment['PATH'] = "$env:SystemRoot\System32;$env:SystemRoot" }
    else {
        $null = $info.Environment.Remove('LD_LIBRARY_PATH')
        $null = $info.Environment.Remove('DYLD_LIBRARY_PATH')
        $null = $info.Environment.Remove('DYLD_FALLBACK_LIBRARY_PATH')
    }
    $process = [Diagnostics.Process]::Start($info)
    try {
        $output = $process.StandardOutput.ReadToEndAsync()
        $errors = $process.StandardError.ReadToEndAsync()
        if (-not $process.WaitForExit($TimeoutMilliseconds)) {
            $process.Kill($true)
            $process.WaitForExit()
            throw "Native probe timed out"
        }
        $text = $output.GetAwaiter().GetResult()
        $null = $errors.GetAwaiter().GetResult()
        if ($process.ExitCode -ne 0) { throw "Native probe failed ($($process.ExitCode))" }
        $line = $text.TrimEnd("`r", "`n")
        if ($line.Contains("`n") -or $line.Contains("`r") -or $line.Length -eq 0) { throw "Invalid native probe output" }
        return $line
    } finally { $process.Dispose() }
}

function Assert-NativeBuildInfo([string] $Output, [string] $Version, [string] $SourceCommit) {
    $reported = $Output | ConvertFrom-Json -AsHashtable -ErrorAction Stop
    if ($reported -isnot [System.Collections.IDictionary] -or $reported.sourceCommit -isnot [string] -or
        $reported.version -isnot [string] -or $reported.sourceCommit -cnotmatch '^[0-9a-f]{40}$' -or
        $reported.sourceCommit -cne $SourceCommit -or $reported.version -cne $Version) {
        throw 'Embedded build provenance does not match the package'
    }
}

function Test-WindowsOsLibrary([string] $Name) {
    return $Name.ToLowerInvariant() -in @(
        'api-ms-win-core-synch-l1-2-0.dll','api-ms-win-crt-convert-l1-1-0.dll','api-ms-win-crt-environment-l1-1-0.dll','api-ms-win-crt-filesystem-l1-1-0.dll','api-ms-win-crt-heap-l1-1-0.dll','api-ms-win-crt-locale-l1-1-0.dll','api-ms-win-crt-math-l1-1-0.dll','api-ms-win-crt-private-l1-1-0.dll','api-ms-win-crt-runtime-l1-1-0.dll','api-ms-win-crt-stdio-l1-1-0.dll','api-ms-win-crt-string-l1-1-0.dll','api-ms-win-crt-time-l1-1-0.dll','api-ms-win-crt-utility-l1-1-0.dll',
        'advapi32.dll','bcrypt.dll','bcryptprimitives.dll','cfgmgr32.dll','combase.dll','comdlg32.dll',
        'crypt32.dll','cryptbase.dll','dbghelp.dll','dnsapi.dll','gdi32.dll','hid.dll','iphlpapi.dll',
        'kernel32.dll','kernelbase.dll','msvcrt.dll','ncrypt.dll','normaliz.dll','ntdll.dll','ole32.dll',
        'oleaut32.dll','powrprof.dll','psapi.dll','quartz.dll','rpcrt4.dll','secur32.dll','setupapi.dll',
        'shell32.dll','shlwapi.dll','ucrtbase.dll','user32.dll','userenv.dll','version.dll','winhttp.dll',
        'wininet.dll','winmm.dll','winscard.dll','wintrust.dll','winusb.dll','ws2_32.dll','wsock32.dll')
}

function Test-DebugRuntimeName([string] $Name) {
    return $Name -match '^(ucrtbased|vcruntime\d+(?:_\d+)?d(?:_.*)?|msvcp\d+d(?:_.*)?|concrt\d+d(?:_.*)?)\.dll$'
}

function Assert-SameNativeFile([string] $First, [string] $Second, [string] $Name) {
    if ((Get-FileHash -LiteralPath $First -Algorithm SHA256).Hash -cne (Get-FileHash -LiteralPath $Second -Algorithm SHA256).Hash) {
        throw "Conflicting dependency: $Name"
    }
}

function Resolve-NativeRuntime([string] $Name, [string[]] $Directories) {
    if ([IO.Path]::GetFileName($Name) -cne $Name -or $Name -match '[/\\]' -or [string]::IsNullOrWhiteSpace($Name)) { throw 'Invalid runtime basename' }
    $selected = $null
    foreach ($directory in $Directories) {
        $candidate = Join-Path $directory $Name
        if (Test-Path -LiteralPath $candidate -PathType Leaf) {
            $candidate = (Resolve-Path -LiteralPath $candidate).Path
            if ($selected) { Assert-SameNativeFile $selected $candidate $Name }
            else { $selected = $candidate }
        }
    }
    return $selected
}

function New-NativePackageStage([string] $Destination) {
    $Destination = [IO.Path]::GetFullPath($Destination)
    if (Test-Path -LiteralPath $Destination) { throw 'Package destination already exists' }
    $parent = Split-Path $Destination -Parent
    New-Item -ItemType Directory -Path $parent -Force | Out-Null
    $stage = Join-Path $parent ('.' + (Split-Path $Destination -Leaf) + '.' + [Guid]::NewGuid().ToString('N') + '.tmp')
    New-Item -ItemType Directory -Path $stage | Out-Null
    return $stage
}

function Remove-NativePackageStage([string] $Stage, [string] $Destination) {
    if (-not (Test-Path -LiteralPath $Stage -PathType Container)) { return }
    $parent = (Resolve-Path -LiteralPath (Split-Path ([IO.Path]::GetFullPath($Destination)) -Parent)).Path
    if ((Get-Item -LiteralPath $Stage).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Linked package stage' }
    $resolved = (Resolve-Path -LiteralPath $Stage).Path
    $leaf = Split-Path $resolved -Leaf
    $expected = '.' + (Split-Path $Destination -Leaf) + '.'
    $comparison = if ($IsWindows) {[StringComparison]::OrdinalIgnoreCase} else {[StringComparison]::Ordinal}
    if (-not $resolved.StartsWith($parent + [IO.Path]::DirectorySeparatorChar, $comparison) -or
        -not $leaf.StartsWith($expected, [StringComparison]::Ordinal) -or $leaf -notmatch '\.[0-9a-f]{32}\.tmp$' -or
        (Split-Path $resolved -Parent) -ne $parent) { throw 'Refusing to remove a path outside the package stage' }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}

function Complete-NativePackageStage([string] $Stage, [string] $Destination) {
    if (Test-Path -LiteralPath $Destination) { throw 'Package destination already exists' }
    [IO.Directory]::Move($Stage, $Destination)
}

function Get-GlibcRequirement([string[]] $Lines) {
    $required = [version]'0.0'
    $needs = $false
    foreach ($line in $Lines) {
        if ($line -match '^Version needs section') { $needs = $true; continue }
        if ($line -match '^Version .* section') { $needs = $false; continue }
        if (-not $needs) { continue }
        if ($line -match 'Name:\s+GLIBC_PRIVATE\b') { throw 'Private glibc symbol dependency' }
        if ($line -match 'Name:\s+GLIBC_(\d+\.\d+(?:\.\d+)?)\b') {
            $candidate = [version]$Matches[1]
            if ($candidate -gt $required) { $required = $candidate }
        }
    }
    return $required
}

function Assert-GlibcFloor([version] $Required, [version] $Declared) {
    if ($Required -gt $Declared) { throw "Required glibc $Required exceeds declared floor $Declared" }
}

function Resolve-WindowsRuntimeNotice([string] $Name) {
    $rules = [ordered]@{
        '^qvntuner\.exe$|^qvn_(tsduck|satip)_bridge\.dll$' = 'LICENSE'
        '^ts(core|duck)\.dll$|^ts(core|duck)\..+\.(xml|names)$' = 'licenses/tsduck/LICENSE.txt'
        '^(lib)?hdhomerun\.dll$' = 'licenses/libhdhomerun/LICENSE'
        '^sentry\.dll$' = 'licenses/msvc-sentry-native/copyright'
        '^(msvcp|vcruntime|concrt|vcomp)\d+.*\.dll$' = 'licenses/msvc-redist/NOTICE.txt'
        '^lib(gcc_s|stdc\+\+).+\.dll$' = 'licenses/ucrt-libgcc/COPYING.RUNTIME'
        '^libwinpthread.+\.dll$' = 'licenses/ucrt-libwinpthread/COPYING'
        '^libbrotli.+\.dll$' = 'licenses/ucrt-brotli/LICENSE'
        '^lib(crypto|ssl)-4-.+\.dll$' = 'licenses/ucrt-openssl/LICENSE'
        '^lib(crypto|ssl)-3-.+\.dll$' = 'licenses/msvc-openssl/copyright'
        '^libspdlog.*\.dll$' = 'licenses/ucrt-spdlog/LICENSE'
        '^spdlog\.dll$' = 'licenses/msvc-spdlog/copyright'
        '^libfmt.*\.dll$' = 'licenses/ucrt-fmt/LICENSE'
        '^fmt\.dll$' = 'licenses/msvc-fmt/copyright'
        '^libz-.+\.dll$' = 'licenses/ucrt-zlib/LICENSE'
        '^zlib1\.dll$' = 'licenses/msvc-zlib/copyright'
        '^libzstd.*\.dll$' = 'licenses/ucrt-zstd/LICENSE'
    }
    foreach ($pattern in $rules.Keys) { if ($Name -match $pattern) { return $rules[$pattern] } }
    throw "No licence mapping for runtime: $Name"
}

function Assert-NativeManifest([string] $Stage, [string[]] $RuntimePaths) {
    $manifestPath = Join-Path $Stage 'manifest.json'
    if (-not (Test-Path -LiteralPath $manifestPath -PathType Leaf)) { throw 'Missing payload manifest' }
    $Manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json -AsHashtable
    if ($Manifest.repository -cne 'https://github.com/nickayl/qvntunerlib') { throw 'Invalid package repository' }
    $expected = [Collections.Generic.Dictionary[string,object]]::new([StringComparer]::Ordinal)
    foreach ($entry in $Manifest.files) {
        $name = [string]$entry.path
        if ([IO.Path]::IsPathRooted($name) -or $name -match '(^|/)\.\.?(/|$)|\\' -or -not $expected.TryAdd($name, $entry)) { throw "Invalid manifest path: $name" }
    }
    $tree = @(Get-ChildItem -LiteralPath $Stage -Recurse -Force)
    if ($tree | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint }) { throw 'Linked payload entry' }
    $actual = @($tree | Where-Object { -not $_.PSIsContainer })
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($file in $actual) {
        $name = [IO.Path]::GetRelativePath($Stage, $file.FullName).Replace('\','/')
        if ($file.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Linked payload file: $name" }
        if ($name -ceq 'manifest.json') { continue }
        if (-not $expected.ContainsKey($name) -or -not $seen.Add($name)) { throw "Unexpected payload file: $name" }
        $entry = $expected[$name]
        if ($file.Length -ne $entry.size -or (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash.ToLowerInvariant() -cne $entry.sha256) {
            throw "Payload digest mismatch: $name"
        }
    }
    if ($seen.Count -ne $expected.Count) { throw 'Manifest files do not match the payload tree' }
    $runtime = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($name in $RuntimePaths) { $null = $runtime.Add($name) }
    $covered = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($entry in $Manifest.closure) {
        if (-not $runtime.Contains($entry.path) -or -not $covered.Add($entry.path) -or -not $expected.ContainsKey($entry.licence) -or
            $runtime.Contains($entry.licence) -or -not $expected.ContainsKey($entry.path) -or $expected[$entry.path].sha256 -cne $entry.sha256) {
            throw "Invalid runtime licence closure: $($entry.path)"
        }
    }
    if ($covered.Count -ne $runtime.Count) { throw 'Runtime licence closure is incomplete' }
}

function Read-NativeBuildMetadata([string] $Build) {
    $cache = Join-Path $Build 'CMakeCache.txt'
    function CacheValue([string] $Key) {
        $found = @(Select-String -LiteralPath $cache -Pattern ('^' + [regex]::Escape($Key) + ':[^=]+=(.*)$'))
        if ($found.Count -ne 1) { throw "Missing or duplicate cache metadata: $Key" }
        return $found[0].Matches[0].Groups[1].Value
    }
    $version = CacheValue 'CMAKE_PROJECT_VERSION'
    $revision = CacheValue 'QVN_SOURCE_COMMIT'
    $type = CacheValue 'CMAKE_BUILD_TYPE'
    $cmakeVersion = '{0}.{1}.{2}' -f (CacheValue 'CMAKE_CACHE_MAJOR_VERSION'), (CacheValue 'CMAKE_CACHE_MINOR_VERSION'), (CacheValue 'CMAKE_CACHE_PATCH_VERSION')
    if ($version -cnotmatch '^[0-9]+\.[0-9]+\.[0-9]+$' -or $revision -cnotmatch '^[0-9a-f]{40}$' -or $type -cne 'Release') {
        throw 'Invalid Release build metadata'
    }
    $compiler = Join-Path $Build "CMakeFiles/$cmakeVersion/CMakeCXXCompiler.cmake"
    $id = @(Select-String -LiteralPath $compiler -Pattern '^set\(CMAKE_CXX_COMPILER_ID "([^"]+)"\)$')
    $compilerVersion = @(Select-String -LiteralPath $compiler -Pattern '^set\(CMAKE_CXX_COMPILER_VERSION "([^"]+)"\)$')
    if ($id.Count -ne 1 -or $compilerVersion.Count -ne 1) { throw 'Compiler metadata unavailable' }
    return @{ Version=$version; SourceCommit=$revision; CMake=$cmakeVersion;
        Compiler=@{ id=$id[0].Matches[0].Groups[1].Value; version=$compilerVersion[0].Matches[0].Groups[1].Value } }
}

Export-ModuleMember -Function Read-NativeMachine,Assert-NativeMachine,Invoke-NativeProbe,Assert-NativeBuildInfo,Test-WindowsOsLibrary,Test-DebugRuntimeName,Assert-SameNativeFile,Resolve-NativeRuntime,New-NativePackageStage,Remove-NativePackageStage,Complete-NativePackageStage,Get-GlibcRequirement,Assert-GlibcFloor,Resolve-WindowsRuntimeNotice,Assert-NativeManifest,Read-NativeBuildMetadata
