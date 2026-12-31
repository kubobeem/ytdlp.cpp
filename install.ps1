# ytdlp.cpp installer for Windows
#
#   irm https://raw.githubusercontent.com/kubobeem/ytdlp.cpp/main/install.ps1 | iex
#
# Downloads the latest release zip, verifies it against the release
# SHA256SUMS, unpacks it into %LOCALAPPDATA%\ytdlp-cpp and adds that
# directory to the user PATH.
$ErrorActionPreference = 'Stop'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$repo = 'kubobeem/ytdlp.cpp'
$dest = Join-Path $env:LOCALAPPDATA 'ytdlp-cpp'

# Resolve the latest release tag from the redirect.
$resp = Invoke-WebRequest -Uri "https://github.com/$repo/releases/latest" -UseBasicParsing
if ($resp.BaseResponse.ResponseUri) {
    $tag = ($resp.BaseResponse.ResponseUri.AbsolutePath -split '/')[-1]
} else {
    # PowerShell 7: final URI lives on the request message.
    $tag = ($resp.BaseResponse.RequestMessage.RequestUri.AbsolutePath -split '/')[-1]
}
if (-not $tag) { throw 'could not determine the latest release' }
$asset = "ytdlp-cpp-$tag-windows-x86_64.zip"
$base = "https://github.com/$repo/releases/download/$tag"
Write-Host "Latest release: $tag"

$tmp = Join-Path ([IO.Path]::GetTempPath()) ("ytdlp-cpp-install-" + [IO.Path]::GetRandomFileName())
New-Item -ItemType Directory -Path $tmp | Out-Null
try {
    Invoke-WebRequest -Uri "$base/$asset" -OutFile (Join-Path $tmp $asset) -UseBasicParsing
    Invoke-WebRequest -Uri "$base/SHA256SUMS" -OutFile (Join-Path $tmp 'SHA256SUMS') -UseBasicParsing

    $expected = $null
    foreach ($line in Get-Content (Join-Path $tmp 'SHA256SUMS')) {
        $parts = $line -split '\s+'
        if ($parts.Count -ge 2 -and $parts[1] -eq $asset) { $expected = $parts[0] }
    }
    if (-not $expected) { throw "$asset is not listed in SHA256SUMS" }
    $actual = (Get-FileHash (Join-Path $tmp $asset) -Algorithm SHA256).Hash.ToLower()
    if ($actual -ne $expected.ToLower()) {
        throw "sha256 mismatch for $asset (expected $expected, got $actual)"
    }
    Write-Host 'sha256 verified.'

    New-Item -ItemType Directory -Force -Path $dest | Out-Null
    Expand-Archive -Path (Join-Path $tmp $asset) -DestinationPath $dest -Force
} finally {
    Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
}

$exe = Join-Path $dest 'ytdlp-cpp.exe'
if (-not (Test-Path $exe)) { throw "install failed: $exe not found after unpacking" }
Write-Host "Installed: $exe"
& $exe --version

$userPath = [Environment]::GetEnvironmentVariable('Path', 'User')
if (($userPath -split ';') -notcontains $dest) {
    $newPath = if ($userPath) { "$userPath;$dest" } else { $dest }
    [Environment]::SetEnvironmentVariable('Path', $newPath, 'User')
    Write-Host "Added $dest to your user PATH (open a new terminal to use it)."
}
if (-not (Get-Command ffmpeg -ErrorAction SilentlyContinue)) {
    Write-Host 'Note: ffmpeg not found. Merging separate audio/video formats needs it.'
}
