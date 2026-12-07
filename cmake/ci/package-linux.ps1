[CmdletBinding()]
param(
    [Parameter(Mandatory)] [ValidateSet('linux-x64','linux-arm64')] [string] $Rid,
    [Parameter(Mandatory)] [string] $Build,
    [Parameter(Mandatory)] [string] $Output,
    [Parameter(Mandatory)] [string] $SourceCommit,
    [string] $ContainerDigest,
    [version] $MinimumGlibc = [version]'2.35'
)
$ErrorActionPreference = 'Stop'
$Build = (Resolve-Path -LiteralPath $Build).Path
$triplet = $Rid.Substring(6) + '-linux'
$share = Join-Path $Build "vcpkg_installed/$triplet/share"
$licences = @{}
foreach ($component in @('fmt','spdlog','nlohmann-json')) {
    $licences[$component] = Join-Path $share $component
}
foreach ($component in @('curl','liblzma','libunwind','openssl','sentry-native','zlib')) {
    $directory = Join-Path $share $component
    $licences[$component] = $directory
}
$licences['libstdcxx'] = '/usr/share/doc/libstdc++6'
$licences['libgcc'] = '/usr/share/doc/libgcc-s1'
$package = @{
    Rid = $Rid
    Executable = (Join-Path $Build 'src/host/qvntuner')
    Output = $Output
    SourceCommit = $SourceCommit
    NamedLicenseDirectory = $licences
    MinimumGlibc = $MinimumGlibc
}
if ($ContainerDigest) { $package.ContainerDigest = $ContainerDigest }
& (Join-Path $PSScriptRoot '../PackageNative.ps1') @package
