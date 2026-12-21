# Run from any directory, e.g. .\build.ps1 -BuildDir 'build test' -Config Debug --target table_view_test
# Set up the compiler environment first (e.g. VS Developer PowerShell).
$ErrorActionPreference = 'Stop'
# Parse only our leading options. PowerShell's named parameter binder would eat
# CMake's "--" separator and interpret native build switches as parameters.
$BuildDir = Join-Path $PSScriptRoot 'build'
$Config = $Toolchain = $Generator = $null
$ConfigureArgs = @()
$i = 0
while ($i -lt $args.Count -and $args[$i] -in '-BuildDir','-Config','-Toolchain','-Generator','-ConfigureArgs') {
    $name = $args[$i++]
    if ($i -ge $args.Count -or !$args[$i]) { throw "Missing value for $name" }
    $value = $args[$i++]
    switch ($name) {
        '-BuildDir'      { $BuildDir = $value }
        '-Config'        { $Config = $value }
        '-Toolchain'     { $Toolchain = $value }
        '-Generator'     { $Generator = $value }
        '-ConfigureArgs' { $ConfigureArgs += $value }
    }
}
$BuildArgs = @()
if ($i -lt $args.Count) { $BuildArgs = $args[$i..($args.Count - 1)] }
if ($Config -and $Config -notin 'Debug','Release','RelWithDebInfo','MinSizeRel') {
    throw "Unsupported configuration: $Config"
}
$cmake = Get-Command cmake -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if (!$cmake) { throw 'cmake was not found on PATH. Install CMake 3.20 or newer.' }
$BuildDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($BuildDir)
$cache = Join-Path $BuildDir 'CMakeCache.txt'
$configure = @('-S', $PSScriptRoot, '-B', $BuildDir)
if ('--fresh' -in $ConfigureArgs -or !(Test-Path -LiteralPath $cache)) {
    if (!$Generator -and !$env:CMAKE_GENERATOR) { $Generator = 'Ninja' }
    if (!$Config) { $Config = 'Release' }
}
if ($Generator) { $configure += @('-G', $Generator) }
if ($Config) { $configure += "-DCMAKE_BUILD_TYPE=$Config" }
if ($Toolchain) {
    $file = (Get-Item -LiteralPath $Toolchain -ErrorAction Stop).FullName
    $configure += "-DCMAKE_TOOLCHAIN_FILE=$file"
}
# Reconfigure even on incremental builds so options and a changed source tree take effect.
& $cmake.Source @configure @ConfigureArgs
if ($LASTEXITCODE -ne 0) {
    [Console]::Error.WriteLine("CMake configure failed ($LASTEXITCODE).")
    exit $LASTEXITCODE
}
$build = @('--build', $BuildDir)
if ($Config) { $build += @('--config', $Config) }
& $cmake.Source @build @BuildArgs
if ($LASTEXITCODE -ne 0) { [Console]::Error.WriteLine("CMake build failed ($LASTEXITCODE).") }
exit $LASTEXITCODE
