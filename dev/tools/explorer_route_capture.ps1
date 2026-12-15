[CmdletBinding()]
param(
    [ValidateRange(8, 30)][int]$Seconds = 20,
    [switch]$CheckProfile
)

$ErrorActionPreference = 'Stop'
$wpr = Join-Path $env:SystemRoot 'System32\wpr.exe'
$profile = (Join-Path $PSScriptRoot 'explorer_route_capture.wprp') + '!ExplorerRoute.light'
if ($CheckProfile) {
    & $wpr -profiledetails $profile
    exit $LASTEXITCODE
}

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (!$principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run Capture-Explorer-Route.cmd as administrator.'
}

$captureId = [Guid]::NewGuid().ToString('N')
$instance = 'CRFRoute-' + $captureId
$stamp = [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss')
$name = 'CRF-Explorer-Route-' + $stamp + '-' + $captureId.Substring(0, 8)
$work = Join-Path ([IO.Path]::GetTempPath()) $name
$desktop = [Environment]::GetFolderPath([Environment+SpecialFolder]::DesktopDirectory)
$zip = Join-Path $desktop ($name + '.zip')
$etl = Join-Path $work 'explorer-route.etl'
$metadata = Join-Path $work 'capture.json'
$status = Join-Path $work 'wpr-status.txt'
$active = $false
$saved = $false
New-Item -ItemType Directory -Path $work | Out-Null
try {
    Write-Host 'Prepare one received test file with the Open Folder button ready.'
    Write-Host 'This trace may include process command lines and local paths. Share it privately.'
    [void](Read-Host 'Press Enter when ready to start')
    Write-Host "Trace session: $instance"
    & $wpr -start $profile -instancename $instance
    if ($LASTEXITCODE -ne 0) { throw "WPR could not start ($LASTEXITCODE)." }
    $active = $true
    $started = [DateTime]::UtcNow
    Write-Host "Recording for $Seconds seconds. Click Open Folder once now."
    Start-Sleep -Seconds $Seconds
    $stopping = [DateTime]::UtcNow
    & $wpr -status collectors -instancename $instance | Set-Content -LiteralPath $status -Encoding UTF8
    & $wpr -stop $etl 'CRF Explorer route: one Open Folder action' -skipPdbGen -instancename $instance
    if ($LASTEXITCODE -ne 0) { throw "WPR could not save ($LASTEXITCODE)." }
    $active = $false
    if (!(Test-Path -LiteralPath $etl -PathType Leaf) -or (Get-Item -LiteralPath $etl).Length -eq 0) {
        throw 'WPR did not produce a nonempty trace.'
    }
    $flash = Read-Host 'Did Explorer flash? [Y/N, Enter if unsure]'
    [ordered]@{
        capture_id = $captureId
        os_build = [Environment]::OSVersion.Version.ToString()
        ready_utc = $started.ToString('o')
        stopping_utc = $stopping.ToString('o')
        flash = switch ($flash) { 'Y' { 'yes' } 'N' { 'no' } default { 'unknown' } }
        scope = 'Windows Shell and process events; no screen capture'
    } | ConvertTo-Json | Set-Content -LiteralPath $metadata -Encoding UTF8
    Compress-Archive -LiteralPath @($etl, $metadata, $status) -DestinationPath $zip
    $saved = $true
    Write-Host "Saved: $zip"
} finally {
    if ($active) {
        & $wpr -cancel -instancename $instance
        if ($LASTEXITCODE -ne 0) { Write-Warning "Could not cancel trace session: $instance" }
    }
    if ($saved) {
        Remove-Item -LiteralPath $etl, $metadata, $status -ErrorAction SilentlyContinue
        Remove-Item -LiteralPath $work -ErrorAction SilentlyContinue
    } elseif (Test-Path -LiteralPath $etl -PathType Leaf) {
        Write-Warning "Raw trace retained: $etl"
    } else {
        Remove-Item -LiteralPath $status -ErrorAction SilentlyContinue
        Remove-Item -LiteralPath $work -ErrorAction SilentlyContinue
    }
}
