param([string]$Python)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path $PSScriptRoot -Parent
Set-Location -LiteralPath $projectRoot
$venvPython = Join-Path $projectRoot '.tools\python\Scripts\python.exe'
if (-not (Test-Path -LiteralPath $venvPython)) {
    function Resolve-BuildPython([string]$Executable, [string[]]$LauncherArgs) {
        $probe = "import sys, sysconfig; print(sys.executable if sys.version_info[:2] == (3, 12) and sysconfig.get_platform() == 'win-amd64' else '')"
        try {
            $path = & $Executable @LauncherArgs -I -c $probe 2>$null
            if ($LASTEXITCODE -eq 0 -and $path -and (Test-Path -LiteralPath $path -PathType Leaf)) { return $path }
        } catch { return }
    }
    if ($Python) {
        $Python = Resolve-BuildPython $Python
    } else {
        $launcher = Get-Command py.exe -CommandType Application -ErrorAction SilentlyContinue
        if ($launcher) { $Python = Resolve-BuildPython $launcher.Source @('-3.12') }
        if (-not $Python) {
            $candidates = @(Get-Command python.exe,python3.exe -All -CommandType Application -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source)
            $candidates += Join-Path $env:LOCALAPPDATA 'Programs\Python\Python312\python.exe'
            $candidates += Join-Path $env:ProgramFiles 'Python312\python.exe'
            foreach ($candidate in $candidates) {
                if (-not (Test-Path -LiteralPath $candidate -PathType Leaf)) { continue }
                if ($candidate -like '*\Microsoft\WindowsApps\python*.exe') { continue }
                $Python = Resolve-BuildPython $candidate
                if ($Python) { break }
            }
        }
    }
    if (-not $Python) { throw 'Install Python 3.12 x64, or pass -Python C:\path\to\python.exe.' }
    & $Python -m venv .tools\python
    if ($LASTEXITCODE -ne 0) { throw 'Could not create the build Python environment.' }
}
& $venvPython -m pip install --disable-pip-version-check --cache-dir .tools\pip-cache -r scripts\requirements-build.txt
if ($LASTEXITCODE -ne 0) { throw 'Build dependency download failed.' }
& $venvPython scripts\fetch-qt.py
if ($LASTEXITCODE -ne 0) { throw 'Qt/MinGW download failed.' }
Write-Host 'Ready. Run: powershell -ExecutionPolicy Bypass -File scripts\build-windows.ps1'
