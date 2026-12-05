# OkayLink against Microsoft's link.exe (docs/platform/okaylink.md, "Compatibility tests"). Runs on a Windows machine
# with Visual Studio (GitHub's windows-latest): the CI job "OkayLink vs link.exe (not required)" in ci.yml.
#   1. builds okay-link and okay-pedump with cl.exe;
#   2. compiles each test program in this folder with cl.exe;
#   3. links it twice, with link.exe and with okay-link, the same objects and libraries;
#   4. runs both programs and compares stdout, stderr and the exit code;
#   5. compares the images' facts with okay-pedump --compare (imports, exports, TLS, exception table, ...) and checks
#      both images' layout with okay-pedump --check (the rules Windows' loader enforces), before running them.
# Prints one line per test and a summary; exits 1 when any test differs. Usage (from anywhere):
#   pwsh -File tools/okayms/linkcompat/run_linkexe_compat.ps1 [-Work <folder>]
param([string]$Work = "")

$ErrorActionPreference = "Stop"
$here = $PSScriptRoot
$okayms = (Resolve-Path (Join-Path $here "..")).Path
if ($Work -eq "") { $Work = Join-Path (Resolve-Path (Join-Path $okayms "..\..")).Path "build-okaylink-compat" }
New-Item -ItemType Directory -Force -Path $Work | Out-Null

# The MSVC environment (cl, link, lib and the LIB/INCLUDE paths) from vcvars64.bat, copied into this process.
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath
    $lines = cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set"
    foreach ($line in $lines) {
        if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2]) }
    }
}

function Invoke-Checked([string]$what, [scriptblock]$block) {
    & $block
    if ($LASTEXITCODE -ne 0) { throw "$what failed (exit $LASTEXITCODE)" }
}

# 1. okay-link and okay-pedump, built with cl.exe. Both get every library source (okay-pedump reads resources with
#    link_rsrc.cpp), as build.sh links them.
$tools = Join-Path $Work "tools"
New-Item -ItemType Directory -Force -Path $tools | Out-Null
$sources = @("coff", "archive", "link", "link_amd64", "implib", "link_gnu", "link_delay", "link_rsrc") | ForEach-Object { Join-Path $okayms "src\$_.cpp" }
Push-Location $tools
try {
    Invoke-Checked "building okay-link" { cl.exe /nologo /std:c++17 /EHsc /O2 /W3 /I (Join-Path $okayms "include") (Join-Path $okayms "cmd\okay-link.cpp") $sources /Fe:okay-link.exe }
    Invoke-Checked "building okay-pedump" { cl.exe /nologo /std:c++17 /EHsc /O2 /W3 /I (Join-Path $okayms "include") (Join-Path $okayms "cmd\okay-pedump.cpp") $sources /Fe:okay-pedump.exe }
} finally { Pop-Location }
$okaylink = Join-Path $tools "okay-link.exe"
$pedump = Join-Path $tools "okay-pedump.exe"

$results = New-Object System.Collections.Generic.List[string]
$failed = 0

# Runs an EXE in its folder; returns @{ code; out; err }.
function Invoke-Program([string]$exe) {
    $dir = Split-Path $exe
    $out = Join-Path $dir "stdout.txt"
    $err = Join-Path $dir "stderr.txt"
    $p = Start-Process -FilePath $exe -WorkingDirectory $dir -NoNewWindow -Wait -PassThru `
        -RedirectStandardOutput $out -RedirectStandardError $err
    return @{ code = $p.ExitCode; out = (Get-Content -Raw $out); err = (Get-Content -Raw $err) }
}

# okay-pedump --check: the header and section layout rules Windows' loader enforces ("PE Format", "Section Table").
# Run on both images (link.exe's must pass too, which checks the checker); prints every problem.
function Test-Layout([string]$label, [string]$image) {
    $lines = & $pedump --check $image
    $ok = ($LASTEXITCODE -eq 0)
    if (-not $ok) { $lines | ForEach-Object { Write-Host "  $label layout: $_" } }
    return $ok
}

function Compare-Runs([string]$name, [string]$refExe, [string]$ourExe) {
    # The images' facts and layout first, so they are printed even when a program does not start.
    $facts = & $pedump --compare $refExe $ourExe
    $factsOk = ($LASTEXITCODE -eq 0)
    $facts | ForEach-Object { Write-Host "  $_" }
    $refLayout = Test-Layout "link.exe" $refExe
    $ourLayout = Test-Layout "okay-link" $ourExe
    $layoutOk = $refLayout -and $ourLayout
    $a = Invoke-Program $refExe
    $b = Invoke-Program $ourExe
    $same = ($a.code -eq $b.code) -and ($a.out -eq $b.out) -and ($a.err -eq $b.err)
    Write-Host "  link.exe: exit $($a.code); okay-link: exit $($b.code); output $(if ($same) { 'same' } else { 'DIFFERENT' })"
    if (-not $same) {
        Write-Host "  --- link.exe stdout ---`n$($a.out)`n  --- okay-link stdout ---`n$($b.out)"
        Write-Host "  --- link.exe stderr ---`n$($a.err)`n  --- okay-link stderr ---`n$($b.err)"
    }
    return ($same -and $factsOk -and $layoutOk)
}

# One test: compile $sources with cl /c, link with link.exe and okay-link, run and compare.
function Test-Program([string]$name, [string[]]$sourceFiles, [string[]]$libs = @(), [string]$subsystem = "CONSOLE") {
    Write-Host "== $name =="
    $dir = Join-Path $Work $name
    Remove-Item -Recurse -Force -ErrorAction SilentlyContinue $dir
    New-Item -ItemType Directory -Force -Path "$dir\ref", "$dir\our" | Out-Null
    $objs = @()
    foreach ($s in $sourceFiles) {
        $obj = Join-Path $dir ([IO.Path]::GetFileNameWithoutExtension($s) + ".obj")
        Invoke-Checked "cl $s" { cl.exe /nologo /c /EHsc /O2 /MT (Join-Path $here $s) /Fo:$obj }
        $objs += $obj
    }
    $ok = $true
    & link.exe /nologo /SUBSYSTEM:$subsystem "/OUT:$dir\ref\$name.exe" $objs $libs
    if ($LASTEXITCODE -ne 0) { Write-Host "  link.exe failed"; $ok = $false }
    & $okaylink /SUBSYSTEM:$subsystem "/OUT:$dir\our\$name.exe" $objs $libs
    if ($LASTEXITCODE -ne 0) { Write-Host "  okay-link failed"; $ok = $false }
    if ($ok) { $ok = Compare-Runs $name "$dir\ref\$name.exe" "$dir\our\$name.exe" }
    return $ok
}

function Add-Result([string]$name, [bool]$ok) {
    $script:results.Add("$(if ($ok) { 'PASS' } else { 'FAIL' }) $name")
    if (-not $ok) { $script:failed++ }
}

function Try-Test([string]$name, [scriptblock]$block) {
    try { $ok = & $block } catch { Write-Host "  error: $_"; $ok = $false }
    Add-Result $name ([bool]($ok | Select-Object -Last 1))
}

Try-Test "plain_c" { Test-Program "plain_c" @("plain.c") }
Try-Test "cxx_exceptions" { Test-Program "cxx_exceptions" @("eh.cpp") }
Try-Test "thread_local" { Test-Program "thread_local" @("tls.cpp") }
Try-Test "static_ctors" { Test-Program "static_ctors" @("ctors_a.cpp", "ctors_b.cpp") }
Try-Test "sdk_imports" { Test-Program "sdk_imports" @("sdk.c") @("kernel32.lib", "user32.lib") }

# A static library made by lib.exe from two objects (only the one that is used is linked).
Try-Test "static_library" {
    Write-Host "== static_library =="
    $dir = Join-Path $Work "static_library"
    Remove-Item -Recurse -Force -ErrorAction SilentlyContinue $dir
    New-Item -ItemType Directory -Force -Path "$dir\ref", "$dir\our" | Out-Null
    foreach ($s in @("lib_a.c", "lib_b.c", "lib_main.c")) {
        Invoke-Checked "cl $s" { cl.exe /nologo /c /O2 /MT (Join-Path $here $s) "/Fo:$dir\$([IO.Path]::GetFileNameWithoutExtension($s)).obj" }
    }
    Invoke-Checked "lib.exe" { lib.exe /nologo "/OUT:$dir\sq.lib" "$dir\lib_a.obj" "$dir\lib_b.obj" }
    Invoke-Checked "link.exe" { link.exe /nologo "/OUT:$dir\ref\lib.exe" "$dir\lib_main.obj" "$dir\sq.lib" }
    Invoke-Checked "okay-link" { & $okaylink /VERBOSE "/OUT:$dir\our\lib.exe" "$dir\lib_main.obj" "$dir\sq.lib" | Out-File "$dir\verbose.txt" }
    if (Select-String -Quiet -Path "$dir\verbose.txt" -Pattern "lib_b.obj") { Write-Host "  okay-link pulled lib_b.obj, which nothing uses"; return $false }
    Compare-Runs "static_library" "$dir\ref\lib.exe" "$dir\our\lib.exe"
}

# A DLL (exports from __declspec(dllexport) in .drectve, from a .def file and from /EXPORT) and an EXE that imports
# from it; each linker links both, with its own import library.
Try-Test "dll" {
    Write-Host "== dll =="
    $dir = Join-Path $Work "dll"
    Remove-Item -Recurse -Force -ErrorAction SilentlyContinue $dir
    New-Item -ItemType Directory -Force -Path "$dir\ref", "$dir\our" | Out-Null
    Invoke-Checked "cl dll_lib.c" { cl.exe /nologo /c /O2 /MT (Join-Path $here "dll_lib.c") "/Fo:$dir\dll_lib.obj" }
    Invoke-Checked "cl dll_main.c" { cl.exe /nologo /c /O2 /MT (Join-Path $here "dll_main.c") "/Fo:$dir\dll_main.obj" }
    $def = Join-Path $here "dll_lib.def"
    Invoke-Checked "link.exe /DLL" { link.exe /nologo /DLL "/DEF:$def" "/OUT:$dir\ref\okdll.dll" "/IMPLIB:$dir\ref\okdll.lib" "$dir\dll_lib.obj" }
    Invoke-Checked "link.exe exe" { link.exe /nologo "/OUT:$dir\ref\main.exe" "$dir\dll_main.obj" "$dir\ref\okdll.lib" }
    Invoke-Checked "okay-link /DLL" { & $okaylink /DLL "/DEF:$def" "/OUT:$dir\our\okdll.dll" "/IMPLIB:$dir\our\okdll.lib" "$dir\dll_lib.obj" }
    Invoke-Checked "okay-link exe" { & $okaylink "/OUT:$dir\our\main.exe" "$dir\dll_main.obj" "$dir\our\okdll.lib" }
    $dllFacts = & $pedump --compare "$dir\ref\okdll.dll" "$dir\our\okdll.dll"
    $dllOk = ($LASTEXITCODE -eq 0)
    $dllFacts | ForEach-Object { Write-Host "  dll: $_" }
    $refDllLayout = Test-Layout "link.exe dll" "$dir\ref\okdll.dll"
    $ourDllLayout = Test-Layout "okay-link dll" "$dir\our\okdll.dll"
    $dllOk = $dllOk -and $refDllLayout -and $ourDllLayout
    $exeOk = Compare-Runs "dll" "$dir\ref\main.exe" "$dir\our\main.exe"
    return ($dllOk -and $exeOk)
}

Write-Host ""
Write-Host "OkayLink vs link.exe:"
$results | ForEach-Object { Write-Host "  $_" }
Write-Host "$($results.Count - $failed) of $($results.Count) tests agree"
if ($failed -gt 0) { exit 1 }
exit 0
