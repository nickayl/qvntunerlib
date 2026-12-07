param([Parameter(Mandatory)] [string] $CTest, [Parameter(Mandatory)] [string] $Build, [string] $Filter = '.')
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'NoNativeDialogs.ps1')
$absolute = (Get-Command $CTest -CommandType Application).Source
if ($IsWindows) { $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot" }
& $absolute --test-dir $Build --output-on-failure --timeout 90 -j 2 -R $Filter
exit $LASTEXITCODE
