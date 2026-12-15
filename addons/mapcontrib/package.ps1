# Builds MapContrib.asi and packages dist\kerosene-mapcontrib-v1.1.0.zip with its SHA-256.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $root

$asset = 'kerosene-mapcontrib-v1.1.0.zip'
$addonId = 'io.github.atatotata.mapcontrib'

# `< nul` feeds EOF to build.bat's pause, so packaging never waits for a key.
& cmd.exe /c "build.bat < nul"
if ($LASTEXITCODE -ne 0) {
    Write-Error "build.bat failed with exit code $LASTEXITCODE"
    exit $LASTEXITCODE
}
if (-not (Test-Path 'build\MapContrib.asi')) {
    Write-Error 'build\MapContrib.asi was not produced'
    exit 1
}

$dist = Join-Path $root 'dist'
if (Test-Path $dist) { Remove-Item $dist -Recurse -Force }
New-Item -ItemType Directory -Force $dist | Out-Null

# Archive paths always use forward slashes so every unzip tool gets the same layout.
$entries = [ordered]@{
    'mods/MapContrib.asi'                       = 'build\MapContrib.asi'
    'README.md'                                 = 'README.md'
    'README.txt'                                = 'README.txt'
    'INSTALL.txt'                               = 'INSTALL.txt'
    'LICENSE'                                   = 'LICENSE'
    'THIRD-PARTY.md'                            = 'THIRD-PARTY.md'
    'SPEC-recovered.md'                         = 'SPEC-recovered.md'
}

$zip = Join-Path $dist $asset
Add-Type -AssemblyName System.IO.Compression
$stream = [System.IO.File]::Open($zip, [System.IO.FileMode]::Create)
try {
    $archive = New-Object System.IO.Compression.ZipArchive($stream, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($name in $entries.Keys) {
            $source = $entries[$name]
            if (-not (Test-Path $source)) { throw "Missing file for archive: $source" }
            $entry = $archive.CreateEntry($name, [System.IO.Compression.CompressionLevel]::Optimal)
            $entryStream = $entry.Open()
            try {
                $bytes = [System.IO.File]::ReadAllBytes((Resolve-Path $source))
                $entryStream.Write($bytes, 0, $bytes.Length)
            } finally {
                $entryStream.Dispose()
            }
        }
    } finally {
        $archive.Dispose()
    }
} finally {
    $stream.Dispose()
}

$hash = (Get-FileHash -Path $zip -Algorithm SHA256).Hash.ToLowerInvariant()
"$hash  $asset" | Set-Content -Path "$zip.sha256" -Encoding ASCII
$size = (Get-Item $zip).Length

Write-Host "Packaged $zip"
Write-Host "Size: $size bytes"
Write-Host "SHA-256: $hash"
exit 0
