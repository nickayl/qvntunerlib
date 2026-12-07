$ErrorActionPreference = 'Stop'
$installer = Join-Path $env:RUNNER_TEMP 'TSDuck-Win64-3.45-4798.exe'
Invoke-WebRequest 'https://github.com/tsduck/tsduck/releases/download/v3.45-4798/TSDuck-Win64-3.45-4798.exe' -OutFile $installer
if ((Get-FileHash $installer -Algorithm SHA256).Hash.ToLowerInvariant() -ne 'd1d1dae29e82d9c9dde8380fd562d2995e6cb702706031fa9574ebc06092bc57') { throw 'TSDuck checksum mismatch' }
$installed = Start-Process $installer -ArgumentList '/S','/all=true' -WindowStyle Hidden -Wait -PassThru
if ($installed.ExitCode -ne 0) { throw "TSDuck install failed: $($installed.ExitCode)" }
$env:TSDUCK = Join-Path $env:ProgramFiles 'TSDuck'
if (-not (Test-Path "$env:TSDUCK/include/tsduck")) { throw 'TSDuck SDK missing' }
"TSDUCK=$env:TSDUCK" >> $env:GITHUB_ENV
$env:VCPKG_ROOT = $env:VCPKG_INSTALLATION_ROOT
if (-not $env:VCPKG_ROOT) { throw 'vcpkg root missing' }
"VCPKG_ROOT=$env:VCPKG_ROOT" >> $env:GITHUB_ENV
