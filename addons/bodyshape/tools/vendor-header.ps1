# Re-vendors include\kerosene_addon.h from a Kerosene or fork checkout and rewrites include\VENDORED.md.
# Usage:
#   .\tools\vendor-header.ps1 -From '<path to Kerosene repo>' `
#       -Repo 'https://github.com/atatotata/Kerosene' -Branch 'integrate/kerosene-0.15.0' -Commit '<40-hex sha>'
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$From,
    [Parameter(Mandatory = $true)][string]$Repo,
    [Parameter(Mandatory = $true)][string]$Branch,
    [Parameter(Mandatory = $true)][string]$Commit
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$src = Join-Path $From 'include\kerosene_addon.h'
$dst = Join-Path $root 'include\kerosene_addon.h'
if (-not (Test-Path -LiteralPath $src)) { throw "header not found: $src" }

# Commit the header to LF before copying, so a CRLF working tree does not end up with CRLF here.
Push-Location -LiteralPath $From
try {
    $text = (& git show "${Commit}:include/kerosene_addon.h" | Out-String)
    if ($LASTEXITCODE -ne 0) { throw "git show ${Commit}:include/kerosene_addon.h failed" }
} finally {
    Pop-Location
}
$text = $text -replace "`r`n", "`n"
[System.IO.File]::WriteAllText($dst, $text, (New-Object System.Text.UTF8Encoding($false)))

$header = Get-Content -Raw -LiteralPath $dst
if ($header -notmatch 'KEROSENE_ADDON_ABI_MAJOR\s+(\d+)u') { throw 'ABI major not found in header' }
$abiMajor = $Matches[1]
if ($header -notmatch 'KEROSENE_ADDON_ABI_MINOR\s+(\d+)u') { throw 'ABI minor not found in header' }
$abiMinor = $Matches[1]
$hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $dst).Hash
$short = $Commit.Substring(0, 7)
$today = Get-Date -Format 'yyyy-MM-dd'

$vendored = @"
# Vendored header

``kerosene_addon.h`` is copied unchanged from ``$From``:

- **Source repo:** $Repo
- **Branch:** ``$Branch``
- **Commit:** ``$Commit`` (``$short``)
- **Vendored:** $today
- **Addon ABI:** $abiMajor.$abiMinor
- **SHA-256 of the vendored file (LF line endings, as committed):** ``$hash``

Do not edit the header by hand; re-vendor it with ``tools/vendor-header.ps1``.
"@
Set-Content -LiteralPath (Join-Path $root 'include\VENDORED.md') -Value $vendored -Encoding utf8
Write-Host "vendored kerosene_addon.h ABI $abiMajor.$abiMinor ($hash)"
