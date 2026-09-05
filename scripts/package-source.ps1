# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param([string]$Output='dist\OpenKenshiVR-source-0.1.0-dev-20260904-2.zip')
$ErrorActionPreference='Stop'
$projectRoot=[IO.Path]::GetFullPath((Split-Path -Parent $PSScriptRoot))
if(-not [IO.Path]::IsPathRooted($Output)) { $Output=Join-Path $projectRoot $Output }
$Output=[IO.Path]::GetFullPath($Output)
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Output) | Out-Null
if(Test-Path -LiteralPath $Output) { throw 'Output archive already exists; choose a new output name.' }
$roots=@('CMakeLists.txt','README.md','LICENSE','THIRD_PARTY.md','.gitignore','include','src','tests','scripts','tools','docs','licenses','config')
$allowed=@('.h','.hpp','.c','.cpp','.py','.ps1','.cmake','.md','.txt','.adoc','.json','.ini')
$files=New-Object 'System.Collections.Generic.List[System.IO.FileInfo]'
function Add-SourcePath([string]$Path) {
    $item=Get-Item -LiteralPath $Path -Force
    if($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Source package cannot follow a link: $Path" }
    if($item.PSIsContainer) {
        if($item.Name -eq '__pycache__') { return }
        foreach($child in Get-ChildItem -LiteralPath $Path -Force) { Add-SourcePath $child.FullName }
    } else {
        if($item.Name -notin @('CMakeLists.txt','LICENSE','.gitignore') -and $item.Extension -notin $allowed) { throw "Unexpected source-package file: $Path" }
        $files.Add($item)
    }
}
foreach($root in $roots) { Add-SourcePath (Join-Path $projectRoot $root) }
Add-Type -AssemblyName System.IO.Compression.FileSystem
$stream=[IO.File]::Open($Output,[IO.FileMode]::CreateNew)
$zip=New-Object IO.Compression.ZipArchive($stream,[IO.Compression.ZipArchiveMode]::Create)
$manifest=New-Object 'System.Collections.Generic.List[object]'
try {
    foreach($file in ($files | Sort-Object FullName)) {
        $relative=$file.FullName.Substring($projectRoot.Length+1).Replace('\','/')
        $bytes=[IO.File]::ReadAllBytes($file.FullName)
        $sha=[Security.Cryptography.SHA256]::Create()
        try { $hash=([BitConverter]::ToString($sha.ComputeHash($bytes))).Replace('-','').ToLowerInvariant() } finally { $sha.Dispose() }
        $entry=$zip.CreateEntry($relative,[IO.Compression.CompressionLevel]::Optimal)
        $destination=$entry.Open()
        try { $destination.Write($bytes,0,$bytes.Length) } finally { $destination.Dispose() }
        $manifest.Add([ordered]@{path=$relative;bytes=$bytes.Length;sha256=$hash})
    }
    $entry=$zip.CreateEntry('SOURCE-MANIFEST.json')
    $writer=New-Object IO.StreamWriter($entry.Open(),(New-Object Text.UTF8Encoding($false)))
    try { $writer.Write(([ordered]@{project='OpenKenshiVR';status='development prototype, not playable';createdUtc=[DateTime]::UtcNow.ToString('o');files=@($manifest.ToArray())} | ConvertTo-Json -Depth 5)) } finally { $writer.Dispose() }
} finally { $zip.Dispose();$stream.Dispose() }
Get-Item -LiteralPath $Output | Select-Object FullName,Length
Get-FileHash -LiteralPath $Output -Algorithm SHA256
