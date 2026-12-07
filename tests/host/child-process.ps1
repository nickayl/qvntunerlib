param(
    [Parameter(Mandatory)] [string] $Executable,
    [Parameter(Mandatory)] [string] $Tsp,
    [Parameter(Mandatory)] [string] $Table,
    [Parameter(Mandatory)] [string] $Work,
    [string] $ConsoleBreakProbe,
    [string] $WrongBridge,
    [switch] $RunParent
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../../cmake/NoNativeDialogs.ps1')
function Start-Child([string[]] $Arguments, [string] $Out, [string] $Err) {
    $info = [Diagnostics.ProcessStartInfo]::new($Executable)
    $info.UseShellExecute = $false
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    foreach ($argument in $Arguments) { $info.ArgumentList.Add($argument) }
    $process = [Diagnostics.Process]::Start($info)
    # Drain both pipes while the child runs.
    $stdout = [IO.File]::Create($Out)
    $stderr = [IO.File]::Create($Err)
    $output = $process.StandardOutput.BaseStream.CopyToAsync($stdout)
    $errors = $process.StandardError.BaseStream.CopyToAsync($stderr)
    return @{ Process = $process; Output = $output; Errors = $errors; OutFile = $stdout; ErrFile = $stderr }
}
function Wait-Child($Child, [int] $Expected) {
    try {
        if (-not $Child.Process.WaitForExit(10000)) { throw 'Child failed to exit' }
        $null = $Child.Output.GetAwaiter().GetResult()
        $null = $Child.Errors.GetAwaiter().GetResult()
        if ($Child.Process.ExitCode -ne $Expected) { throw "Expected exit $Expected, got $($Child.Process.ExitCode)" }
    } finally {
        if (-not $Child.Process.HasExited) { $Child.Process.Kill() }
        $Child.OutFile.Dispose(); $Child.ErrFile.Dispose()
    }
}
if ($RunParent) {
    if (-not $env:QVNTUNER_TOKEN) { throw 'Fixture parent was not given a token' }
    # Direct file redirection keeps logs available after this parent ends.
    $window = @{}
    if ($IsWindows) { $window.WindowStyle = 'Hidden' }
    $child = Start-Process @window -FilePath $Executable -ArgumentList @('--child', $PID, '--emulate', ('"' + (Join-Path $Work 'fixture.ts') + '"'), '--listen', '0.0.0.0', '--discovery', '--verbose', '--data', ('"' + (Join-Path $Work 'logs') + '"')) -RedirectStandardOutput (Join-Path $Work 'ready.jsonl') -RedirectStandardError (Join-Path $Work 'host.log') -PassThru
    Set-Content -LiteralPath (Join-Path $Work 'child.pid') $child.Id
    $deadline = [DateTime]::UtcNow.AddSeconds(20)
    while (-not (Test-Path -LiteralPath (Join-Path $Work 'parent-stop')) -and [DateTime]::UtcNow -lt $deadline -and -not $child.HasExited) {
        Start-Sleep -Milliseconds 50
    }
    exit 0
}
$Work = Join-Path $Work ([Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $Work | Out-Null
& $Tsp --bitrate 1000000 -I null 2000 -P inject $Table --pid 0x0011 --inter-packet 50 --stuffing -O file (Join-Path $Work 'fixture.ts')
if ($LASTEXITCODE -ne 0) { throw 'Cannot generate recording' }
$oldToken = $env:QVNTUNER_TOKEN
try {
    $env:QVNTUNER_TOKEN = ''
    $bad = Start-Child @('--child', "$PID", '--emulate', (Join-Path $Work 'fixture.ts')) (Join-Path $Work 'no-token.out') (Join-Path $Work 'no-token.err')
    Wait-Child $bad 2
    if ((Get-Item (Join-Path $Work 'no-token.out')).Length -ne 0) { throw 'Bad token emitted ready' }
    $bad = Start-Child @('--child', '4294967295') (Join-Path $Work 'wrong-parent.out') (Join-Path $Work 'wrong-parent.err')
    Wait-Child $bad 3
    if ((Get-Item (Join-Path $Work 'wrong-parent.out')).Length -ne 0) { throw 'Wrong parent emitted ready' }
} finally { $env:QVNTUNER_TOKEN = $oldToken }
$parentInfo = [Diagnostics.ProcessStartInfo]::new((Join-Path $PSHOME $(if ($IsWindows) {'pwsh.exe'} else {'pwsh'})))
$parentInfo.UseShellExecute = $false
$fixtureToken = [Convert]::ToHexString([Security.Cryptography.RandomNumberGenerator]::GetBytes(32))
$parentInfo.Environment['QVNTUNER_TOKEN'] = $fixtureToken
foreach ($arg in @('-NoProfile', '-File', $PSCommandPath, '-Executable', $Executable, '-Tsp', $Tsp, '-Table', $Table, '-Work', $Work, '-RunParent')) { $parentInfo.ArgumentList.Add($arg) }
$parent = [Diagnostics.Process]::Start($parentInfo)
$child = $null
try {
    $deadline = [DateTime]::UtcNow.AddSeconds(15)
    $ready = $null
    while ([DateTime]::UtcNow -lt $deadline -and -not $parent.HasExited) {
        if (Test-Path -LiteralPath (Join-Path $Work 'child.pid')) {
            $pidText = Get-Content -LiteralPath (Join-Path $Work 'child.pid') -ErrorAction SilentlyContinue
            if ($pidText -and -not $child) { $child = [Diagnostics.Process]::GetProcessById([int]$pidText); $null = $child.Handle }
        }
        if (Test-Path -LiteralPath (Join-Path $Work 'ready.jsonl')) {
            $lines = @(Get-Content -LiteralPath (Join-Path $Work 'ready.jsonl') -ErrorAction SilentlyContinue)
            if ($lines.Count -eq 1) { $ready = $lines[0] | ConvertFrom-Json; if ($child) { break } }
        }
        Start-Sleep -Milliseconds 50
    }
    if (-not $ready.ready -or $ready.api -ne 1 -or $ready.apiPort -le 0 -or $ready.devicePort -le 0 -or $ready.apiPort -eq $ready.devicePort) { throw 'Invalid ready notice' }
    $health = Invoke-RestMethod "http://127.0.0.1:$($ready.apiPort)/api/v1/health" -TimeoutSec 3
    if ($health.api -ne 1 -or $health.status -ne 'ok' -or $health.lineup -ne 'empty') { throw 'Native frontend not ready before scan' }
    $before = Invoke-RestMethod "http://127.0.0.1:$($ready.apiPort)/api/v1/scan" -TimeoutSec 3
    if ($before.running -or $before.outcome -ne 'none' -or $before.generation -ne 0) { throw 'Child started an unsolicited scan' }
    $null = Invoke-RestMethod "http://127.0.0.1:$($ready.apiPort)/api/v1/scan" -Method Post -Headers @{ Authorization = "Bearer $fixtureToken" } -TimeoutSec 3
    $deadline = [DateTime]::UtcNow.AddSeconds(10)
    $completed = $false
    while ([DateTime]::UtcNow -lt $deadline) {
        $scan = Invoke-RestMethod "http://127.0.0.1:$($ready.apiPort)/api/v1/scan" -TimeoutSec 3
        if (-not $scan.running -and $scan.outcome -eq 'completed') { $completed = $true; break }
        Start-Sleep -Milliseconds 50
    }
    if (-not $completed -or $scan.generation -ne 1) { throw 'Explicit child scan did not complete at generation one' }
    $lineup = @(Invoke-RestMethod "http://127.0.0.1:$($ready.devicePort)/lineup.json" -TimeoutSec 3)
    if ($lineup.Count -eq 0) { throw 'Recording lineage not served' }
    Set-Content -LiteralPath (Join-Path $Work 'parent-stop') 'stop'
    if (-not $parent.WaitForExit(3000)) { throw 'Fixture parent failed to exit' }
    if (-not $child.WaitForExit(5000)) { throw 'Orphan child exceeded five seconds' }
    if ($IsWindows -and $child.ExitCode -ne 3) { throw "Orphan child exited $($child.ExitCode)" }
    if (@(Get-Content -LiteralPath (Join-Path $Work 'ready.jsonl')).Count -ne 1) { throw 'Unexpected stdout lines' }
    if (-not (Test-Path -LiteralPath (Join-Path $Work 'logs/qvntuner.log'))) { throw 'Data log missing' }
    Write-Output 'Child mode: token refusal, wrong parent refusal, empty ready before explicit POST scan, both HTTP frontends, rotating log path, parent loss within five seconds passed.'
} finally {
    if (-not $parent.HasExited) { $parent.Kill() }
    if ($child -and -not $child.HasExited) { $child.Kill() }
}

if ($ConsoleBreakProbe) {
    & $ConsoleBreakProbe $Executable (Join-Path $Work 'fixture.ts') $Work
    if ($LASTEXITCODE -ne 0) { throw 'CTRL_BREAK fixture failed' }
    Write-Output 'Private-console CTRL_BREAK exits cleanly with exactly one ready line.'
    & $ConsoleBreakProbe $Executable (Join-Path $Work 'fixture.ts') $Work 'ctrl-c'
    if ($LASTEXITCODE -ne 0) { throw 'CTRL_C fixture failed' }
    Write-Output 'Private-console CTRL_C exits cleanly with exactly one ready line.'
}
if ($WrongBridge) {
    $realExecutable = $Executable
    $oldToken = $env:QVNTUNER_TOKEN
    $isolated = Join-Path $Work 'isolated-host'
    New-Item -ItemType Directory -Path $isolated | Out-Null
    Copy-Item -LiteralPath $Executable -Destination $isolated
    Get-ChildItem -LiteralPath (Split-Path $Executable) -Filter '*.dll' -File |
        Where-Object Name -ne 'qvn_tsduck_bridge.dll' | ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $isolated }
    $Executable = Join-Path $isolated (Split-Path $Executable -Leaf)
    $env:QVNTUNER_TOKEN = [Convert]::ToHexString([Security.Cryptography.RandomNumberGenerator]::GetBytes(32))
    try {
        $bad = Start-Child @('--child', "$PID", '--emulate', (Join-Path $Work 'fixture.ts')) (Join-Path $Work 'missing-bridge.out') (Join-Path $Work 'missing-bridge.err')
        Wait-Child $bad 1
        if ((Get-Content -Raw (Join-Path $Work 'missing-bridge.err')) -notmatch 'qvn_tsduck_bridge\.dll: unavailable, expected 2') { throw 'Missing bridge refusal did not identify its ABI' }
        if ((Get-Item (Join-Path $Work 'missing-bridge.out')).Length -ne 0) { throw 'Missing bridge emitted ready' }
        Copy-Item -LiteralPath $WrongBridge -Destination (Join-Path $isolated 'qvn_tsduck_bridge.dll')
        $bad = Start-Child @('--child', "$PID", '--emulate', (Join-Path $Work 'fixture.ts')) (Join-Path $Work 'wrong-bridge.out') (Join-Path $Work 'wrong-bridge.err')
        Wait-Child $bad 1
        if ((Get-Content -Raw (Join-Path $Work 'wrong-bridge.err')) -notmatch 'qvn_tsduck_bridge\.dll: found 99, expected 2') { throw 'Wrong bridge refusal did not identify both versions' }
        if ((Get-Item (Join-Path $Work 'wrong-bridge.out')).Length -ne 0) { throw 'Wrong bridge emitted ready' }
        Write-Output 'Independent missing and ABI-99 bridge fixtures exit 1 before readiness.'
    } finally { $Executable = $realExecutable; $env:QVNTUNER_TOKEN = $oldToken }
}
