param([Parameter(Mandatory)][string]$Repo,[string]$OutDir = "$PSScriptRoot\..\..\out\thickness")
$ErrorActionPreference = 'Stop'
$Repo = (Resolve-Path -LiteralPath $Repo).Path
$fixture = Join-Path $Repo 'presets\s05_thin_shell.json'
$lib = Join-Path $Repo 'build\Release\printsdf_core.lib'
$tree = (Get-Content -LiteralPath $fixture -Raw | ConvertFrom-Json).root
if ($tree.type -ne 'subtraction' -or $tree.a.type -ne 'sphere' -or $tree.b.type -ne 'sphere' -or $tree.a.radius -ne 0.60 -or $tree.b.radius -ne 0.57) {
    throw 'Unexpected fixture geometry'
}
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'No Visual Studio C++ toolchain found' }
& "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
$source = Join-Path $PSScriptRoot 'shell_check.cpp'
$target = New-Item -ItemType Directory -Path $OutDir -Force
Push-Location -LiteralPath $target.FullName
try {
    & cl.exe /nologo /std:c++17 /EHsc /O2 /MD /utf-8 "/I$Repo\include" "/I$Repo\src" $source "$lib" /Fe:shell_check.exe
    if ($LASTEXITCODE -ne 0) { throw 'Compilation failed' }
    $culture = [System.Globalization.CultureInfo]::InvariantCulture
    & .\shell_check.exe $tree.a.radius.ToString($culture) $tree.b.radius.ToString($culture)
    $status = $LASTEXITCODE
    "commit $(git -C $Repo rev-parse HEAD)", "fixture SHA256 $((Get-FileHash $fixture).Hash)", "lib SHA256 $((Get-FileHash $lib).Hash)", "exit $status" | Set-Content -Encoding UTF8 -LiteralPath .\run.txt
    Get-Content .\summary.csv
    if ($status -ne 0) { throw "QA failed, exit $status" }
} finally {
    Pop-Location
}
