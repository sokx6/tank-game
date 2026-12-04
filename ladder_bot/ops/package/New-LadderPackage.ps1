# .SYNOPSIS
# Packages one C++ ladder bot source directory.
# .DESCRIPTION
# Validates submission.json, the declared source files, file count and archive size.
# The default source directory is ladder_bot/v36.
# .EXAMPLE
# pwsh -File .\ladder_bot\ops\package\New-LadderPackage.ps1 -SourceDirectory .\ladder_bot\v36
[CmdletBinding()]
param(
    [string]$SourceDirectory,
    [string]$OutputPath,
    [switch]$Force
)

$ErrorActionPreference = 'Stop'
$ladderRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$projectRoot = Split-Path -Parent $ladderRoot

if ([string]::IsNullOrWhiteSpace($SourceDirectory)) {
    $SourceDirectory = Join-Path $ladderRoot 'v36'
}
if (-not [IO.Path]::IsPathRooted($SourceDirectory)) {
    $SourceDirectory = Join-Path $projectRoot $SourceDirectory
}
$source = (Resolve-Path -LiteralPath $SourceDirectory).Path

if ([string]::IsNullOrWhiteSpace($OutputPath)) {
    $sourceName = Split-Path -Leaf $source
    $OutputPath = Join-Path (Join-Path $ladderRoot 'packages') "zcy-$sourceName.zip"
} elseif (-not [IO.Path]::IsPathRooted($OutputPath)) {
    $OutputPath = Join-Path $projectRoot $OutputPath
}
$output = [IO.Path]::GetFullPath($OutputPath)
$outputDirectory = Split-Path -Parent $output
New-Item -ItemType Directory -Force -Path $outputDirectory | Out-Null

$specPath = Join-Path $source 'submission.json'
if (-not (Test-Path -LiteralPath $specPath -PathType Leaf)) {
    throw "Source directory has no submission.json: $source"
}
$spec = Get-Content -LiteralPath $specPath -Raw | ConvertFrom-Json
if ($spec.runtime -ne 'cpp') {
    throw "Expected a C++ package, found runtime '$($spec.runtime)'."
}
if ([string]::IsNullOrWhiteSpace([string]$spec.entrypoint)) {
    throw 'submission.json must declare an entrypoint.'
}

$sourceFiles = @(Get-ChildItem -LiteralPath $source -File -Recurse | Where-Object {
    $_.Extension.ToLowerInvariant() -in @('.c', '.cc', '.cpp', '.h', '.hpp', '.json', '.txt', '.md', '.weights')
})
$relativeNames = @($sourceFiles | ForEach-Object {
    [IO.Path]::GetRelativePath($source, $_.FullName).Replace('\', '/')
})
if ($relativeNames -notcontains [string]$spec.entrypoint) {
    throw "Entrypoint '$($spec.entrypoint)' is missing from $source."
}
foreach ($requiredSource in @($spec.sources)) {
    if ($relativeNames -notcontains [string]$requiredSource) {
        throw "Declared source '$requiredSource' is missing from $source."
    }
}
if ($sourceFiles.Count -gt 128) {
    throw "Package contains $($sourceFiles.Count) files. The limit is 128."
}

$uncompressedBytes = [long](($sourceFiles | Measure-Object -Property Length -Sum).Sum)
if ($uncompressedBytes -gt 33554432) {
    throw "Uncompressed package size is $uncompressedBytes bytes. The limit is 32 MiB (33,554,432 bytes)."
}
if ((Test-Path -LiteralPath $output) -and -not $Force) {
    throw "Package already exists: $output. Use -Force to replace it."
}

Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$temporaryOutput = "$output.tmp-$([guid]::NewGuid().ToString('N'))"
try {
    $archive = [IO.Compression.ZipFile]::Open($temporaryOutput, [IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($file in $sourceFiles) {
            $entryName = [IO.Path]::GetRelativePath($source, $file.FullName).Replace('\', '/')
            $null = [IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                $archive,
                $file.FullName,
                $entryName,
                [IO.Compression.CompressionLevel]::Optimal
            )
        }
    } finally {
        $archive.Dispose()
    }

    $compressedBytes = (Get-Item -LiteralPath $temporaryOutput).Length
    if ($compressedBytes -gt 10000000) {
        throw "Compressed package size is $compressedBytes bytes. The limit is 10,000,000 bytes."
    }
    if ((Test-Path -LiteralPath $output) -and $Force) {
        Remove-Item -LiteralPath $output
    }
    Move-Item -LiteralPath $temporaryOutput -Destination $output
} catch {
    if (Test-Path -LiteralPath $temporaryOutput) {
        Remove-Item -LiteralPath $temporaryOutput
    }
    throw
}

Write-Host "Package: $output"
Write-Host ("Files: {0}, uncompressed: {1:N0} bytes, compressed: {2:N0} bytes" -f $sourceFiles.Count, $uncompressedBytes, (Get-Item -LiteralPath $output).Length)
