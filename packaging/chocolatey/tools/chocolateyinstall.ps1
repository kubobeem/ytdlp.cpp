$ErrorActionPreference = 'Stop'

# The release zip is flat (ytdlp-cpp.exe + DLLs side by side), so
# unzip everything into the tools dir and let Chocolatey shim the
# exe; the DLLs must stay next to it.
$toolsDir = Split-Path -Parent $MyInvocation.MyCommand.Definition
$packageArgs = @{
  packageName    = 'ytdlp-cpp'
  unzipLocation  = $toolsDir
  url64bit       = 'https://github.com/kubobeem/ytdlp.cpp/releases/download/v0.1.4/ytdlp-cpp-v0.1.4-windows-x86_64.zip'
  checksum64     = '1f3c2dc22890aec142026e594538a1eb3502eb1de390ed61fe059fdc9c04efe1'
  checksumType64 = 'sha256'
}
Install-ChocolateyZipPackage @packageArgs
