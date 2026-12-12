# Observe a running process without changing the game or its graphics settings.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateRange(1,2147483647)][int]$ProcessId,
    [ValidateRange(1,86400)][int]$Samples = 300,
    [string]$OutputFile = "gpu-$ProcessId-$(Get-Date -Format yyyyMMdd-HHmmss).csv"
)
$ErrorActionPreference = 'Stop'
$process = Get-Process -Id $ProcessId
$prefix = "pid_${ProcessId}_"
$null = New-Item -ItemType File -Path $OutputFile
$timer = [Diagnostics.Stopwatch]::StartNew()
for ($i = 0; $i -lt $Samples; ++$i) {
    $process.Refresh()
    if ($process.HasExited) { break }
    $time = [datetime]::UtcNow.ToString('o')
    $privateBytes = $process.PrivateMemorySize64
    $instances = @{}
    Get-CimInstance Win32_PerfRawData_GPUPerformanceCounters_GPUProcessMemory -Filter "Name LIKE '$prefix%'" |
        Where-Object { $_.Name.StartsWith($prefix) } |
        ForEach-Object { $instances[$_.Name.Substring($prefix.Length)] = $_ }
    $adapters = Get-CimInstance Win32_PerfRawData_GPUPerformanceCounters_GPUAdapterMemory
    if (!$adapters) { throw 'Windows GPU memory counters unavailable' }
    foreach ($adapter in $adapters) {
        $memory = $instances[$adapter.Name]
        [pscustomobject]@{
            TimeUtc = $time
            ProcessId = $ProcessId
            Adapter = $adapter.Name
            AdapterDedicatedBytes = $adapter.DedicatedUsage
            AdapterSharedBytes = $adapter.SharedUsage
            ProcessDedicatedBytes = $memory.DedicatedUsage
            ProcessSharedBytes = $memory.SharedUsage
            ProcessCommittedBytes = $memory.TotalCommitted
            ProcessPrivateBytes = $privateBytes
        } | Export-Csv -LiteralPath $OutputFile -Append -NoTypeInformation -Encoding UTF8
    }
    $delay = ($i + 1) * 1000 - $timer.ElapsedMilliseconds
    if ($delay -gt 0 -and $i + 1 -lt $Samples) { Start-Sleep -Milliseconds $delay }
}
Get-Item -LiteralPath $OutputFile
