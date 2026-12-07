param(
    [Parameter(Mandatory)] [string] $Executable,
    [Parameter(Mandatory)] [string] $Tsp,
    [Parameter(Mandatory)] [string] $Table,
    [Parameter(Mandatory)] [string] $Work
)
$ErrorActionPreference = 'Stop'
if (-not $IsLinux) { throw 'This fixture requires Linux systemd notification semantics' }
$Work = Join-Path $Work ([Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $Work | Out-Null
$recording = Join-Path $Work 'fixture.ts'
& $Tsp --bitrate 1000000 -I null 2000 -P inject $Table --pid 0x0011 --inter-packet 50 --stuffing -O file $recording
if ($LASTEXITCODE -ne 0) { throw 'Cannot generate SDT fixture' }
$data = Join-Path $Work 'data'
$gate = Join-Path $Work 'gate.ts'
& mkfifo $gate
if ($LASTEXITCODE -ne 0) { throw 'Cannot create FIFO fixture' }
# Nonblocking writer proves the scan reached its first tuner read.
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class FixtureFifo {
    [DllImport("libc", SetLastError=true)] public static extern int open(string path, int flags);
    [DllImport("libc", SetLastError=true)] public static extern nint write(int fd, byte[] bytes, nuint count);
    [DllImport("libc")] public static extern int close(int fd);
    [DllImport("libc", SetLastError=true)] public static extern int kill(int pid, int signal);
}
"@
$socketPath = Join-Path '/tmp' ('qvntuner-notify-' + [Guid]::NewGuid().ToString('N'))
$socket = [Net.Sockets.Socket]::new([Net.Sockets.AddressFamily]::Unix, [Net.Sockets.SocketType]::Dgram, [Net.Sockets.ProtocolType]::Unspecified)
$socket.Bind([Net.Sockets.UnixDomainSocketEndPoint]::new($socketPath))
$socket.ReceiveTimeout = 10000
function FreePort {
    $listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
    try { $listener.Start(); return $listener.LocalEndpoint.Port } finally { $listener.Stop() }
}
$devicePort = FreePort
$apiPort = FreePort
while ($apiPort -eq $devicePort) { $apiPort = FreePort }
$info = [Diagnostics.ProcessStartInfo]::new($Executable)
$info.UseShellExecute = $false
$info.RedirectStandardOutput = $true
$info.RedirectStandardError = $true
$info.Environment['NOTIFY_SOCKET'] = $socketPath
foreach ($arg in @('--service', '--emulate', $gate, '--port', "$devicePort", '--api-port', "$apiPort", '--guide-seconds', '0', '--data', $data)) { $info.ArgumentList.Add($arg) }
$process = [Diagnostics.Process]::Start($info)
$stdoutTask = $process.StandardOutput.ReadToEndAsync()
$stderrTask = $process.StandardError.ReadToEndAsync()
$writer = -1
try {
    $bytes = [byte[]]::new(64)
    $read = $socket.Receive($bytes)
    if ([Text.Encoding]::ASCII.GetString($bytes, 0, $read) -ne 'READY=1') { throw 'No systemd readiness notice' }
    $health = Invoke-RestMethod "http://127.0.0.1:$apiPort/api/v1/health" -TimeoutSec 3
    if ($health.status -ne 'ok' -or $health.api -ne 1) { throw 'Health not ready' }
    $empty = Invoke-RestMethod "http://127.0.0.1:$apiPort/api/v1/lineup" -TimeoutSec 3
    if (@($empty).Count -ne 0) { throw 'Unexpected lineup before initial scan' }
    $deadline = [DateTime]::UtcNow.AddSeconds(5)
    while ($writer -lt 0 -and [DateTime]::UtcNow -lt $deadline) {
        $writer = [FixtureFifo]::open($gate, 1 -bor 2048)
        if ($writer -lt 0) { Start-Sleep -Milliseconds 50 }
    }
    if ($writer -lt 0) { throw 'Initial scan never opened its tuner' }
    $running = Invoke-RestMethod "http://127.0.0.1:$apiPort/api/v1/scan" -TimeoutSec 3
    if (-not $running.running -or $running.generation -ne 1) { throw 'Initial generation was not committed before tuning' }
    # The existing reader owns the FIFO; the second open sees a regular recording.
    [IO.File]::Move($gate, (Join-Path $Work 'opened-gate.ts'))
    [IO.File]::Copy($recording, $gate)
    $packetPair = [IO.File]::ReadAllBytes($recording)[0..375]
    if ([FixtureFifo]::write($writer, $packetPair, 376) -ne 376) { throw 'Cannot release tuner gate' }
    $null = [FixtureFifo]::close($writer); $writer = -1
    $deadline = [DateTime]::UtcNow.AddSeconds(10)
    $completed = $false
    while ([DateTime]::UtcNow -lt $deadline) {
        $scan = Invoke-RestMethod "http://127.0.0.1:$apiPort/api/v1/scan" -TimeoutSec 3
        if (-not $scan.running -and $scan.outcome -eq 'completed') { $completed = $true; break }
        Start-Sleep -Milliseconds 50
    }
    if (-not $completed -or $scan.generation -ne 1) { throw 'Startup scan did not complete at generation one' }
    $lineup = Invoke-RestMethod "http://127.0.0.1:$apiPort/api/v1/lineup" -TimeoutSec 3
    if (@($lineup).Count -eq 0) { throw 'Startup scan did not replace lineup' }
    if ([FixtureFifo]::kill($process.Id, 15) -ne 0 -or -not $process.WaitForExit(5000) -or $process.ExitCode -ne 0) { throw 'Service failed graceful SIGTERM' }
    $read = $socket.Receive($bytes)
    if ([Text.Encoding]::ASCII.GetString($bytes, 0, $read) -ne 'STOPPING=1') { throw 'No systemd stopping notice' }
    if ($stdoutTask.GetAwaiter().GetResult().Length -ne 0) { throw 'Service emitted stdout' }
    Write-Output 'Systemd fixture: READY and health before an initial scan; blocked FIFO released; scan completed; SIGTERM and STOPPING within five seconds.'
} finally {
    if ($writer -ge 0) { $null = [FixtureFifo]::close($writer) }
    if (-not $process.HasExited) { $process.Kill(); $process.WaitForExit(1000) | Out-Null }
    $socket.Dispose()
    $stderrTask.GetAwaiter().GetResult() | Set-Content -LiteralPath (Join-Path $Work 'service.log')
}

$persisted = Join-Path $data 'lineup.json'
if (-not (Test-Path -LiteralPath $persisted)) { throw 'Completed scan did not persist a snapshot' }
$childInfo = [Diagnostics.ProcessStartInfo]::new($Executable)
$childInfo.UseShellExecute = $false
$childInfo.RedirectStandardOutput = $true
$childInfo.RedirectStandardError = $true
$childToken = [Convert]::ToHexString([Security.Cryptography.RandomNumberGenerator]::GetBytes(32))
$childInfo.Environment['QVNTUNER_TOKEN'] = $childToken
foreach ($arg in @('--child', "$PID", '--emulate', $gate, '--data', $data)) { $childInfo.ArgumentList.Add($arg) }
$child = [Diagnostics.Process]::Start($childInfo)
$childErrors = $child.StandardError.ReadToEndAsync()
try {
    $readyTask = $child.StandardOutput.ReadLineAsync()
    if (-not $readyTask.Wait(5000)) { throw 'Restored child did not become ready' }
    $ready = $readyTask.GetAwaiter().GetResult() | ConvertFrom-Json
    $health = Invoke-RestMethod "http://127.0.0.1:$($ready.apiPort)/api/v1/health" -TimeoutSec 3
    if ($health.lineup -ne 'restored') { throw "Child did not restore lineup: $($health.lineup)" }
    $restored = Invoke-RestMethod "http://127.0.0.1:$($ready.apiPort)/api/v1/lineup" -TimeoutSec 3
    if (@($restored).Count -eq 0) { throw 'Restored lineup is empty' }
    $scan = Invoke-RestMethod "http://127.0.0.1:$($ready.apiPort)/api/v1/scan" -TimeoutSec 3
    if ($scan.generation -ne 1 -or $scan.running) { throw 'Restart did not restore the generation without scanning' }
    $null = Invoke-RestMethod "http://127.0.0.1:$($ready.apiPort)/api/v1/scan" -Method Post -Headers @{Authorization="Bearer $childToken"} -TimeoutSec 3
    $deadline = [DateTime]::UtcNow.AddSeconds(10)
    do {
        $scan = Invoke-RestMethod "http://127.0.0.1:$($ready.apiPort)/api/v1/scan" -TimeoutSec 3
        if (-not $scan.running) { break }
        Start-Sleep -Milliseconds 50
    } while ([DateTime]::UtcNow -lt $deadline)
    if ($scan.running -or $scan.outcome -ne 'completed' -or $scan.generation -ne 2) { throw 'Restarted child did not advance to generation two' }
    if ([FixtureFifo]::kill($child.Id, 15) -ne 0 -or -not $child.WaitForExit(5000) -or $child.ExitCode -ne 0) { throw 'Restored child did not stop' }
    if ($child.StandardOutput.ReadToEnd().Length -ne 0) { throw 'Restored child emitted extra stdout' }
} finally {
    if (-not $child.HasExited) { $child.Kill(); $child.WaitForExit(1000) | Out-Null }
    $childErrors.GetAwaiter().GetResult() | Set-Content -LiteralPath (Join-Path $Work 'restored-child.log')
}
Write-Output 'Restart fixture: restored lineup and generation one before readiness; explicit scan advanced to generation two.'
$oldBytes = [IO.File]::ReadAllBytes($persisted)
if ((& id -u) -ne '0') {
    $originalMode = [IO.File]::GetUnixFileMode($data)
    [IO.File]::SetUnixFileMode($data, [IO.UnixFileMode]::UserRead -bor [IO.UnixFileMode]::UserExecute)
    $readonlySocketPath = Join-Path '/tmp' ('qvntuner-notify-' + [Guid]::NewGuid().ToString('N'))
    $readonlySocket = [Net.Sockets.Socket]::new([Net.Sockets.AddressFamily]::Unix, [Net.Sockets.SocketType]::Dgram, [Net.Sockets.ProtocolType]::Unspecified)
    $readonlySocket.Bind([Net.Sockets.UnixDomainSocketEndPoint]::new($readonlySocketPath))
    $readonlySocket.ReceiveTimeout = 10000
    $info.Environment['NOTIFY_SOCKET'] = $readonlySocketPath
    $readonlyToken = [Guid]::NewGuid().ToString('N')
    $info.Environment['QVNTUNER_TOKEN'] = $readonlyToken
    $readonlyHost = [Diagnostics.Process]::Start($info)
    $readonlyOut = $readonlyHost.StandardOutput.ReadToEndAsync()
    $readonlyErr = $readonlyHost.StandardError.ReadToEndAsync()
    try {
        $read = $readonlySocket.Receive($bytes)
        if ([Text.Encoding]::ASCII.GetString($bytes, 0, $read) -ne 'READY=1') { throw 'Read-only data host not ready' }
        $refused = Invoke-WebRequest "http://127.0.0.1:$apiPort/api/v1/scan" -Method Post -Headers @{Authorization="Bearer $readonlyToken"} -SkipHttpErrorCheck -TimeoutSec 3
        if ($refused.StatusCode -ne 503 -or ($refused.Content | ConvertFrom-Json).code -ne 'scan.persistence_refused') { throw 'Read-only storage did not refuse scan start' }
        $scan = Invoke-RestMethod "http://127.0.0.1:$apiPort/api/v1/scan" -TimeoutSec 3
        if ($scan.running -or $scan.generation -ne 2) { throw 'Refused start changed the generation' }
        $health = Invoke-RestMethod "http://127.0.0.1:$apiPort/api/v1/health" -TimeoutSec 3
        if ($health.lineup -ne 'restored' -or $health.scanRefusal -ne 'scan.persistence_refused') { throw 'Read-only host did not retain lineup and name the refusal' }
        if ([Convert]::ToBase64String($oldBytes) -ne [Convert]::ToBase64String([IO.File]::ReadAllBytes($persisted))) { throw 'Read-only snapshot changed' }
        if ([FixtureFifo]::kill($readonlyHost.Id, 15) -ne 0 -or -not $readonlyHost.WaitForExit(5000) -or $readonlyHost.ExitCode -ne 0) { throw 'Read-only host failed shutdown' }
        $warningText = $readonlyErr.GetAwaiter().GetResult()
        if (@($warningText -split '\r?\n' | Where-Object { $_ -match '\[warning\].*Lineup snapshot could not persist the next scan generation' }).Count -ne 1) { throw 'Expected exactly one generation-refusal Warning' }
        Write-Output 'Read-only service data: scan refused, previous generation and mapping unchanged, one persistence Warning, orderly stop.'
    } finally {
        if (-not $readonlyHost.HasExited) { $readonlyHost.Kill(); $readonlyHost.WaitForExit(1000) | Out-Null }
        $readonlySocket.Dispose()
        [IO.File]::SetUnixFileMode($data, $originalMode)
    }
}
function Start-ConsoleFixture([string] $DataDirectory) {
    $device = FreePort
    $api = FreePort
    while ($api -eq $device) { $api = FreePort }
    $consoleInfo = [Diagnostics.ProcessStartInfo]::new($Executable)
    $consoleInfo.UseShellExecute = $false
    $consoleInfo.RedirectStandardOutput = $true
    $consoleInfo.RedirectStandardError = $true
    foreach ($arg in @('--emulate', $gate, '--data', $DataDirectory, '--port', "$device", '--api-port', "$api", '--guide-seconds', '0')) {
        $consoleInfo.ArgumentList.Add($arg)
    }
    $process = [Diagnostics.Process]::Start($consoleInfo)
    return @{ Process = $process; Api = $api; Out = $process.StandardOutput.ReadToEndAsync(); Err = $process.StandardError.ReadToEndAsync() }
}

if ((& id -u) -ne '0') {
    $originalMode = [IO.File]::GetUnixFileMode($data)
    $readonlyMode = [IO.UnixFileMode]::UserRead -bor [IO.UnixFileMode]::UserExecute
    [IO.File]::SetUnixFileMode($data, $readonlyMode)
    $restoredConsole = $null
    try {
        $restoredConsole = Start-ConsoleFixture $data
        $deadline = [DateTime]::UtcNow.AddSeconds(5)
        $health = $null
        do {
            try { $health = Invoke-RestMethod "http://127.0.0.1:$($restoredConsole.Api)/api/v1/health" -TimeoutSec 1 }
            catch { $health = $null }
            if ($health -or $restoredConsole.Process.HasExited) { break }
            Start-Sleep -Milliseconds 50
        } while ([DateTime]::UtcNow -lt $deadline)
        if (-not $health -or $health.lineup -ne 'restored' -or $health.scanRefusal -ne 'scan.persistence_refused') {
            throw 'Console with restored channels did not serve the refused initial scan'
        }
        $scan = Invoke-RestMethod "http://127.0.0.1:$($restoredConsole.Api)/api/v1/scan" -TimeoutSec 3
        if ($scan.running -or $scan.generation -ne 2) { throw 'Console changed the refused generation' }
        if ([FixtureFifo]::kill($restoredConsole.Process.Id, 15) -ne 0 -or
            -not $restoredConsole.Process.WaitForExit(5000) -or $restoredConsole.Process.ExitCode -ne 0) {
            throw 'Restored console failed shutdown'
        }
    } finally {
        if ($restoredConsole -and -not $restoredConsole.Process.HasExited) {
            $restoredConsole.Process.Kill(); $restoredConsole.Process.WaitForExit(1000) | Out-Null
        }
        [IO.File]::SetUnixFileMode($data, $originalMode)
    }

    $emptyData = Join-Path $Work 'empty-console'
    New-Item -ItemType Directory -Path $emptyData | Out-Null
    $emptyMode = [IO.File]::GetUnixFileMode($emptyData)
    [IO.File]::SetUnixFileMode($emptyData, $readonlyMode)
    $emptyConsole = $null
    try {
        $emptyConsole = Start-ConsoleFixture $emptyData
        if (-not $emptyConsole.Process.WaitForExit(5000) -or $emptyConsole.Process.ExitCode -ne 1) {
            throw 'Console without a mapping did not fail the refused initial scan'
        }
        if ($emptyConsole.Err.GetAwaiter().GetResult() -notmatch 'scan\.persistence_refused') {
            throw 'Empty console did not name the storage refusal'
        }
    } finally {
        if ($emptyConsole -and -not $emptyConsole.Process.HasExited) {
            $emptyConsole.Process.Kill(); $emptyConsole.Process.WaitForExit(1000) | Out-Null
        }
        [IO.File]::SetUnixFileMode($emptyData, $emptyMode)
    }
    Write-Output 'Read-only console: restored mapping served with named refusal; empty mapping exited one.'
}
