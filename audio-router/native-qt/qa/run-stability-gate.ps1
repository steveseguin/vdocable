param(
    [string]$BuildDir = "build-ci",
    [string]$Configuration = "Release",
    [int]$Iterations = 3
)

$ErrorActionPreference = "Stop"

function Write-Step([string]$Name) {
    Write-Host ""
    Write-Host "=== $Name ==="
}

. (Join-Path $PSScriptRoot "smoke-launch.ps1")

$nativeQtRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$reportDir = Join-Path $PSScriptRoot "reports"
New-Item -ItemType Directory -Force -Path $reportDir | Out-Null
$timestamp = Get-Date -Format "yyyyMMdd-HHmmss"
$reportPath = Join-Path $reportDir "stability-gate-$timestamp.md"
Set-Location $nativeQtRoot

$exePath = Resolve-ExecutablePath -RepoRoot $nativeQtRoot -BuildDir $BuildDir -Configuration $Configuration
if (-not $exePath) {
    throw "Could not locate vdocable.exe after build."
}

$results = @()
$launchPath = Get-SmokeLaunchPath $exePath
for ($i = 1; $i -le [Math]::Max(1, $Iterations); $i++) {
    Write-Step "Smoke Cycle $i"
    Invoke-SmokeLaunch -ExecutablePath $exePath -PathValue $launchPath -AutoExitMs 1800
    $results += "- Smoke cycle ${i}: PASS"
}

$lines = @(
    "# Stability Gate Report",
    "",
    "- Date: $(Get-Date -Format "yyyy-MM-dd HH:mm:ss")",
    "- BuildDir: $BuildDir",
    "- Configuration: $Configuration",
    "- Executable: $exePath",
    "- Iterations: $Iterations",
    ""
) + $results
Set-Content -Path $reportPath -Value $lines -Encoding UTF8

Write-Host ""
Write-Host "Report written to: $reportPath"
