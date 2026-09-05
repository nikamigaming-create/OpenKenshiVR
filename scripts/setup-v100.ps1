# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param([string]$SevenZip = 'C:\Program Files\7-Zip\7z.exe',[string]$AmdIntrinsicHeader)
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
$deps = Join-Path $project '.deps'
$archive = Join-Path $deps 'downloads\VC-Compiler-KB2519277.exe'
$package = Join-Path $deps 'vc100-package'
$output = Join-Path $deps 'v100'
if (!(Test-Path -LiteralPath $archive)) {
    New-Item -ItemType Directory -Force (Split-Path $archive) | Out-Null
    Invoke-WebRequest 'https://download.microsoft.com/download/7/5/0/75040801-126c-4591-bce4-4cd1fd1499aa/VC-Compiler-KB2519277.exe' -OutFile $archive
}
if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne '46497A249DAC03F8A6D6B4F4A737546246752CA751AE16C34127A1D784232645') {
    throw 'Unexpected Microsoft compiler archive hash'
}
if ((Get-AuthenticodeSignature -LiteralPath $archive).Status -ne 'Valid') { throw 'Compiler signature did not validate' }
& $SevenZip x $archive "-o$package" -y -bso0
if ($LASTEXITCODE -ne 0) { throw 'Compiler package extraction failed' }
# Read the MSI tables without installing a product or changing system settings.
$installer = New-Object -ComObject WindowsInstaller.Installer
foreach ($arch in @('x86','amd64')) {
    $cabOutput = Join-Path $package "cab-$arch"
    & $SevenZip x (Join-Path $package "vc_std$arch.cab") "-o$cabOutput" -y -bso0
    if ($LASTEXITCODE -ne 0) { throw 'Compiler cabinet extraction failed' }
    $database = $installer.OpenDatabase((Join-Path $package "vc_std$arch.msi"),0)
    $directories = @{}
    $components = @{}
    $view = $database.OpenView('SELECT * FROM Directory')
    $view.Execute()
    while ($record = $view.Fetch()) { $directories[$record.StringData(1)] = @($record.StringData(2),$record.StringData(3)) }
    $view.Close()
    function Resolve-MsiDirectory([string]$id) {
        if ($id -eq 'TARGETDIR' -or !$id) { return $output }
        if (!$directories.ContainsKey($id)) { throw "Unknown MSI directory $id" }
        $entry = $directories[$id]
        $leaf = (($entry[1] -split ':')[0] -split '\|')[-1]
        $parent = Resolve-MsiDirectory $entry[0]
        if ($leaf -eq '.') { return $parent }
        return Join-Path $parent $leaf
    }
    $view = $database.OpenView('SELECT Component, Directory_ FROM Component')
    $view.Execute()
    while ($record = $view.Fetch()) { $components[$record.StringData(1)] = $record.StringData(2) }
    $view.Close()
    $view = $database.OpenView('SELECT File, Component_, FileName FROM File')
    $view.Execute()
    $count = 0
    while ($record = $view.Fetch()) {
        $source = Join-Path $cabOutput $record.StringData(1)
        if (!(Test-Path -LiteralPath $source -PathType Leaf)) { throw "Missing cabinet member $source" }
        $dir = Resolve-MsiDirectory $components[$record.StringData(2)]
        $name = ($record.StringData(3) -split '\|')[-1]
        $destination = [IO.Path]::GetFullPath((Join-Path $dir $name))
        if (!$destination.StartsWith($output + '\',[StringComparison]::OrdinalIgnoreCase)) { throw 'MSI path escapes extraction directory' }
        New-Item -ItemType Directory -Force $dir | Out-Null
        Copy-Item -LiteralPath $source -Destination $destination -Force
        $count++
    }
    $view.Close()
    Write-Output "Extracted $count $arch compiler files locally"
}
$vc = Join-Path $output 'Program Files\Microsoft Visual Studio 10.0\VC'
if(!(Test-Path -LiteralPath (Join-Path $vc 'include\ammintrin.h'))) {
    if(!$AmdIntrinsicHeader) {
        foreach($candidate in @('C:\Program Files (x86)\Microsoft Visual Studio 10.0\VC\include\ammintrin.h','C:\Program Files (x86)\Microsoft Visual Studio 11.0\VC\include\ammintrin.h')) {
            if(Test-Path -LiteralPath $candidate) { $AmdIntrinsicHeader=$candidate;break }
        }
    }
    if(!$AmdIntrinsicHeader) { throw 'The compiler update omits ammintrin.h. Supply -AmdIntrinsicHeader from a locally installed VS2010/VS2012 toolchain.' }
    $header=(Resolve-Path -LiteralPath $AmdIntrinsicHeader).Path
    if([IO.Path]::GetFileName($header) -ne 'ammintrin.h') { throw 'Expected the compiler ammintrin.h header' }
    $supplement=Join-Path $deps 'v100-header-supplement'
    New-Item -ItemType Directory -Force $supplement | Out-Null
    Copy-Item -LiteralPath $header -Destination (Join-Path $supplement 'ammintrin.h') -Force
    "Local Microsoft compiler header from $header. Build dependency only; not redistributed." | Set-Content -LiteralPath (Join-Path $supplement 'provenance.txt')
}
Write-Output "VC100_ROOT=$vc"
