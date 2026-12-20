# 一键构建（Ninja + MinGW）。参数透传给 cmake --build，例如 .\build.ps1 --clean-first
$ErrorActionPreference = 'Stop'
$env:PATH = "D:\CppToolchain\mingw64_V16.1.0\bin;D:\CppToolchain\Ninja_V1.13.2;D:\CppToolchain\CMake_V4.5.1\bin;" + $env:PATH
$src = $PSScriptRoot
$bld = Join-Path $PSScriptRoot "build"
if (-not (Test-Path "$bld\build.ninja")) {
    cmake -S $src -B $bld -G Ninja -DCMAKE_BUILD_TYPE=Release
}
cmake --build $bld @args
exit $LASTEXITCODE