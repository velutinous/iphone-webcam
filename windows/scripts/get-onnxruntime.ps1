<#
.SYNOPSIS
  Downloads ONNX Runtime (MIT, by Microsoft), which finds the people in a webcam's picture.
  The version and its checksum are fixed here. A copy that's already there is used again.
.EXAMPLE
  .\windows\scripts\get-onnxruntime.ps1 -Arch arm64 -Destination windows\build\onnxruntime\arm64
#>
param(
    [Parameter(Mandatory)][ValidateSet('x64', 'arm64')][string]$Arch,
    [Parameter(Mandatory)][string]$Destination
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue' # drawing the progress makes the download many times slower
$version = '1.32.0'
$checksums = @{
    arm64 = '5eacf4eb3bee0cc99e280ddef563c90c561de61b1e08809fe648922326e3ce50'
    x64   = 'aaa1d04fcf86bd31e84b90bc0cbde80e632bd0720dcc5d8ba05c4fe45c09d127'
}

$stamp = Join-Path $Destination 'version.txt'
$wanted = "$version $Arch $($checksums[$Arch])"
if ((Test-Path $stamp) -and (Get-Content $stamp -Raw).Trim() -eq $wanted) { return }

New-Item -ItemType Directory -Force $Destination | Out-Null
$name = "onnxruntime-win-$Arch-$version"
$zip = Join-Path $Destination "$name.zip"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
Invoke-WebRequest "https://github.com/microsoft/onnxruntime/releases/download/v$version/$name.zip" -OutFile $zip -UseBasicParsing
if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $checksums[$Arch]) {
    Remove-Item $zip
    throw "$name.zip doesn't have the expected checksum. It was deleted."
}

# Only what's needed to build and run; the rest is mostly debug information.
Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::OpenRead($zip)
try {
    foreach ($entry in $archive.Entries) {
        $keep = $entry.FullName -match '/include/.+\.h$' -or $entry.Name -in 'onnxruntime.dll', 'LICENSE', 'ThirdPartyNotices.txt'
        if ($keep) { [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, (Join-Path $Destination $entry.Name), $true) }
    }
}
finally { $archive.Dispose() }
Remove-Item $zip
foreach ($file in 'onnxruntime.dll', 'onnxruntime_c_api.h', 'LICENSE', 'ThirdPartyNotices.txt') {
    if (-not (Test-Path (Join-Path $Destination $file))) { throw "$file is missing from $name.zip." }
}
Set-Content $stamp $wanted -Encoding ASCII
