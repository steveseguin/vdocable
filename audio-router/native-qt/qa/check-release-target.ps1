param(
    [Parameter(Mandatory = $true)]
    [string]$Version,
    [string]$Remote = "origin"
)

$ErrorActionPreference = "Stop"
$project = Get-Content -LiteralPath (Join-Path $PSScriptRoot "..\CMakeLists.txt") -Raw
if ($project -notmatch 'project\(vdocable VERSION (\d+\.\d+\.\d+)\s') {
    throw "Cannot determine VDO Cable version."
}
if ($Version -cne $Matches[1]) {
    throw "Release version $Version differs from the application version $($Matches[1])."
}

$commit = git rev-parse --verify HEAD
if ($LASTEXITCODE -or !$commit) { throw "Cannot determine the build commit." }
$tag = "refs/tags/v$Version"
$records = @(git ls-remote --tags $Remote $tag "$tag^{}")
if ($LASTEXITCODE) { throw "Cannot verify the remote release tag." }
if ($records.Count) {
    # An annotated tag has both a tag object and a peeled commit record.
    $target = $records | Where-Object { $_.EndsWith("^{}") } | Select-Object -First 1
    if (!$target) { $target = $records[0] }
    if (($target -split "\s+")[0] -ne $commit) {
        throw "Existing tag v$Version points to a different commit."
    }
}
return $commit
