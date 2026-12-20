#requires -Version 7.0
# 从最终 APK 读取所有共享库。Java 和 C++ 声明必须来自同一次构建。
$ErrorActionPreference = 'Stop'
function Invoke-AndroidTool([string]$Executable, [string[]]$Arguments) {
    $lines = & $Executable @Arguments 2>&1
    if ($LASTEXITCODE -ne 0) { throw "$Executable $($Arguments -join ' ') failed (exit $LASTEXITCODE). $($lines -join ' ')" }
    return $lines
}

if (!$env:ANDROID_HOME) { throw 'Set ANDROID_HOME to the Android SDK directory.' }
$tools = Join-Path $env:ANDROID_HOME 'build-tools\35.0.0'
$llvm = Join-Path $env:ANDROID_HOME 'ndk\27.3.13750724\toolchains\llvm\prebuilt\windows-x86_64\bin'
$declared = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'nakedui\src\main\java') -Filter '*.java' -Recurse | ForEach-Object {
    $source = Get-Content -Raw -LiteralPath $_.FullName
    $package = [regex]::Match($source, '(?m)^\s*package\s+([\w.]+)\s*;').Groups[1].Value
    $prefix = 'Java_' + $package.Replace('.','_') + '_' + $_.BaseName + '_'
    foreach ($match in [regex]::Matches($source, '(?m)^\s*private\s+static\s+native\s+[\w\[\]]+\s+(\w+)\s*\(')) {
        if (!$declared.Add($prefix + $match.Groups[1].Value)) { throw 'Overloaded JNI declarations need signature-aware verification.' }
    }
}
if (!$declared.Count) { throw 'No Java native declarations found.' }
$bridge = Get-Content -LiteralPath (Join-Path $PSScriptRoot '..\src\platform\android\bridge.cpp') -Raw
$callbacks = [regex]::Matches($bridge, 'GetStaticMethodID\(type,\s*"(\w+)",\s*"([^"]+)"\)')
if (!$callbacks.Count) { throw 'No Java callback signatures found in bridge.cpp.' }
$methodPattern = '(?m)^\s*#\d+\s+:\s+\(in Lorg/nakedui/(\w+);\)\s+' +
    "name\s+:\s+'(\w+)'\s+type\s+:\s+'([^']+)'\s+access\s+:\s+0x[0-9a-fA-F]+\s+\(([^)]+)\)"
$reference = @{}
foreach ($name in 'standalone','embedded') {
    $apk = Join-Path $PSScriptRoot "$name\build\outputs\apk\debug\$name-debug.apk"
    $info = (Invoke-AndroidTool "$tools\aapt.exe" @('dump','badging',$apk)) -join [Environment]::NewLine
    if (!$info.Contains("package: name='org.nakedui.$name'") -or !$info.Contains("sdkVersion:'26'") -or
        !$info.Contains("targetSdkVersion:'36'") -or !$info.Contains("launchable-activity: name='org.nakedui.$name.MainActivity'")) {
        throw "Unexpected manifest in $apk"
    }
    $signature = Invoke-AndroidTool "$tools\apksigner.bat" @('verify','--verbose',$apk)
    $alignment = Invoke-AndroidTool "$tools\zipalign.exe" @('-c','-P','16','-v','4',$apk)
    Write-Output "$name minSdk=26 targetSdk=36 signature=OK zipalign=OK"
    $zip = [IO.Compression.ZipFile]::OpenRead($apk)
    try {
        # Windows 版 dexdump 直接读压缩 APK 可能无法映射文件，逐个提取 DEX 校验。
        $packaged = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
        $hostMethods = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
        foreach ($dex in $zip.Entries | Where-Object FullName -Match '^classes\d*\.dex$') {
            $file = [IO.Path]::GetTempFileName()
            try {
                [IO.Compression.ZipFileExtensions]::ExtractToFile($dex, $file, $true)
                $listing = (Invoke-AndroidTool "$tools\dexdump.exe" @($file)) -join [Environment]::NewLine
                foreach ($method in [regex]::Matches($listing, $methodPattern)) {
                    $className = $method.Groups[1].Value
                    $methodName = $method.Groups[2].Value
                    $access = $method.Groups[4].Value
                    if ($access -match '\bNATIVE\b') {
                        if (!$packaged.Add("Java_org_nakedui_${className}_$methodName")) {
                            throw "Overloaded JNI method $className.$methodName"
                        }
                    }
                    if ($className -ceq 'NakedUIView' -and $access -match '\bSTATIC\b') {
                        [void]$hostMethods.Add($methodName + $method.Groups[3].Value)
                    }
                }
            } finally {
                if ((Get-Item -LiteralPath $file).LinkType) { throw 'Unexpected link at temporary DEX path.' }
                Remove-Item -LiteralPath $file
            }
        }
        if (!$packaged.SetEquals($declared)) { throw "Packaged native methods differ from Java sources in $apk" }
        foreach ($callback in $callbacks) {
            $signature = $callback.Groups[1].Value + $callback.Groups[2].Value
            if (!$hostMethods.Contains($signature)) { throw "Missing static callback $signature in $apk" }
        }
        Write-Output "  DEX native methods=$($packaged.Count) static callbacks=$($callbacks.Count)"
        $libraries = @($zip.Entries | Where-Object FullName -Match '^lib/.*\.so$')
        if ($libraries.Count -ne 2) { throw "Unexpected library count in $apk" }
        foreach ($abi in 'arm64-v8a','x86_64') {
            $entry = $zip.GetEntry("lib/$abi/libnakedui_demo.so")
            if (!$entry -or $entry.Length -ne $entry.CompressedLength) { throw "Missing or compressed library for $abi" }
            $file = [IO.Path]::GetTempFileName()
            try {
                [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $file, $true)
                $hash = (Get-FileHash -LiteralPath $file).Hash
                if ($reference.ContainsKey($abi) -and $reference[$abi] -ne $hash) { throw "Examples used different shared libraries for $abi" }
                $reference[$abi] = $hash
                $headers = Invoke-AndroidTool "$llvm\llvm-readelf.exe" @('-hlW',$file)
                $machine = if ($abi -eq 'arm64-v8a') { 'AArch64' } else { 'X86-64' }
                if (!($headers -match "Machine:\s+.*$machine")) { throw "Incorrect ELF machine for $abi" }
                $segments = @($headers | Where-Object { $_ -match '^\s*LOAD\s+' })
                if (!$segments.Count) { throw "No ELF LOAD segments for $abi" }
                $sizes = foreach ($segment in $segments) {
                    if ($segment -notmatch '\s(0x[\da-fA-F]+)\s*$') { throw "Cannot parse LOAD header $segment" }
                    $bytes = [Convert]::ToInt64($Matches[1],16)
                    if ($bytes -lt 16384 -or $bytes % 16384 -ne 0) { throw "Insufficient ELF alignment $segment" }
                    $bytes
                }
                $symbols = Invoke-AndroidTool "$llvm\llvm-nm.exe" @('-D','--defined-only',$file)
                $exports = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
                foreach ($symbol in $symbols) {
                    if ($symbol -match '\s(Java_org_nakedui_\w+)$') { [void]$exports.Add($Matches[1]) }
                }
                foreach ($method in $declared) {
                    if (!$exports.Contains($method)) { throw "Missing JNI export for $abi $method" }
                }
                if (!$exports.SetEquals($declared)) { throw "Stale JNI exports for $abi" }
                Write-Output "  $abi bytes=$($entry.Length) LOAD=$($sizes -join ',') JNI=$($exports.Count) SHA256=$hash"
            } finally {
                # GetTempFileName 原子创建的单个临时文件，不递归清理目录。
                if ((Get-Item -LiteralPath $file).LinkType) { throw 'Unexpected link at temporary library path.' }
                Remove-Item -LiteralPath $file
            }
        }
    } finally { $zip.Dispose() }
    Write-Output "PASS $name SHA256=$((Get-FileHash -LiteralPath $apk).Hash)"
}
