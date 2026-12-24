# This test installs the unsigned CI build machine-wide on a disposable runner.
$ErrorActionPreference = 'Stop'
if ($env:GITHUB_ACTIONS -ne 'true' -or $env:VDO_TEST_RUNNER -ne 'github-hosted') {
    throw 'Use the disposable GitHub-hosted Windows CI runner for this test.'
}
$dist = Join-Path $PSScriptRoot '..\dist'
$dir = Join-Path $env:ProgramFiles 'VDO Cable'
$shortcuts = @(
    (Join-Path ([Environment]::GetFolderPath('CommonPrograms')) 'VDO Cable\VDO Cable.lnk'),
    (Join-Path ([Environment]::GetFolderPath('CommonPrograms')) 'VDO Cable\Uninstall.lnk'),
    (Join-Path ([Environment]::GetFolderPath('CommonDesktopDirectory')) 'VDO Cable.lnk')
)
foreach ($path in @($dir) + $shortcuts) {
    if (Test-Path -LiteralPath $path) { throw "Pre-existing installation at $path" }
}
function Invoke-SetupStep([string]$Executable, [string]$Arguments = '/S', [switch]$ExpectFailure) {
    $process = Start-Process -FilePath $Executable -ArgumentList $Arguments -WindowStyle Hidden -Wait -PassThru
    if ($ExpectFailure -and !$process.ExitCode) { throw "Unexpected success running $Executable $Arguments" }
    if (!$ExpectFailure -and $process.ExitCode) { throw "$Executable failed with exit code $($process.ExitCode)" }
}

$other = Join-Path $env:RUNNER_TEMP ('another app ' + [guid]::NewGuid())
New-Item -ItemType Directory -Path $other | Out-Null
Set-Content -LiteralPath "$other\uninstall.exe" -Value 'keep'
Invoke-SetupStep "$dist\vdocable-setup.exe" "/S /D=$other" -ExpectFailure
if ((Get-Content -LiteralPath "$other\uninstall.exe") -ne 'keep' -or (Test-Path "$other\vdocable.exe")) {
    throw 'Setup overwrote an unrelated application.'
}

foreach ($operation in 'install', 'upgrade') {
    Invoke-SetupStep "$dist\vdocable-setup.exe"
    foreach ($path in $shortcuts) {
        if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing shared shortcut after $operation at $path" }
    }
    $stage = (Get-Item "$dist\vdocable-0.0.0-ci-win64").FullName
    foreach ($file in Get-ChildItem -LiteralPath $stage -Recurse -File) {
        $relative = [IO.Path]::GetRelativePath($stage, $file.FullName)
        cmake -E compare_files $file.FullName "$dir\$relative"
        if ($LASTEXITCODE) { throw "File mismatch after $operation for $relative" }
    }
    if ($operation -eq 'install') {
        Set-Content -LiteralPath "$dir\user.txt" -Value 'keep'
        Set-Content -LiteralPath "$dir\platforms\user.txt" -Value 'keep'
        Set-Content -LiteralPath "$dir\RELEASE-NOTES.txt" -Value 'previous version'
        $lock = [IO.File]::OpenRead("$dir\vdocable.exe")
        try {
            Invoke-SetupStep "$dist\vdocable-setup.exe" -ExpectFailure
            if ((Get-Content -LiteralPath "$dir\RELEASE-NOTES.txt") -ne 'previous version') {
                throw 'Upgrade modified files while the program was locked.'
            }
        } finally {
            $lock.Dispose()
        }
    }
}
. (Join-Path $PSScriptRoot '..\qa\smoke-launch.ps1')
Invoke-SmokeLaunch -ExecutablePath "$dir\vdocable.exe" -PathValue "$env:SystemRoot\System32;$env:SystemRoot"
Invoke-SetupStep "$dir\uninstall.exe"
foreach ($path in $shortcuts) {
    if (Test-Path -LiteralPath $path) { throw "Shortcut remained after uninstall at $path" }
}
foreach ($path in "$dir\user.txt", "$dir\platforms\user.txt") {
    if ((Get-Content -LiteralPath $path) -ne 'keep') { throw "User file changed at $path" }
}
if (@(Get-ChildItem -LiteralPath $dir -File -Recurse -Force).Count -ne 2) {
    throw 'Installed files remained after uninstall.'
}
