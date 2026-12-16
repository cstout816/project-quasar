[CmdletBinding()]
param()
# Tests the free-disk floor that Build-ProducerTrace.ps1 and Start-ProducerTrace.ps1
# call before they write anything. Never builds or starts the game.
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $projectRoot 'tools\DiagnosticSafety.ps1')
$script:passed = 0
function Assert-True([bool]$Value, [string]$Message) {
    if (-not $Value) { throw "FAIL: $Message" }
    $script:passed++
    Write-Output "PASS: $Message"
}
function Assert-Refused([scriptblock]$Code, [string]$Message, [string]$Text = '') {
    $caught = $false
    try { & $Code } catch {
        $caught = $true
        if ($Text -and $_.Exception.Message -notlike "*$Text*") {
            throw "Wrong refusal for $Message : $($_.Exception.Message)"
        }
    }
    Assert-True $caught $Message
}

$free = [IO.DriveInfo]::new([IO.Path]::GetPathRoot($projectRoot)).AvailableFreeSpace

Assert-Refused { Assert-DiagnosticDiskSpace -WorkspaceRoot $projectRoot -MinimumFreeBytes ($free + 1GB) } `
    'a floor above the free space is refused' 'Diagnostics blocked'
Assert-Refused { Assert-DiagnosticDiskSpace -WorkspaceRoot $projectRoot -MinimumFreeBytes 1MB -ReserveBytes $free } `
    'a reserve that would leave less than the floor is refused' 'Diagnostics blocked'
Assert-DiagnosticDiskSpace -WorkspaceRoot $projectRoot -MinimumFreeBytes 1MB -ReserveBytes 1MB
Assert-True $true 'a small reserve with a small floor passes'

$usage = Get-DiagnosticStorageUsage -WorkspaceRoot (Join-Path $env:TEMP ('sb-no-diagnostics-' + [guid]::NewGuid().ToString('N')))
Assert-True ($usage.AllocatedBytes -eq 0 -and $usage.LogicalBytes -eq 0) 'storage usage of a tree without diagnostic roots is zero'

foreach ($script in 'Build-ProducerTrace.ps1', 'Start-ProducerTrace.ps1') {
    $text = Get-Content -LiteralPath (Join-Path $projectRoot "tools\$script") -Raw
    Assert-True ($text -match 'Assert-DiagnosticDiskSpace') "$script checks free disk space before writing"
}
Write-Output "$script:passed checks passed"
