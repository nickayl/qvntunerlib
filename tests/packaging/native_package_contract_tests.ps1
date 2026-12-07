param([Parameter(Mandatory)] [string] $Module, [Parameter(Mandatory)] [string] $Work)
$ErrorActionPreference = 'Stop'
Import-Module $Module -Force
$parent = (Resolve-Path -LiteralPath $Work).Path
$fixture = Join-Path $parent ('package-contract-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $fixture | Out-Null
$cases = 0
function Require([bool] $Condition, [string] $Message) {
    if (-not $Condition) { throw $Message }
}
function Refuses([scriptblock] $Action, [string] $Name) {
    $refused = $false
    try { & $Action | Out-Null } catch { $refused = $true }
    Require $refused "Accepted hostile package case: $Name"
    $script:cases++
}
function Entry([string] $Stage, [string] $Name) {
    $path = Join-Path $Stage $Name
    return [ordered]@{path=$Name; size=(Get-Item -LiteralPath $path).Length;
        sha256=(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()}
}
try {
    $pe = [byte[]]::new(128)
    $pe[0]=0x4d; $pe[1]=0x5a
    [BitConverter]::GetBytes([uint32]64).CopyTo($pe, 60)
    [BitConverter]::GetBytes([uint32]0x4550).CopyTo($pe, 64)
    [BitConverter]::GetBytes([uint16]0x8664).CopyTo($pe, 68)
    [BitConverter]::GetBytes([uint16]2).CopyTo($pe, 84)
    [BitConverter]::GetBytes([uint16]0x20b).CopyTo($pe, 88)
    $peFile=Join-Path $fixture 'pe.exe'
    [IO.File]::WriteAllBytes($peFile,$pe)
    Assert-NativeMachine $peFile 'win-x64'; $cases++
    Refuses {Assert-NativeMachine $peFile 'win-arm64'} 'PE machine'
    [BitConverter]::GetBytes([uint32]4096).CopyTo($pe,60)
    [IO.File]::WriteAllBytes($peFile,$pe)
    Refuses {Read-NativeMachine $peFile} 'PE offset'
    $elf=[byte[]]::new(64)
    $elf[0]=0x7f; $elf[1]=0x45; $elf[2]=0x4c; $elf[3]=0x46; $elf[4]=2; $elf[5]=1; $elf[6]=1; $elf[18]=62
    $elfFile=Join-Path $fixture 'elf'
    [IO.File]::WriteAllBytes($elfFile,$elf)
    Assert-NativeMachine $elfFile 'linux-x64'; $cases++
    Refuses {Assert-NativeMachine $elfFile 'linux-arm64'} 'ELF machine'
    $elf[4]=1; [IO.File]::WriteAllBytes($elfFile,$elf)
    Refuses {Read-NativeMachine $elfFile} 'ELF class'

    $revision = 'a' * 40
    Assert-NativeBuildInfo ('{"version":"0.5.0","sourceCommit":"' + $revision + '"}') '0.5.0' $revision; $cases++
    Refuses {Assert-NativeBuildInfo '{"version":"0.5.0","sourceCommit":"aaaaaaa"}' '0.5.0' $revision} 'revision prefix'
    Refuses {Assert-NativeBuildInfo ('{"version":"0.4.0","sourceCommit":"' + $revision + '"}') '0.5.0' $revision} 'version mismatch'
    $build = Join-Path $fixture 'build'
    New-Item -ItemType Directory -Path (Join-Path $build 'CMakeFiles/4.5.1') -Force | Out-Null
    $cache = @("CMAKE_PROJECT_VERSION:STATIC=0.5.0","QVN_SOURCE_COMMIT:STRING=$revision","CMAKE_BUILD_TYPE:STRING=Release",
        'CMAKE_CACHE_MAJOR_VERSION:INTERNAL=4','CMAKE_CACHE_MINOR_VERSION:INTERNAL=5','CMAKE_CACHE_PATCH_VERSION:INTERNAL=1')
    Set-Content -LiteralPath (Join-Path $build 'CMakeCache.txt') $cache
    Set-Content -LiteralPath (Join-Path $build 'CMakeFiles/4.5.1/CMakeCXXCompiler.cmake') @('set(CMAKE_CXX_COMPILER_ID "GNU")','set(CMAKE_CXX_COMPILER_VERSION "16.2.0")')
    $metadata = Read-NativeBuildMetadata $build
    Require ($metadata.SourceCommit -ceq $revision -and $metadata.Compiler.version -ceq '16.2.0') 'Build metadata not preserved'; $cases++
    $cache[1] += 'extra'; Set-Content -LiteralPath (Join-Path $build 'CMakeCache.txt') $cache
    Refuses {Read-NativeBuildMetadata $build} 'cache revision prefix'

    Require (Test-WindowsOsLibrary 'KERNEL32.dll') 'Missing known OS library'; $cases++
    Require (Test-WindowsOsLibrary 'api-ms-win-crt-runtime-l1-1-0.dll') 'Missing known API contract'; $cases++
    Require (-not (Test-WindowsOsLibrary 'api-ms-win-fake-l1-1-0.dll')) 'Unknown API set accepted'; $cases++
    Require (-not (Test-WindowsOsLibrary 'vcruntime140.dll')) 'VC runtime incorrectly allowed as OS'; $cases++
    Require (Test-DebugRuntimeName 'msvcp140d_atomic_wait.dll') 'Debug runtime alias accepted'; $cases++
    Require (-not (Test-DebugRuntimeName 'msvcp140_atomic_wait.dll')) 'Release runtime refused'; $cases++
    $one=Join-Path $fixture 'one'; $two=Join-Path $fixture 'two'
    New-Item -ItemType Directory -Path $one,$two | Out-Null
    Set-Content -LiteralPath (Join-Path $one 'runtime.dll') 'first'
    Set-Content -LiteralPath (Join-Path $two 'runtime.dll') 'second'
    Refuses {Resolve-NativeRuntime 'runtime.dll' @($one,$two)} 'basename collision'
    Set-Content -LiteralPath (Join-Path $two 'runtime.dll') 'first'
    Require ((Resolve-NativeRuntime 'runtime.dll' @($one,$two)) -eq (Join-Path $one 'runtime.dll')) 'Equal runtime copies refused'; $cases++
    Refuses {Resolve-NativeRuntime '../outside.dll' @($one)} 'runtime traversal'
    Require ((Resolve-WindowsRuntimeNotice 'libstdc++-6.dll') -eq 'licenses/ucrt-libgcc/COPYING.RUNTIME') 'GNU notice mapping absent'; $cases++
    Refuses {Resolve-WindowsRuntimeNotice 'unknown.dll'} 'unlicensed runtime'

    $versions = @('Version definition section', 'Name: GLIBC_2.99', 'Version needs section', 'Name: GLIBC_2.34', 'Name: GLIBC_2.35')
    Require ((Get-GlibcRequirement $versions) -eq [version]'2.35') 'glibc definitions mistaken for needs'; $cases++
    Assert-GlibcFloor ([version]'2.35') ([version]'2.35'); $cases++
    Refuses {Assert-GlibcFloor ([version]'2.43') ([version]'2.35')} 'glibc newer than floor'
    Refuses {Get-GlibcRequirement @('Version needs section','Name: GLIBC_PRIVATE')} 'private glibc symbols'

    $destination=Join-Path $fixture 'win-x64'
    $stage=New-NativePackageStage $destination
    try { Set-Content -LiteralPath (Join-Path $stage 'partial') 'partial'; throw 'fixture failure' }
    catch { }
    finally { Remove-NativePackageStage $stage $destination }
    Require (-not (Test-Path -LiteralPath $destination) -and -not (Test-Path -LiteralPath $stage)) 'Failed stage remained'; $cases++
    $stage=New-NativePackageStage $destination
    Set-Content -LiteralPath (Join-Path $stage 'qvntuner.exe') 'runtime'
    Set-Content -LiteralPath (Join-Path $stage 'LICENSE') 'notice'
    $hostEntry=Entry $stage 'qvntuner.exe'
    $noticeEntry=Entry $stage 'LICENSE'
    $manifest=[ordered]@{repository='https://github.com/nickayl/qvntunerlib';files=@($hostEntry,$noticeEntry);
        closure=@([ordered]@{path='qvntuner.exe';sha256=$hostEntry.sha256;licence='LICENSE'})}
    $manifestPath=Join-Path $stage 'manifest.json'
    Refuses {Assert-NativeManifest $stage @('qvntuner.exe')} 'missing manifest'
    $manifest | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $manifestPath
    Assert-NativeManifest $stage @('qvntuner.exe'); $cases++
    $manifest.closure[0].licence='missing'
    $manifest | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $manifestPath
    Refuses {Assert-NativeManifest $stage @('qvntuner.exe')} 'missing licence'
    $manifest.closure[0].licence='LICENSE'
    $manifest | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $manifestPath
    Set-Content -LiteralPath (Join-Path $stage 'extra') 'unexpected'
    Refuses {Assert-NativeManifest $stage @('qvntuner.exe')} 'extra file'
    Remove-Item -LiteralPath (Join-Path $stage 'extra')
    Set-Content -LiteralPath (Join-Path $stage 'qvntuner.exe') 'tampered'
    Refuses {Assert-NativeManifest $stage @('qvntuner.exe')} 'tampered runtime'
    Set-Content -LiteralPath (Join-Path $stage 'qvntuner.exe') 'runtime'
    Assert-NativeManifest $stage @('qvntuner.exe')
    Complete-NativePackageStage $stage $destination
    Require ((Test-Path -LiteralPath $destination) -and -not (Test-Path -LiteralPath $stage)) 'Atomic publish failed'; $cases++
    $shell=(Get-Process -Id $PID).Path
    Refuses {Invoke-NativeProbe $shell @('-NoProfile','-Command','Start-Sleep -Seconds 30') 100} 'probe deadline'
    "Native package contracts: $cases cases passed"
} finally {
    $resolved=(Resolve-Path -LiteralPath $fixture).Path
    $comparison=if($IsWindows){[StringComparison]::OrdinalIgnoreCase}else{[StringComparison]::Ordinal}
    if (-not $resolved.StartsWith($parent + [IO.Path]::DirectorySeparatorChar,$comparison) -or
        (Split-Path $resolved -Leaf) -notmatch '^package-contract-[0-9a-f]{32}$') { throw 'Unsafe fixture cleanup' }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
