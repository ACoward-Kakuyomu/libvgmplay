# SPDX-License-Identifier: MIT
param([Parameter(Mandatory)][string]$Build, [switch]$Tests)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$buildPath = (Resolve-Path $Build).Path
$work = (New-Item -Type Directory "$buildPath/verify-$([guid]::NewGuid().ToString('N').Substring(0,8))").FullName
if ($Tests) {
    ctest --test-dir $buildPath --no-tests=error --output-on-failure --output-junit "$work/result.xml"
    [xml]$report = Get-Content "$work/result.xml" -Raw
    if ($report.testsuite.tests -ne 54 -or $report.testsuite.skipped -ne 0 -or $report.SelectNodes('//skipped').Count) {
        throw 'Expected 54 mandatory Player and Plugin tests'
    }
    foreach ($case in 'PsfSingleSongTagsAndPlaylist','PsfRatesSeekAndControls','PsfFileLevelIsSignedAndAppliedOnce') {
        if ($report.testsuite.testcase.name -cnotcontains "PlayerApi.$case") {
            throw "Missing mandatory PlayerApi.$case"
        }
    }
}
cmake --install $buildPath --prefix "$work/staging"
$prefix = "$work/runtime"
Move-Item -LiteralPath "$work/staging" -Destination $prefix
$ext = if ($IsWindows) { '.exe' } else { '' }
$cli = "$prefix/bin/vgmplay$ext"
$static = "$prefix/bin/vgmplay-static$ext"
Push-Location $work
try {
    foreach ($archive in Get-ChildItem "$prefix/lib" -File | Where-Object Extension -in '.lib','.a') {
        $names = if ($IsWindows) { lib /nologo /list $archive.FullName } else { ar t $archive.FullName }
        if (!$names -or ($names | Where-Object { $_ -match '^([a-z]:|[/\\])' })) { throw 'Non-relative member' }
        $content = [Text.Encoding]::Latin1.GetString([IO.File]::ReadAllBytes($archive.FullName))
        foreach ($path in $buildPath, (Split-Path $PSScriptRoot)) {
            if ($content.Contains($path) -or $content.Contains($path.Replace('\','/'))) { throw "Build path in $archive" }
        }
    }
    $modules = @{}
    foreach ($example in 'level','table','guide') {
        cmake -S "$prefix/share/libvgmplay/examples/$example" -B $example -G Ninja "-DCMAKE_PREFIX_PATH=$prefix" -DCMAKE_BUILD_TYPE=Release
        cmake --build $example
        if ($example -in 'level','table') {
            $module = @(Get-ChildItem $example -File | Where-Object Name -Match "^(lib)?vgm_$example\.(so|dll|dylib)$")
            if ($module.Count -ne 1) { throw 'Expected one example module' }
            $modules[$example] = $module[0].FullName
            $ids = (& $cli plugin inspect $module[0].FullName --json | ConvertFrom-Json).cores.id
            if ("example.$example" -notin @($ids)) { throw "Module inspection failed: $example" }
        }
    }
    & "./guide/guide$ext" tone demo.vgm
    $monitor = & "./guide/guide$ext" monitor demo.vgm
    if ("$monitor" -cnotmatch 'voice peak 0 bus 0 = (0\.[0-9]*[1-9]|[1-9])') { throw "No tone peak: $monitor" }
    if ("$monitor" -cnotmatch 'C4 \(MIDI 60, [^)]* cents\)') { throw "Incorrect demo pitch: $monitor" }
    $demo = & $cli info demo.vgm --json | ConvertFrom-Json
    if (!$demo.ticks) { throw 'Missing demo duration' }
    & "./guide/guide$ext" transport demo.vgm
    $sega = & $cli cores --chip SEGAPCM --json | ConvertFrom-Json
    if (!$sega.cores) { throw 'Missing SegaPCM' }
    & "./guide/guide$ext" wav demo.vgm demo.wav --loops 1
    if ((Get-Item demo.wav).Length -ne 768058) { throw 'Truncated guide WAV' }
    $data = [byte[]]::new(72)
    [Text.Encoding]::ASCII.GetBytes('Vgm ').CopyTo($data,0)
    foreach ($pair in @(@(4,68),@(8,0x151),@(12,3579545),@(24,735),@(40,0x100009),@(52,12))) {
        [BitConverter]::GetBytes([int]$pair[1]).CopyTo($data,$pair[0])
    }
    ([byte[]](0x50,0x85,0x50,0x14,0x50,0x90,0x62,0x66)).CopyTo($data,64)
    [IO.File]::WriteAllBytes("$work/tone.vgm",$data)
    foreach ($example in 'level','table') {
        & $cli render tone.vgm -o "$example.wav" --plugin $modules[$example] --core "sn76489:0=example.$example" --format f32
        if ((Get-Item "$example.wav").Length -ne 6458) { throw "Incorrect plugin render length: $example" }
    }
    $data[64] = 0x32 # Two-byte reserved command in VGM 1.51.
    [IO.File]::WriteAllBytes("$work/reserved.vgm",$data)
    foreach ($app in $cli,$static) {
        $info = & $app info reserved.vgm --json
        $null = $info | ConvertFrom-Json
        if ("$info" -notmatch 'skipped reserved') { throw 'Missing default compatibility warning' }
        $PSNativeCommandUseErrorActionPreference = $false
        $strict = & $app info reserved.vgm --strict --json
        $null = $strict | ConvertFrom-Json
        if ($LASTEXITCODE -ne 3 -or "$strict" -notmatch 'reserved') { throw 'Strict mode accepted reserved command' }
        $PSNativeCommandUseErrorActionPreference = $true
    }
    & "$PSScriptRoot/check-player.ps1" -Prefix $prefix -Shared $cli -Static $static
} finally { Pop-Location }
"Verified $work"
