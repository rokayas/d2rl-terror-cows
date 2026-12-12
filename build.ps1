# Builds d2rl-terror-cows.dll and the offline test from src\ and tests\ with a MinGW-w64 GCC (w64devkit: unpack it
# anywhere and give its bin folder; on this PC it is C:\Tools\w64devkit\bin, which is the default).
#
#   build.ps1 [-Compiler "<...>\w64devkit\bin"] [-Test "<game image copy>"]
#
# The results are build\d2rl-terror-cows.dll and build\test_terror_cows.exe. The same sources and compiler give the
# same DLL, byte for byte. With -Test the offline test is run on that image copy (see tests\test_terror_cows.cpp).
param([string]$Compiler = 'C:\Tools\w64devkit\bin', [string]$Test = '')
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$gxx = Join-Path $Compiler 'g++.exe'; $windres = Join-Path $Compiler 'windres.exe'
foreach ($tool in $gxx, $windres) { if (-not (Test-Path -LiteralPath $tool)) { Write-Host "Not found: $tool" -ForegroundColor Yellow; exit 1 } }
$env:PATH = "$Compiler;$env:PATH"
New-Item -ItemType Directory -Force -Path (Join-Path $here 'build') | Out-Null
# Every path given to the tools is relative to this folder: windres does not cope with a space in an include path,
# and no path of this PC gets into the DLL.
$sdk = 'sdk/include'
$warn = @('-Wall', '-Wextra', '-Wno-cast-function-type', '-Wno-missing-field-initializers')
Push-Location $here
# The compilers' warnings go to stderr, which must not count as a failure here: only their exit codes decide.
$ErrorActionPreference = 'Continue'
try {
  & $windres -I $sdk 'src/terror-cows.rc' -O coff -o 'build/terror-cows.res.o'
  if ($LASTEXITCODE) { throw "windres failed ($LASTEXITCODE)" }
  & $gxx -std=c++20 -O2 @warn -DWIN32_LEAN_AND_MEAN -DNOMINMAX -ffunction-sections -fdata-sections -I $sdk `
    -shared -static -static-libgcc -static-libstdc++ '-Wl,--gc-sections' '-Wl,--exclude-all-symbols' '-Wl,--no-insert-timestamp' `
    -o 'build/d2rl-terror-cows.dll' 'src/terror-cows.cpp' 'build/terror-cows.res.o'
  if ($LASTEXITCODE) { throw "g++ failed on the plugin ($LASTEXITCODE)" }
  & $gxx -std=c++20 -O2 @warn -DTERROR_COWS_TEST -DWIN32_LEAN_AND_MEAN -DNOMINMAX -I $sdk -static '-Wl,--no-insert-timestamp' `
    -o 'build/test_terror_cows.exe' 'tests/test_terror_cows.cpp'
  if ($LASTEXITCODE) { throw "g++ failed on the test ($LASTEXITCODE)" }
} finally { Pop-Location }
$dll = Get-Item -LiteralPath (Join-Path $here 'build\d2rl-terror-cows.dll')
Write-Host ("Built {0} ({1:N0} bytes), SHA-256 {2}" -f $dll.FullName, $dll.Length, (Get-FileHash -LiteralPath $dll.FullName -Algorithm SHA256).Hash)
if ($Test) {
  & (Join-Path $here 'build\test_terror_cows.exe') $Test
  if ($LASTEXITCODE) { Write-Host "The offline test FAILED ($LASTEXITCODE)." -ForegroundColor Yellow; exit 1 }
}
