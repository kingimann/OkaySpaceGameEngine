# Windows: download the official Android SDK pieces and NDK from Google (dl.google.com) into a cache OUTSIDE the repository.
# The same pinned versions and checks as get_android_sdk.sh (written by us; owner decision 2026-11-30: the SDK and NDK are
# developer-installed build tools, nothing of them is committed or shipped). Each archive is checked against its size and
# the SHA-1 in Google's repository XML (repository2-3.xml); the Windows archives have no SHA-256 pinned yet (UNVERIFIED:
# this script has not been run on Windows).
#
# Licence: accepted only through the official sdkmanager prompt, or with OKAY_ANDROID_ACCEPT_SDK_LICENSE=yes (meaning the
# person running this read https://developer.android.com/studio/terms and agrees).
#
# Usage: powershell -ExecutionPolicy Bypass -File get_android_sdk.ps1 [cache-dir]   (default: %USERPROFILE%\android-sdk-cache)
param([string]$Cache = "", [switch]$AcceptLicense)   # -AcceptLicense = OKAY_ANDROID_ACCEPT_SDK_LICENSE=yes (the editor's "I accept")
$ErrorActionPreference = "Stop"
if (-not $Cache) { $Cache = if ($env:OKAY_ANDROID_SDK_CACHE) { $env:OKAY_ANDROID_SDK_CACHE } else { Join-Path $env:USERPROFILE "android-sdk-cache" } }
$Base = "https://dl.google.com/android/repository"
$Sdk = Join-Path $Cache "sdk"
$Dl = Join-Path $Cache "downloads"
New-Item -ItemType Directory -Force -Path $Sdk, $Dl | Out-Null

# name, archive, size, sha1 (Google's XML), install dir under the SDK
$Pkgs = @(
  @("cmdline-tools", "commandlinetools-win-16111833_latest.zip", 154957218, "57d04f2d75eb8e8fffc5000a987e5de4b5a63e9d", "cmdline-tools\latest"),
  @("ndk", "android-ndk-r27d-windows.zip", 781506724, "56607cbccd3642d4a1991f6bb3114a00f884f426", "ndk\27.3.13750724"),
  @("platform-tools", "platform-tools_r37.0.3-win.zip", 8188601, "7fea85bc18d0480bc81d3603952d666f49496e5a", "platform-tools"),
  @("build-tools", "build-tools_r34-windows.zip", 58253258, "62cfde1b6fcc3ad12a4d2ba1b537e752768bfd47", "build-tools\34.0.0"),
  @("platform", "platform-34-ext7_r03.zip", 63180081, "1f2e9478d6a7601425ceaa553311dc43191f103d", "platforms\android-34")
)

function Install-Pkg($p) {
  $file = $p[1]; $size = $p[2]; $sha1 = $p[3]; $dest = Join-Path $Sdk $p[4]
  if (Test-Path $dest) { return }
  $out = Join-Path $Dl $file
  if (-not (Test-Path $out)) {
    Write-Host "get_android_sdk: downloading $file ($([math]::Round($size / 1MB)) MB)"
    Invoke-WebRequest -Uri "$Base/$file" -OutFile "$out.part" -UseBasicParsing
    Move-Item -Force "$out.part" $out
  }
  if ((Get-Item $out).Length -ne $size) { Remove-Item $out; throw "get_android_sdk: $file has the wrong size" }
  if ((Get-FileHash -Algorithm SHA1 $out).Hash.ToLower() -ne $sha1) { Remove-Item $out; throw "get_android_sdk: $file SHA-1 mismatch" }
  $sha256 = (Get-FileHash -Algorithm SHA256 $out).Hash.ToLower()
  Add-Content (Join-Path $Cache "downloaded.txt") "$file sha1=$sha1 sha256=$sha256 size=$size"
  $tmp = Join-Path $Cache ("unpack." + [guid]::NewGuid().ToString("N"))
  Expand-Archive -Path $out -DestinationPath $tmp
  $top = Get-ChildItem $tmp -Directory | Select-Object -First 1
  New-Item -ItemType Directory -Force -Path (Split-Path $dest) | Out-Null
  Move-Item $top.FullName $dest
  Remove-Item -Recurse -Force $tmp
  if ($env:OKAY_ANDROID_KEEP_ZIPS -ne "1") { Remove-Item $out }
}

Install-Pkg $Pkgs[0]   # the command-line tools carry the official licence prompt
$lic = Join-Path $Sdk "licenses"
if (-not ((Test-Path (Join-Path $lic "android-sdk-license")) -or (Test-Path (Join-Path $lic "okay-accepted.txt")))) {
  if ($AcceptLicense -or $env:OKAY_ANDROID_ACCEPT_SDK_LICENSE -eq "yes") {
    New-Item -ItemType Directory -Force -Path $lic | Out-Null
    Set-Content (Join-Path $lic "okay-accepted.txt") "Accepted through OKAY_ANDROID_ACCEPT_SDK_LICENSE=yes on $(Get-Date -Format yyyy-MM-dd)"
  } else {
    & (Join-Path $Sdk "cmdline-tools\latest\bin\sdkmanager.bat") "--sdk_root=$Sdk" --licenses
    if (-not (Test-Path (Join-Path $lic "android-sdk-license"))) { throw "get_android_sdk: the Android SDK licence was not accepted" }
  }
}
for ($i = 1; $i -lt $Pkgs.Count; $i++) { Install-Pkg $Pkgs[$i] }
Write-Host "ANDROID_SDK_ROOT=$Sdk"
Write-Host "ANDROID_NDK=$(Join-Path $Sdk 'ndk\27.3.13750724')"
