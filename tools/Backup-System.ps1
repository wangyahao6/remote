# Run on the controlled machine under an authorized backup account.
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string] $Destination
)

$ErrorActionPreference = 'Stop'
if ($Destination -notmatch '^\\\\[^\\.:?][^\\]*\\[^\\]+(?:\\[^\\]+)*\\?$') {
    throw 'Destination must be an existing authenticated UNC share.'
}

$backup = Join-Path $env:SystemRoot 'System32\wbadmin.exe'
if (-not (Test-Path -LiteralPath $backup -PathType Leaf)) {
    throw 'Windows backup (wbadmin.exe) is unavailable in this environment.'
}
if (-not (Test-Path -LiteralPath $Destination -PathType Container)) {
    throw 'The backup destination is unreachable for this account.'
}

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss-fff'
$runFolder = Join-Path $Destination "$env:COMPUTERNAME-$stamp"
New-Item -Path $runFolder -ItemType Directory -ErrorAction Stop | Out-Null
& $backup start backup "-backupTarget:$runFolder" -allCritical -vssCopy -quiet
if ($LASTEXITCODE -ne 0) {
    throw "wbadmin failed with exit code $LASTEXITCODE. Check the Windows Backup event log."
}
Write-Output "System backup completed: $runFolder"
