# Optional, system-wide second pass for support engineers. Run locally as administrator.
[CmdletBinding(SupportsShouldProcess)]
param(
    [ValidateRange(5,60)][int]$Seconds = 20,
    [string]$OutputFile = "gd-stacks-$(Get-Date -Format yyyyMMdd-HHmmss).etl"
)
$ErrorActionPreference = 'Stop'
$path = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputFile)
if ([IO.Path]::GetExtension($path) -ne '.etl' -or (Test-Path -LiteralPath $path)) {
    throw 'Choose an unused .etl filename.'
}
$wpr = (Get-Command wpr.exe -CommandType Application).Source
$instance = 'GDArena-' + [guid]::NewGuid().ToString('N')
if (-not $PSCmdlet.ShouldProcess($path, "Record system-wide CPU stacks and GPU events for $Seconds seconds")) {
    return
}
& $wpr -start CPU -start GPU -instancename $instance
if ($LASTEXITCODE -ne 0) {
    throw 'Could not start WPR. Check elevation and available profiles. Existing sessions were left alone.'
}
try {
    Start-Sleep -Seconds $Seconds
} finally {
    & $wpr -stop $path 'GD Arena performance investigation' -instancename $instance
    if ($LASTEXITCODE -ne 0) {
        throw "WPR could not save the trace. Check the recording named $instance."
    }
}
Get-Item -LiteralPath $path
