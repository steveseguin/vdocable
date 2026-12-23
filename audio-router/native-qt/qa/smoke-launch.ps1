function Get-SmokeLaunchPath([string]$ExecutablePath) {
    $dirs = @()
    $candidates = @("C:\vcpkg\installed\x64-windows\bin")
    if (-not [string]::IsNullOrWhiteSpace($env:QT_ROOT_DIR)) {
        $candidates = @((Join-Path $env:QT_ROOT_DIR "bin")) + $candidates
    }
    foreach ($candidate in $candidates) {
        if (-not [string]::IsNullOrWhiteSpace($candidate) -and (Test-Path $candidate)) {
            $dirs += $candidate
        }
    }
    return ($dirs + @((Split-Path -Parent $ExecutablePath), $env:PATH)) -join ";"
}

function Resolve-ExecutablePath([string]$RepoRoot, [string]$BuildDir, [string]$Configuration) {
    $candidates = @(
        (Join-Path $RepoRoot "$BuildDir/bin/$Configuration/vdocable.exe"),
        (Join-Path $RepoRoot "$BuildDir/bin/vdocable.exe")
    )
    foreach ($candidate in $candidates) {
        if (Test-Path $candidate) {
            return (Resolve-Path $candidate).Path
        }
    }
    return ""
}

function Invoke-SmokeLaunch([string]$ExecutablePath, [string]$PathValue, [int]$AutoExitMs = 2500, [int]$TimeoutMs = 10000) {
    $workingDir = Split-Path -Parent $ExecutablePath
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $ExecutablePath
    $psi.WorkingDirectory = $workingDir
    $psi.Arguments = "--smoke-test --auto-exit-ms $AutoExitMs"
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.EnvironmentVariables["PATH"] = $PathValue

    $process = [System.Diagnostics.Process]::Start($psi)
    try {
        $stdout = $process.StandardOutput.ReadToEndAsync()
        $stderr = $process.StandardError.ReadToEndAsync()
        if (-not $process.WaitForExit($TimeoutMs)) {
            $process.Kill()
            throw "Smoke launch timed out for $ExecutablePath"
        }
        if ($process.ExitCode -ne 0) {
            throw "Smoke launch exited with code $($process.ExitCode) for $ExecutablePath`nSTDOUT: $($stdout.Result)`nSTDERR: $($stderr.Result)"
        }
    } finally {
        $process.Dispose()
    }
}
