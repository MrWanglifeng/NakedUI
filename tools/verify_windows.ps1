# Run after configuring a Windows CMake build. Works on a single- or multi-config CI worker.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$BuildDir,
    [ValidateSet('Debug','Release','RelWithDebInfo','MinSizeRel')][string]$Config = 'Release',
    [ValidateSet('auto','desktop','required','deferred','asan')][string]$Suite = 'required',
    [ValidateRange(1,128)][int]$Parallel = 4,
    [string]$ReportDir
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$build = (Resolve-Path -LiteralPath $BuildDir).Path
$cache = Get-Content -LiteralPath (Join-Path $build 'CMakeCache.txt')
if (-not ($cache -match '^BUILD_TESTING:BOOL=(ON|TRUE|1)$')) { throw 'Configure with -DBUILD_TESTING=ON first.' }
$single = $cache | Where-Object { $_ -match '^CMAKE_BUILD_TYPE:\w+=.+' }
if ($single -and $single.Split('=')[-1] -ne $Config) { throw "Configuration mismatch: $single / $Config" }
if (-not $ReportDir) { $ReportDir = Join-Path $build "Testing/$Config-$Suite" }
$report = [IO.Directory]::CreateDirectory($ReportDir).FullName
$cmake = (Get-Command cmake -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
$ctest = (Get-Command ctest -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
$inventory = Join-Path $report 'inventory.json'
$results = Join-Path $report 'results.xml'
$buildLog = Join-Path $report 'build.log'
$testLog = Join-Path $report 'ctest.log'

# Refresh CMake first. Reading a stale CTestTestfile before Ninja regenerates would miss new tests.
& $cmake -S $root -B $build *> (Join-Path $report 'configure.log')
if ($LASTEXITCODE) { throw "CMake configure failed. See $report/configure.log" }
& $ctest --test-dir $build -C $Config --show-only=json-v1 | Set-Content -Encoding utf8 -LiteralPath $inventory
if ($LASTEXITCODE) { throw 'CTest inventory failed.' }
$all = @( (Get-Content -Raw -Encoding utf8 -LiteralPath $inventory | ConvertFrom-Json).tests )
$sources = @(Get-ChildItem -LiteralPath (Join-Path $root 'tests') -Filter '*_test.cpp' -File -Recurse |
    ForEach-Object BaseName)
if (!$all.Count -or !$sources.Count -or (Compare-Object $sources $all.name) -or
    ($all.name | Group-Object | Where-Object { $_.Count -ne 1 })) {
    throw "Empty, duplicate or incomplete test inventory. See $inventory"
}
$asanTests = @('table_view_test','table_model_test','table_query_test','table_snapshot_test','table_range_test',
               'table_merge_test','table_paste_test','table_editor_test','table_columns_test','popup_window_test',
               'dock_test','ribbon_test','graphics_scene_test',
               'command_test','undo_test','language_test','task_graph_test','tile_band_test',
               'widget_visual_test','treeview_test','doublespinbox_test','calendar_test','chart_test',
               'wizard_test','input_dialog_test','loading_spinner_test','list_view_test','property_grid_test',
               'splitter_test','ribbon_sync_test','commandgroup_test','table_clipboard_test')
$names = @(
    foreach ($test in $all) {
        $labels = @(($test.properties | Where-Object name -eq LABELS).value)
        if ($labels.Count -ne 1 -or $labels[0] -notin 'auto','desktop','deferred') {
            throw "Unclassified test $($test.name)"
        }
        if ($Suite -eq $labels[0] -or ($Suite -eq 'required' -and $labels[0] -ne 'deferred') -or
            ($Suite -eq 'asan' -and $test.name -in $asanTests)) { $test.name }
    }
)
if (!$names.Count -or ($Suite -eq 'asan' -and (Compare-Object $asanTests $names))) {
    throw "Empty or incomplete suite $Suite"
}
if ($Suite -eq 'asan' -and -not ($cache -match '(?i)^CMAKE_CXX_FLAGS.*=.*[-/]fsanitize=address')) {
    throw 'The sanitizer gate requires a build configured with -fsanitize=address or /fsanitize=address.'
}
Write-Host "Sources=$($sources.Count) registered=$($all.Count) selected=$($names.Count) $Suite $Config"
& $cmake --build $build --config $Config --parallel $Parallel --target @names *> $buildLog
if ($LASTEXITCODE) {
    Get-Content -LiteralPath $buildLog -Tail 12
    throw "Build failed. See $buildLog"
}
$pattern = '^(' + (($names | ForEach-Object { [regex]::Escape($_) }) -join '|') + ')$'
& $ctest --test-dir $build -C $Config -R $pattern --no-tests=error --parallel ([Math]::Min($Parallel, 5)) --output-on-failure --test-output-size-passed 524288 --test-output-size-failed 1048576 --output-junit $results *> $testLog
$status = $LASTEXITCODE
Get-Content -LiteralPath $testLog -Tail 10
if ($status) { throw "CTest returned $status. See $testLog" }
$summary = ([xml](Get-Content -LiteralPath $results -Encoding utf8 -Raw)).testsuite
if ($summary.tests -ne $names.Count -or [int]$summary.failures -or [int]$summary.skipped -or
    [int]$summary.disabled -or (Compare-Object $names @($summary.testcase | ForEach-Object name))) {
    throw "Failed, skipped or missing tests. See $results"
}
Write-Host "PASS $Suite $($summary.tests)/$($names.Count) $results"
