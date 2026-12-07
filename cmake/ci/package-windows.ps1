[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $GccBuild,
    [Parameter(Mandatory)] [string] $MsvcBuild,
    [Parameter(Mandatory)] [string] $RuntimeBin,
    [Parameter(Mandatory)] [string] $Output,
    [Parameter(Mandatory)] [string] $SourceCommit
)
$ErrorActionPreference = 'Stop'
$RuntimeBin = (Resolve-Path -LiteralPath $RuntimeBin).Path
$MsvcBuild = (Resolve-Path -LiteralPath $MsvcBuild).Path
$GccBuild = (Resolve-Path -LiteralPath $GccBuild).Path
$root = Join-Path (Split-Path $RuntimeBin -Parent) 'share/licenses'
$vcShare = Join-Path $MsvcBuild 'vcpkg_installed/x64-windows/share'
$licences = @{}
foreach ($component in @('brotli','fmt','libgcc','libwinpthread','openssl','spdlog','zlib','zstd')) {
    $licences["ucrt-$component"] = Join-Path $root $component
}
foreach ($component in @('openssl','fmt','spdlog','nlohmann-json','sentry-native')) {
    $licences["msvc-$component"] = Join-Path $vcShare $component
}
if (Test-Path -LiteralPath (Join-Path $vcShare 'zlib') -PathType Container) {
    $licences['msvc-zlib'] = Join-Path $vcShare 'zlib'
}
$runtime = @($RuntimeBin)
if (-not $env:VCToolsRedistDir) { throw 'VC redistributable directory is required' }
$crtDirectories = @(Get-ChildItem (Join-Path $env:VCToolsRedistDir 'x64') -Directory -Filter 'Microsoft.VC*.CRT' | ForEach-Object FullName)
if ($crtDirectories.Count -eq 0) { throw 'VC x64 redistributable runtime is missing' }
$runtime += $crtDirectories
$package = @{
    Rid = 'win-x64'
    Executable = (Join-Path $GccBuild 'src/host/qvntuner.exe')
    Output = $Output
    SourceCommit = $SourceCommit
    RuntimeDirectory = $runtime
    NamedLicenseDirectory = $licences
    BridgeBuild = $MsvcBuild
    Live555Copyright = (Join-Path $vcShare 'live555/copyright')
}
& (Join-Path $PSScriptRoot '../PackageNative.ps1') @package
