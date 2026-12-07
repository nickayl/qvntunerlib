$ErrorActionPreference = 'Stop'
$installer = Join-Path $env:RUNNER_TEMP 'TSDuck-Win64-3.45-4798.exe'
Invoke-WebRequest 'https://github.com/tsduck/tsduck/releases/download/v3.45-4798/TSDuck-Win64-3.45-4798.exe' -OutFile $installer
if ((Get-FileHash $installer -Algorithm SHA256).Hash.ToLowerInvariant() -ne 'd1d1dae29e82d9c9dde8380fd562d2995e6cb702706031fa9574ebc06092bc57') { throw 'TSDuck checksum mismatch' }
$installed = Start-Process $installer -ArgumentList '/S','/all=true' -WindowStyle Hidden -Wait -PassThru
if ($installed.ExitCode -ne 0) { throw "TSDuck install failed: $($installed.ExitCode)" }
$env:TSDUCK = Join-Path $env:ProgramFiles 'TSDuck'
if (-not (Test-Path "$env:TSDUCK/include/tsduck")) { throw 'TSDuck SDK missing' }
"TSDUCK=$env:TSDUCK" >> $env:GITHUB_ENV
$baseline = (Get-Content -LiteralPath 'vcpkg.json' -Raw | ConvertFrom-Json).'builtin-baseline'
if ($baseline -cnotmatch '^[0-9a-f]{40}$') { throw 'Invalid vcpkg baseline' }
$env:VCPKG_ROOT = Join-Path $env:RUNNER_TEMP 'vcpkg'
git clone --filter=blob:none --no-checkout https://github.com/microsoft/vcpkg.git $env:VCPKG_ROOT
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
git -C $env:VCPKG_ROOT checkout --detach $baseline
if ($LASTEXITCODE -ne 0 -or (git -C $env:VCPKG_ROOT rev-parse HEAD).Trim() -cne $baseline) { throw 'vcpkg revision mismatch' }
& (Join-Path $env:VCPKG_ROOT 'bootstrap-vcpkg.bat') -disableMetrics
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
"VCPKG_ROOT=$env:VCPKG_ROOT" >> $env:GITHUB_ENV
