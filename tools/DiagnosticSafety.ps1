# Definitions only. Builds and runs call Assert-DiagnosticDiskSpace before they write anything.
# Owner decision 2026-12-15: the campaign/approval gate on builds and runs was removed; only the
# free-disk floor remains so diagnostics cannot fill the SSD. The historical ledger stays in
# analysis/diagnostic-experiment.json.
function Get-DiagnosticStorageUsage {
    [CmdletBinding()]
    param([Parameter(Mandatory=$true)][string]$WorkspaceRoot)
    $relativeRoots=@('iso\local-analysis\logs','local-tools\steel-battalion-game\build-xpp-seeded\ProducerTrace','local-tools\steel-battalion-game\build-xpp-seeded\ProducerTrace-Candidates','local-tools\steel-battalion-game\build-xpp-seeded\diagnostic-bundles','local-tools\steel-battalion-game\build-xpp-seeded\diagnostic-backups')
    $roots = @($relativeRoots | ForEach-Object { Join-Path $WorkspaceRoot $_ } | Where-Object { Test-Path -LiteralPath $_ })
    if ($roots.Count -eq 0) {
        return [pscustomobject]@{AllocatedBytes=0L;LogicalBytes=0L}
    }
    if (-not ('SBDiagnosticStorage' -as [type])) {
        Add-Type -TypeDefinition @'
using System;using System.IO;using System.Runtime.InteropServices;
public static class SBDiagnosticStorage {
 [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] static extern uint GetCompressedFileSizeW(string p,out uint hi);
 public static long Allocated(string p){uint hi;uint lo=GetCompressedFileSizeW(@"\\?\"+Path.GetFullPath(p),out hi);if(lo==UInt32.MaxValue&&Marshal.GetLastWin32Error()!=0)throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());return ((long)hi<<32)|lo;}
}
'@
    }
    [long]$allocated=0;[long]$logical=0
    foreach($path in $roots){
        $stack=New-Object 'Collections.Generic.Stack[string]';$stack.Push($path)
        while($stack.Count -gt 0){
            $directory=$stack.Pop()
            if([IO.File]::GetAttributes($directory) -band [IO.FileAttributes]::ReparsePoint){throw "Diagnostic budget cannot follow linked directory: $directory"}
            foreach($entry in [IO.Directory]::EnumerateFileSystemEntries($directory)){
                $attributes=[IO.File]::GetAttributes($entry)
                if($attributes -band [IO.FileAttributes]::ReparsePoint){throw "Diagnostic budget cannot follow linked path: $entry"}
                if($attributes -band [IO.FileAttributes]::Directory){$stack.Push($entry)}
                else{$logical+=([IO.FileInfo]$entry).Length;$allocated+=[SBDiagnosticStorage]::Allocated($entry)}
            }
        }
    }
    [pscustomobject]@{AllocatedBytes=$allocated;LogicalBytes=$logical}
}

function Assert-DiagnosticDiskSpace {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$WorkspaceRoot,
        [long]$ReserveBytes = 512MB,
        [long]$MinimumFreeBytes = 10GB
    )
    $drive = [IO.DriveInfo]::new([IO.Path]::GetPathRoot([IO.Path]::GetFullPath($WorkspaceRoot)))
    if ($drive.AvailableFreeSpace - $ReserveBytes -lt $MinimumFreeBytes) {
        throw ("Diagnostics blocked: {0:N1} GiB free on {1}; keep at least {2:N1} GiB after a {3:N0} MiB reserve." -f
            ($drive.AvailableFreeSpace / 1GB), $drive.Name, ($MinimumFreeBytes / 1GB), ($ReserveBytes / 1MB))
    }
}
