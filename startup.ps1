# Starts Open Agent Call with Windows (for the current user only).
#   .\startup.ps1            add it
#   .\startup.ps1 -Remove    take it out again
param([switch]$Remove)
$link = Join-Path ([Environment]::GetFolderPath('Startup')) 'Open Agent Call.lnk'
if ($Remove) {
    if (Test-Path $link) { Remove-Item $link }
    'Removed from Windows startup.'
    return
}
$exe = Join-Path $PSScriptRoot 'build\open-agent-call.exe'
if (-not (Test-Path $exe)) { throw 'Run build.cmd first.' }
$s = (New-Object -ComObject WScript.Shell).CreateShortcut($link)
$s.TargetPath = $exe
$s.Arguments = '--background'
$s.WorkingDirectory = Split-Path $exe
$s.Save()
"Added to Windows startup: $link"
