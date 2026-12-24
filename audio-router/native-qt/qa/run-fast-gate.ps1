param(
    [string]$BuildDir = "build-ci",
    [string]$Configuration = "Release",
    [switch]$SkipConfigure = $false,
    [switch]$SkipPackage = $false
)

$ErrorActionPreference = "Stop"

function Write-Step([string]$Name) {
    Write-Host ""
    Write-Host "=== $Name ==="
}

function Resolve-QtPrefix {
    foreach ($candidate in @(
        $env:CMAKE_PREFIX_PATH,
        $env:QT_ROOT_DIR,
        "C:\vcpkg\installed\x64-windows"
    )) {
        if (-not [string]::IsNullOrWhiteSpace($candidate) -and (Test-Path $candidate)) {
            return $candidate
        }
    }
    return ""
}

. (Join-Path $PSScriptRoot "smoke-launch.ps1")

function Resolve-MakensisPath {
    $command = Get-Command makensis.exe -ErrorAction SilentlyContinue
    if ($command) {
        return $command.Source
    }
    foreach ($candidate in @(
        "C:\Program Files (x86)\NSIS\makensis.exe",
        "C:\Program Files\NSIS\makensis.exe",
        (Join-Path (Resolve-Path (Join-Path $nativeQtRoot "..\..")) "game-capture\.tools\nsis-3.11\makensis.exe"),
        (Join-Path (Resolve-Path (Join-Path $nativeQtRoot "..\..")) "game-capture\.tools\nsis-3.11\Bin\makensis.exe")
    )) {
        if (Test-Path $candidate) {
            return $candidate
        }
    }
    return ""
}

function Resolve-SevenZipExe {
    $command = Get-Command 7z.exe -ErrorAction SilentlyContinue
    if ($command) {
        return $command.Source
    }
    foreach ($candidate in @(
        "C:\Program Files\7-Zip\7z.exe",
        "C:\Program Files (x86)\7-Zip\7z.exe"
    )) {
        if (Test-Path $candidate) {
            return $candidate
        }
    }
    return ""
}

$nativeQtRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$reportDir = Join-Path $PSScriptRoot "reports"
New-Item -ItemType Directory -Force -Path $reportDir | Out-Null
$timestamp = Get-Date -Format "yyyyMMdd-HHmmss"
$reportPath = Join-Path $reportDir "fast-gate-$timestamp.md"
Set-Location $nativeQtRoot

$results = @()

if (-not $SkipConfigure) {
    Write-Step "Configure"
    $cmakeArgs = @(
        "-S", ".",
        "-B", $BuildDir,
        "-G", "Visual Studio 17 2022",
        "-A", "x64",
        "-DVDO_CABLE_BUILD_TESTS=ON"
    )
    $qtPrefix = Resolve-QtPrefix
    if ($qtPrefix) {
        $cmakeArgs += @("-DCMAKE_PREFIX_PATH=$qtPrefix")
    }
    cmake @cmakeArgs
    if ($LASTEXITCODE -ne 0) {
        throw "CMake configure failed."
    }
    $results += "- Configure: PASS"
}

Write-Step "Build"
cmake --build $BuildDir --config $Configuration --target vdocable vdocable_logic_test vdocable_audio_test vdocable_ui_test vdocable_preset_test vdocable_stream_test
if ($LASTEXITCODE -ne 0) {
    throw "Build failed."
}
$results += "- Build: PASS"

Write-Step "CTest"
ctest --test-dir $BuildDir -C $Configuration --output-on-failure
if ($LASTEXITCODE -ne 0) {
    throw "CTest failed."
}
$results += "- CTest: PASS"

Write-Step "Smoke Launch"
$exePath = Resolve-ExecutablePath -RepoRoot $nativeQtRoot -BuildDir $BuildDir -Configuration $Configuration
if (-not $exePath) {
    throw "Could not locate vdocable.exe after build."
}
Invoke-SmokeLaunch -ExecutablePath $exePath -PathValue (Get-SmokeLaunchPath $exePath)
$results += "- Smoke launch: PASS"

if (-not $SkipPackage) {
    Write-Step "Packaging"
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "build-release.ps1") -BuildDir $BuildDir -Configuration $Configuration -Version "0.0.0-ci" -SkipCodeSigning -SkipVirusTotal
    if ($LASTEXITCODE -ne 0) {
        throw "Release packaging failed."
    }

    $distRoot = Join-Path $nativeQtRoot "dist"
    $zipPath = Join-Path $distRoot "vdocable-win64.zip"
    if (-not (Test-Path $zipPath)) {
        throw "Missing packaged ZIP artifact: $zipPath"
    }
    if ((Resolve-MakensisPath) -and -not (Test-Path (Join-Path $distRoot "vdocable-setup.exe"))) {
        throw "NSIS is present but setup artifact is missing."
    }
    if ((Resolve-SevenZipExe) -and -not (Test-Path (Join-Path $distRoot "vdocable-portable.exe"))) {
        throw "7-Zip is present but portable artifact is missing."
    }
    $stageExe = Join-Path $distRoot "vdocable-0.0.0-ci-win64\vdocable.exe"
    if (-not (Test-Path $stageExe)) {
        throw "Missing packaged stage executable: $stageExe"
    }
    foreach ($crtName in @("MSVCP140.dll", "VCRUNTIME140.dll", "VCRUNTIME140_1.dll")) {
        if (-not (Test-Path (Join-Path (Split-Path -Parent $stageExe) $crtName))) {
            throw "Missing required VC runtime DLL in package staging: $crtName"
        }
    }
    $sevenZip = Resolve-SevenZipExe
    if ($sevenZip) {
        Write-Step "Check download aliases and packaged files"
        $formats = @("win64.zip", "portable.exe")
        if (Resolve-MakensisPath) { $formats += "setup.exe" }
        $stage = Split-Path -Parent $stageExe
        $checkDir = Join-Path $distRoot ("check-" + [guid]::NewGuid().ToString("N"))
        New-Item -ItemType Directory -Path $checkDir | Out-Null
        try {
            foreach ($format in $formats) {
                $aliasPath = Join-Path $distRoot "vdocable-$format"
                $versionedPath = Join-Path $distRoot "vdocable-0.0.0-ci-$format"
                cmake -E compare_files $aliasPath $versionedPath
                if ($LASTEXITCODE) {
                    throw "Alias differs from the versioned download: $format"
                }
                $target = Join-Path $checkDir $format
                & $sevenZip x $aliasPath "-o$target" -y | Out-Null
                if ($LASTEXITCODE) { throw "Cannot extract $format" }
                foreach ($file in Get-ChildItem -LiteralPath $stage -Recurse -File) {
                    $relative = $file.FullName.Substring($stage.Length + 1)
                    $copy = Join-Path $target $relative
                    cmake -E compare_files $copy $file.FullName
                    if ($LASTEXITCODE) {
                        throw "Packaged file differs from the stage: $format/$relative"
                    }
                }
            }
        } finally {
            Remove-Item -LiteralPath $checkDir -Recurse -Force
        }
        $results += "- Download aliases and packaged files: PASS"
    }
    Invoke-SmokeLaunch -ExecutablePath $stageExe -PathValue "C:\Windows\System32;C:\Windows;C:\Windows\System32\Wbem" -TimeoutMs 10000
    $results += "- Packaged smoke launch: PASS"
    $results += "- Packaging: PASS"
}

$lines = @(
    "# Fast Gate Report",
    "",
    "- Date: $(Get-Date -Format "yyyy-MM-dd HH:mm:ss")",
    "- BuildDir: $BuildDir",
    "- Configuration: $Configuration",
    "- Executable: $exePath",
    ""
) + $results
Set-Content -Path $reportPath -Value $lines -Encoding UTF8

Write-Host ""
Write-Host "Report written to: $reportPath"
