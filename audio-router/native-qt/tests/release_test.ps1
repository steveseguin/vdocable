# Exercise the publisher without access to a certificate or a GitHub release.
$ErrorActionPreference = 'Stop'
$root = Join-Path ([IO.Path]::GetTempPath()) ("vdocable-test-" + [guid]::NewGuid().ToString('N'))
$qa = Join-Path $root 'audio-router\native-qt\qa'
$publish = Join-Path $qa 'release-and-publish.ps1'

function Invoke-TestGitHub {
    $operation = $args[1]
    if ($operation -eq 'create' -and $args -notcontains 'fixture-commit') { throw 'Missing build commit' }
    $fixture.calls += $operation
    $global:LASTEXITCODE = [int]($operation -eq $fixture.failure -or
        ($operation -eq 'view' -and $fixture.failure -eq 'create'))
}
Set-Alias -Name gh -Value Invoke-TestGitHub -Scope Script

function Invoke-TestGit {
    $global:LASTEXITCODE = 0
    if ($args[0] -eq 'rev-parse') { return 'fixture-commit' }
    if ($args[0] -ne 'ls-remote') { throw 'Unexpected Git command' }
    if ($fixture.failure -eq 'tag') { return "other-commit refs/tags/v1.0.1" }
    if ($fixture.failure -ne 'create') {
        "tag-object refs/tags/v1.0.1"
        "fixture-commit refs/tags/v1.0.1^{}"
    }
}
Set-Alias -Name git -Value Invoke-TestGit -Scope Script

Push-Location
try {
    New-Item -ItemType Directory -Path $qa -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot '..\qa\release-and-publish.ps1') -Destination $publish
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot '..\qa\check-release-target.ps1') -Destination $qa
    @'
param($Version, $BuildDir, $Configuration, [switch]$FailOnSigningError)
if (!$FailOnSigningError -or $Version -eq '1.0.0') { exit 1 }
$dist = Join-Path $PSScriptRoot '..\dist'
New-Item -ItemType Directory -Path $dist -Force | Out-Null
foreach ($format in 'setup.exe','portable.exe','win64.zip') {
    Set-Content -LiteralPath "$dist\vdocable-$format" -Value $format
    Set-Content -LiteralPath "$dist\vdocable-$Version-$format" -Value $format
}
'@ | Set-Content -LiteralPath (Join-Path $qa 'build-release.ps1')

    foreach ($case in @(
        @{ failure = 'version'; calls = '';                error = 'Release version' },
        @{ failure = 'tag';    calls = '';                 error = 'Existing tag' },
        @{ failure = 'build';  calls = '';                 error = 'build-release.ps1 failed' },
        @{ failure = 'create'; calls = 'view,create';      error = 'Failed to create' },
        @{ failure = 'upload'; calls = 'view,upload';      error = 'Failed to upload' },
        @{ failure = 'edit';   calls = 'view,upload,edit'; error = 'Failed to update' },
        @{ failure = '';       calls = 'view,upload,edit'; error = '' }
    )) {
        $fixture = @{ calls = @(); failure = $case.failure }
        $version = if ($case.failure -eq 'build') { '1.0.0' } else { '1.0.1' }
        $projectVersion = if ($case.failure -eq 'version') { '9.0.0' } else { $version }
        Set-Content -LiteralPath "$qa\..\CMakeLists.txt" -Value "project(vdocable VERSION $projectVersion LANGUAGES CXX RC)"
        $message = ''
        try {
            & $publish -Version $version -SkipFastGate -Repo 'test/fixture'
        } catch {
            $message = $_.Exception.Message
        }
        if (($fixture.calls -join ',') -ne $case.calls -or
            !$message.StartsWith($case.error) -or (!$case.error -and $message)) {
            throw "Unexpected outcome for '$($case.failure)': $($fixture.calls) $message"
        }
    }

    # Repackage a small fixture with a signer that writes a unique marker on each call.
    # Re-signing an alias or selecting a stale EXE would change the resulting bytes.
    $native = Split-Path -Parent $qa
    $source = Join-Path $PSScriptRoot '..'
    $bin = Join-Path $native 'build-test\bin'
    New-Item -ItemType Directory -Path "$bin\platforms" -Force | Out-Null
    New-Item -ItemType Directory -Path "$native\resources" -Force | Out-Null
    Copy-Item -LiteralPath "$source\qa\build-release.ps1" -Destination $qa -Force
    Copy-Item -LiteralPath "$source\installer.nsi", "$source\portable-sfx-config.txt" -Destination $native
    Copy-Item -LiteralPath "$source\resources\vdocable.ico" -Destination "$native\resources"
    Set-Content -LiteralPath "$bin\vdocable.exe" -Value 'fixture'
    Set-Content -LiteralPath "$bin\platforms\qwindows.dll" -Value 'fixture'
    @'
param([string[]]$FilePaths, [switch]$FailOnError)
if (!$FailOnError -or !$FilePaths) { throw 'Missing signing inputs or error handling' }
foreach ($file in $FilePaths) {
    if (Test-Path "$PSScriptRoot\fail") { exit 1 }
    Add-Content -LiteralPath $file -Value ([guid]::NewGuid().ToString())
}
exit 0
'@ | Set-Content -LiteralPath "$qa\sign-artifacts.ps1"
    $parameters = @{
        BuildDir = 'build-test'
        Version = '1.0.2'
        FailOnSigningError = $true
        UsePackagedRuntime = $true
        SkipVirusTotal = $true
    }
    Set-Content -LiteralPath "$qa\fail" -Value 'fail'
    try {
        & "$qa\build-release.ps1" @parameters
        throw 'Failed signing was accepted'
    } catch {
        if ($_.Exception.Message -like 'Creating signed downloads requires*') {
            Write-Host 'Skipping packaging fixture because packaging tools are unavailable.'
            return
        }
        if ($_.Exception.Message -notlike 'Code signing failed*') { throw }
    }
    Remove-Item -LiteralPath "$qa\fail"
    & "$qa\build-release.ps1" @parameters
    foreach ($format in 'setup.exe','portable.exe','win64.zip') {
        cmake -E compare_files "$native\dist\vdocable-$format" "$native\dist\vdocable-1.0.2-$format"
        if ($LASTEXITCODE) { throw "Alias mismatch after signing $format" }
    }
} finally {
    Pop-Location
    Remove-Item -LiteralPath $root -Recurse -Force
}
