# SPDX-License-Identifier: MIT
# Run in the public source root after ci/verify.ps1, with a clean build directory.
param([Parameter(Mandatory)][string]$Build,
      [Parameter(Mandatory)][ValidateSet('windows-x64','linux-x64','macos-arm64')][string]$Platform)
$ErrorActionPreference = 'Stop'
# SPDX-License-Identifier: MIT
# Changelogs use level-two version headings and inline links relative to the repository root.
function Read-ChangeSections([string]$Text, [string]$Language) {
    $sections = [ordered]@{}
    $previous = $null
    foreach ($entry in ($Text.Replace("`r`n","`n") -csplit '(?m)^##[ \t]+' | Select-Object -Skip 1)) {
        if ($entry -cnotmatch '^((?:0|[1-9]\d*)\.(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)(?:-rc\.[1-9]\d*)?)[ \t]*\n') {
            throw "Invalid $Language changelog heading"
        }
        $number = $Matches[1]
        $section = $entry.Substring($entry.IndexOf("`n")+1).Trim()
        if (!$section -or ($Language -eq 'ja' -and $section -notmatch '[ぁ-ん一-龯]') -or
            ($Language -eq 'en' -and ($section -notmatch '[a-zA-Z]' -or $section -match '[ぁ-ん一-龯]'))) {
            throw "Empty or untranslated $Language section for $number"
        }
        if ($sections.Contains($number)) { throw "Duplicate $Language changelog version $number" }
        $current = [semver]$number
        if ($previous -and $current -ge $previous) { throw "Expected newest $Language version first" }
        $sections[$number] = $section
        $previous = $current
    }
    if (!$sections.Contains('1.0.0') -or $number -cne '1.0.0') { throw "Missing initial $Language version" }
    $sections
}

function Get-ReleaseChanges([string]$Japanese, [string]$English, [string]$Number, [string]$SourceUrl) {
    $ja = Read-ChangeSections $Japanese ja
    $en = Read-ChangeSections $English en
    if (($ja.Keys -join ',') -cne ($en.Keys -join ',')) { throw 'Changelog versions differ' }
    if (@($ja.Keys)[0] -cne $Number) { throw "Expected current changelog version $Number" }
    foreach ($entry in $ja[$Number], $en[$Number]) {
        $entry -creplace '\]\(([^)\s]+)\)', {
            $href = $_.Groups[1].Value
            if ($href -match '^https?://') { return $_.Value }
            if ($href -notmatch '^(?:\./)?[\w.-]+(?:/[\w.-]+)*(?:#[^)\s]+)?$' -or $href -match '(^|/)\.\.(/|$)') {
                throw "Expected a repository path or HTTP(S) URL: $href"
            }
            "]($SourceUrl/$($href -replace '^\./',''))"
        }
    }
}

$PSNativeCommandUseErrorActionPreference = $true
$os = if ($IsWindows) { 'windows' } elseif ($IsMacOS) { 'macos' } else { 'linux' }
$arch = [Runtime.InteropServices.RuntimeInformation]::ProcessArchitecture
if ("$os-$arch" -ne $Platform) { throw 'Runner architecture mismatch' }
$buildPath = (Resolve-Path $Build).Path
$cache = Get-Content "$buildPath/CMakeCache.txt"
foreach ($setting in 'CMAKE_BUILD_TYPE:STRING=Release','VGM_DISTRIBUTION:BOOL=ON','VGM_ENABLE_AUDIO:BOOL=ON',
        'VGM_ENABLE_ZMD:BOOL=ON','VGM_ENABLE_FMP:BOOL=ON','VGM_ENABLE_MDX:BOOL=ON','VGM_ENABLE_PSF1:BOOL=ON','VGM_ENABLE_SPC:BOOL=ON','VGM_ENABLE_NSF:BOOL=ON','VGM_ENABLE_HES:BOOL=ON','VGM_ENABLE_KSS:BOOL=ON','VGM_ENABLE_S98:BOOL=ON','VGM_BUILD_CLI:BOOL=ON','VGM_ENABLE_BUILTIN_CORES:BOOL=ON','VGM_ENABLE_PLUGINS:BOOL=ON') {
    if ($setting -notin $cache) { throw "Expected $setting" }
}
if ($cache -match '^VGM_CORE_.*:BOOL=OFF$') { throw 'Incomplete release core set' }
$out = (New-Item -ItemType Directory "$buildPath/distribution").FullName
$prefix = "$out/runtime"
cmake --install $buildPath --prefix $prefix
. "$PSScriptRoot/input-check.ps1"
$expectedFiles = @{}
foreach ($line in Get-Content cmake/Inputs.cmake) {
    if ($line -cmatch '^check_input\((\S+) ([0-9a-f]{64})\)$') {
        $expectedFiles.Add($Matches[1],$Matches[2])
    }
}
if (!$expectedFiles.ContainsKey('third_party/manifest.toml')) { throw 'Missing input hashes' }
Assert-DistributionInputs $PWD.Path $expectedFiles -Tracked:(Test-Path .git)
Assert-DistributionInputs $prefix $expectedFiles -Runtime
$version = (Get-Content "$prefix/VERSION.txt" -Raw).Trim()
$base = "libvgmplay-$version-$Platform"
if ($version -notmatch '^1\.0\.0-') {
    if ((Test-Path 'docs/release-notes*.md') -or (Test-Path "$prefix/docs/release-notes*.md")) {
        throw 'Remove obsolete release notes'
    }
    Get-ReleaseChanges (Get-Content CHANGELOG.md -Raw) (Get-Content CHANGELOG.en.md -Raw) $version '.' | Out-Null
}
foreach ($history in 'CHANGELOG.md','CHANGELOG.en.md') {
    if ($version -match '^1\.0\.0-') {
        if ((Test-Path $history) -or (Test-Path "$prefix/$history")) { throw "Premature $history" }
    } elseif ((Get-FileHash $history).Hash -ne (Get-FileHash "$prefix/$history").Hash) {
        throw "Changed $history"
    }
}
$ext = if ($IsWindows) { '.exe' } else { '' }
foreach ($tool in 'vgmplay','vgmplay-static','vgm-rhythm-rom') {
    if (!(Test-Path "$prefix/bin/$tool$ext")) { throw "Missing $tool" }
}
foreach ($file in 'LICENSE','THIRD_PARTY_NOTICES.md','third_party/manifest.toml','include/vgm/player.h',
        'include/vgm/player.hpp','include/vgm/plugin_api.h','README.md','README.en.md') {
    if ((Get-FileHash $file).Hash -ne (Get-FileHash "$prefix/$file").Hash) { throw "Changed $file" }
}
foreach ($file in Get-ChildItem docs -Filter '*.md' -File) {
    if ((Get-FileHash $file.FullName).Hash -ne (Get-FileHash "$prefix/docs/$($file.Name)").Hash) {
        throw "Changed guide: $($file.Name)"
    }
}
# The generated public manifest uses JSON literals for the selected fields.
function Read-Field($entry,$field) {
    if ($entry -notmatch "(?m)^$field = ([^\r\n]+)") { throw "Missing $field" }
    $Matches[1] | ConvertFrom-Json
}
$components = @()
$edges = @()
foreach ($entry in (Get-Content "$prefix/third_party/manifest.toml" -Raw) -split '\[\[component\]\]') {
    if (!$entry.Trim() -or !(Read-Field $entry runtime_link)) { continue }
    $name = Read-Field $entry name
    $components += @{type='library';name=$name;'bom-ref'=$name;version=(Read-Field $entry commit)
        licenses=@(@{expression=(Read-Field $entry license_expression)})
        externalReferences=@(@{type='vcs';url=(Read-Field $entry upstream_url)})
        properties=@(@{name='vgm:system';value=(@(Read-Field $entry system_dependencies) -join ', ')})}
    $edges += @{ref=$name;dependsOn=@(Read-Field $entry third_party_dependencies)}
    foreach ($file in Read-Field $entry files) {
        if ($file -match '/(LICENSE[^/]*|COPYING|BSD-3-Clause|AUTHORS-JSNES.md)$' -and
            (Get-FileHash $file).Hash -ne (Get-FileHash "$prefix/$file").Hash) { throw "Changed $file" }
    }
}
if ($components.Count -ne 38 -or $components.name -notcontains '98fmplayer-fmp' -or $components.name -notcontains 'mame-psx' -or $components.name -notcontains 'tetorica-ps1-spu' -or $components.name -notcontains 'mame-spc700' -or $components.name -notcontains 'lakesnes-dsp' -or $components.name -notcontains 'qe6502' -or $components.name -notcontains 'cpu-huc6280' -or $components.name -notcontains 'chips-z80' -or $components.name -notcontains 'icu-s98' -or $components.name -notcontains 'picosha2' -or $components.name -contains 'googletest' -or
    $components.name -contains 'actions/upload-artifact') { throw 'Unexpected product inventory' }
if ((Get-FileHash assets/original/LICENSE).Hash -ne
    (Get-FileHash "$prefix/share/libvgmplay/instruments/original/LICENSE").Hash) { throw 'Bank license mismatch' }
$mit = @(@{expression='MIT'})
foreach ($row in Get-Content assets/original/SHA256SUMS) {
    if ($row -notmatch '^([a-f0-9]{64})  ([\w-]+\.bin)$') { throw 'Bad bank entry' }
    $hash = $Matches[1]
    $file = $Matches[2]
    if ((Get-FileHash "$prefix/share/libvgmplay/instruments/original/$file").Hash -ne $hash) { throw $file }
    $components += @{type='file';name="original/$file";'bom-ref'="original/$file";licenses=$mit
        hashes=@(@{alg='SHA-256';content=$hash})}
}
$edges += @{ref='libvgmplay';dependsOn=@($components | Where-Object name -NotIn 'ace88','miniaudio' |
    ForEach-Object { $_['bom-ref'] })}
$scope = @{name='vgm:license-scope';value='original code only; see THIRD_PARTY_NOTICES.md'}
foreach ($app in 'vgmplay','vgmplay-static','vgm-rhythm-rom') {
    $components += @{type='application';name=$app;'bom-ref'=$app;version=$version;licenses=$mit;properties=@($scope)}
    $deps = if ($app -eq 'vgm-rhythm-rom') { 'ace88' } else { 'libvgmplay','miniaudio' }
    $edges += @{ref=$app;dependsOn=@($deps)}
}
$props = @($scope,@{name='vgm:platform';value=$Platform},
    @{name='vgm:os';value=[Runtime.InteropServices.RuntimeInformation]::OSDescription})
$compiler = Get-Item "$buildPath/CMakeFiles/*/CMakeCXXCompiler.cmake"
foreach ($line in Get-Content $compiler.FullName) {
    if ($line -match '^set\(CMAKE_CXX_COMPILER_(ID|VERSION) "([^"]+)"\)') {
        $props += @{name="vgm:compiler-$($Matches[1])";value=$Matches[2]}
    }
}
if ($env:GITHUB_SHA) { $props += @{name='vgm:revision';value=$env:GITHUB_SHA} }
@{bomFormat='CycloneDX';specVersion='1.5';version=1;components=$components;dependencies=$edges
    metadata=@{component=@{type='library';name='libvgmplay';'bom-ref'='libvgmplay';version=$version
        licenses=$mit;properties=$props}}} | ConvertTo-Json -Depth 10 | Set-Content "$prefix/sbom.cdx.json"
Push-Location $out
try {
    if ($IsWindows) { cmake -E tar cf "$base.zip" --format=zip runtime }
    else { cmake -E tar czf "$base.tar.gz" --format=gnutar runtime }
} finally { Pop-Location }

# Exercise only the extracted runtime; keep all smoke-test files outside the archive.
$unpack = (New-Item -ItemType Directory "$out/unpack").FullName
Push-Location $unpack
try {
    $archive = @(Get-ChildItem $out -File)
    if ($archive.Count -ne 1) { throw 'Unexpected package count' }
    cmake -E tar xf $archive[0].FullName
    if ($IsMacOS) { & "$PSScriptRoot/check-macos-target.ps1" -Prefix "$unpack/runtime" }
    foreach ($file in Get-ChildItem $prefix -File -Recurse -Force) {
        $path = [IO.Path]::GetRelativePath($prefix,$file.FullName)
        if ((Get-FileHash $file.FullName).Hash -ne (Get-FileHash "runtime/$path").Hash) { throw $path }
    }
    # A single ADPCM note with a one-byte sample in the first PDX slot.
    [IO.File]::WriteAllBytes("$unpack/single.mdx",[byte[]](88,13,10,26,66,0,0,26,
        0,20,0,20,0,20,0,20,0,20,0,20,0,20,0,20,0,22,241,0,128,1,241,0))
    $bank = [byte[]]::new(769)
    $bank[2] = 3
    $bank[7] = 1
    $bank[768] = 0x21
    [IO.File]::WriteAllBytes("$unpack/B.pdx",$bank)
    # CP932 virtual name and native paths exercise independent argument conversions.
    $mdx = [IO.File]::ReadAllBytes("$unpack/single.mdx")
    [IO.File]::WriteAllBytes("$unpack/曲🎵.mdx",[byte[]]($mdx[0..3] + @(0x89,0xb9) + $mdx[5..31]))
    [IO.File]::WriteAllBytes("$unpack/é.pdx",$bank)
    foreach ($cli in 'vgmplay','vgmplay-static') {
        $exe = "./runtime/bin/$cli$ext"
        $jp = & $exe info 曲🎵.mdx --resource 音 B.pdx --json | ConvertFrom-Json
        if ($jp.missing -ne 0 -or $jp.resources[0].name -cne '音' -or !$jp.resources[0].supplied) {
            throw "Unicode resource lookup failed for $cli"
        }
        Set-Content "$cli-e.wav" sentinel
        $before = (Get-FileHash "$cli-e.wav").Hash
        $argsMdx = 'render','曲🎵.mdx','--resource','音','é.pdx','--duration','1','--fade','0','--rate','44100','--limit','0.35'
        & $exe @argsMdx --format f32 --format s16 -o "$cli-é.wav"
        if ((Get-FileHash "$cli-e.wav").Hash -ne $before -or
            (Get-Item "$cli-é.wav").Length -ne (44 + 15435 * 4)) { throw "Wrong path or s16 length for $cli" }
        & $exe @argsMdx --format s16 --format f32 -o "$cli-float.wav"
        if ((Get-Item "$cli-float.wav").Length -ne (58 + 15435 * 8)) { throw "Wrong f32 length for $cli" }
        $info = & "./runtime/bin/$cli$ext" info single.mdx --json | ConvertFrom-Json
        if ($info.format -ne 8 -or $info.missing -ne 1 -or $info.resources[0].name -cne 'B') {
            throw "Invalid MDX resource report from $cli"
        }
        & "./runtime/bin/$cli$ext" render single.mdx --resource B B.pdx --duration 0.01 --fade 0.005 --rate 48000 --format s16 -o "$cli.wav"
        $pcm = [IO.File]::ReadAllBytes("$unpack/$cli.wav")
        if ($pcm.Length -ne 2924 -or !($pcm[44..2923] -ne 0)) { throw "Short or silent MDX from $cli" }
        if ((& "./runtime/bin/$cli$ext" --version) -cne "libvgmplay $version") { throw $cli }
    }
    if ((Get-FileHash vgmplay.wav).Hash -ne (Get-FileHash vgmplay-static.wav).Hash) {
        throw 'MDX differs between shared and static builds'
    }
    # PCM8 with a 65536-byte sample. P plays left, Q through W play right.
    [byte[]]$multi = @(13,10,26,66,0,0,51,0,34) + @(0,37)*7 + @(0,39) + @(0,45)*7 +
        @(232,241,0,241,0,252,1,128,31,241,0,252,2,128,31,241,0)
    [IO.File]::WriteAllBytes("$unpack/multi.mdx",$multi)
    $bank = [byte[]]::new(768+65536)
    $bank[2]=3
    $bank[5]=1
    $bank[768]=0x77
    [IO.File]::WriteAllBytes("$unpack/long.pdx",$bank)
    foreach ($cli in 'vgmplay','vgmplay-static') {
        $info = & "./runtime/bin/$cli$ext" info multi.mdx --json | ConvertFrom-Json
        if ($info.format -ne 8 -or $info.devices[1] -cne 'PCM8') { throw "Missing PCM8 in $cli" }
        & "./runtime/bin/$cli$ext" render multi.mdx --resource B long.pdx --volume 0.1 --duration 0.01 --fade 0.005 --rate 48000 --format s16 -o "$cli-multi.wav"
        $pcm = [IO.File]::ReadAllBytes("$unpack/$cli-multi.wav")
        if ($pcm.Length -ne 2924) { throw "Unexpected PCM8 length from $cli" }
        $left = $right = 0
        for ($i=44; $i -lt $pcm.Length; $i+=4) {
            $left += [Math]::Abs([int][BitConverter]::ToInt16($pcm,$i))
            $right += [Math]::Abs([int][BitConverter]::ToInt16($pcm,$i+2))
        }
        if (!$left -or $right -le $left) { throw "Invalid PCM8 mix from $cli" }
    }
    if ((Get-FileHash vgmplay-multi.wav).Hash -ne (Get-FileHash vgmplay-static-multi.wav).Hash) {
        throw 'PCM8 differs between shared and static builds'
    }
    # Single FMP ADPCM part using external slot 0 and two 32-byte blocks.
    $fmc = [byte[]](@(255)*50 + @(113,128,48,12,116,66,0,0,0,0,0,0,0,255,255,70,77,67,70,84))
    $fmc[0]=65
    $fmc[1]=0
    $fmc[22]=50
    $fmc[23]=0
    $fmc[46]=96
    $fmc[47]=0
    [IO.File]::WriteAllBytes("$unpack/sample.ovi",$fmc)
    $pvi = [byte[]](@(80,86,73,50,0,0,0,0,186,73) + @(0)*518 + @(23)*64)
    $pvi[18]=1
    [IO.File]::WriteAllBytes("$unpack/sample.pvi",$pvi)
    foreach ($cli in 'vgmplay','vgmplay-static') {
        $info = & "./runtime/bin/$cli$ext" info sample.ovi --json | ConvertFrom-Json
        if ($info.format -ne 10 -or $info.version -ne 70 -or $info.missing -ne 1 -or
            $info.resources[0].name -cne 'B.PVI' -or $info.devices[0] -cne 'YM2608') {
            throw "Invalid FMP resource report from $cli"
        }
        & "./runtime/bin/$cli$ext" render sample.ovi --resource B.PVI sample.pvi --strict --duration 0.1 --fade 0 --rate 48000 --format s16 -o "$cli-fmp.wav"
        $pcm = [IO.File]::ReadAllBytes("$unpack/$cli-fmp.wav")
        if ($pcm.Length -ne 19244 -or !($pcm[44..19243] -ne 0)) { throw "Short or silent FMP from $cli" }
    }
    if ((Get-FileHash vgmplay-fmp.wav).Hash -ne (Get-FileHash vgmplay-static-fmp.wav).Hash) {
        throw 'FMP differs between shared and static builds'
    }
    # PDZF on FM3 extension 1, left only, looping over 64 decoded samples.
    $ozi = [byte[]](@(255)*102 + @(99,18,120,2,0,252,0,0,121,0,0,0,64,48,32,116,80) +
        @(0)*15 + @(255,255,70,77,67,86) + [Text.Encoding]::ASCII.GetBytes('using PDZF'))
    $ozi[0]=136
    $ozi[1]=0
    $ozi[24]=102
    $ozi[25]=0
    $ozi[94]=96
    $ozi[95]=2
    [IO.File]::WriteAllBytes("$unpack/sample.ozi",$ozi)
    foreach ($cli in 'vgmplay','vgmplay-static') {
        $info = & "./runtime/bin/$cli$ext" info sample.ozi --json | ConvertFrom-Json
        if ($info.format -ne 10 -or $info.resources[0].name -cne 'P.PVI' -or
            ($info.devices -join ',') -cne 'YM2608,PPZ8') { throw "Invalid PPZ8 report from $cli" }
        & "./runtime/bin/$cli$ext" render sample.ozi --resource P.PVI sample.pvi --strict --duration 0.1 --fade 0 --rate 48000 --format s16 -o "$cli-ppz.wav"
        $pcm = [IO.File]::ReadAllBytes("$unpack/$cli-ppz.wav")
        if ($pcm.Length -ne 19244) { throw "Short PPZ8 from $cli" }
        $audible = $false
        for ($i=44; $i -lt $pcm.Length; $i+=4) {
            if ($pcm[$i] -or $pcm[$i+1]) { $audible = $true }
            if ($pcm[$i+2] -or $pcm[$i+3]) { throw "Unexpected right channel from $cli" }
        }
        if (!$audible) { throw "Silent PPZ8 from $cli" }
    }
    if ((Get-FileHash vgmplay-ppz.wav).Hash -ne (Get-FileHash vgmplay-static-ppz.wav).Hash) {
        throw 'PPZ8 differs between shared and static builds'
    }
    # ZMD Ver.2 with one ADPCM track and a sparse ZPD index.
    [IO.File]::WriteAllBytes("$unpack/drum.zmd",[byte[]](16,90,109,117,83,105,67,32,99,66,0,255,
        0,1,0,0,0,2,128,8,24,8,6,255))
    [IO.File]::WriteAllBytes("$unpack/drum.zpd",[byte[]](@(16,90,109,65,100,112,67,109,
        0,24,0,0,0,6,0,0,1,0,255,255) + @(179)*256))
    foreach ($cli in 'vgmplay','vgmplay-static') {
        $info = & "./runtime/bin/$cli$ext" info drum.zmd --json | ConvertFrom-Json
        if ($info.format -ne 11 -or $info.version -ne 32 -or $info.missing -ne 1 -or
            $info.resources[0].name -cne 'B' -or $info.devices[0] -cne 'OKIM6258') {
            throw "Invalid ZMD resource report from $cli"
        }
        & "./runtime/bin/$cli$ext" render drum.zmd --resource B drum.zpd --strict --duration 0.1 --fade 0 --rate 48000 --format s16 -o "$cli-zmd.wav"
        $pcm = [IO.File]::ReadAllBytes("$unpack/$cli-zmd.wav")
        if ($pcm.Length -ne 19244 -or !($pcm[44..19243] -ne 0)) { throw "Short or silent ZMD from $cli" }
    }
    if ((Get-FileHash vgmplay-zmd.wav).Hash -ne (Get-FileHash vgmplay-static-zmd.wav).Hash) {
        throw 'ZMD differs between shared and static builds'
    }
    $wav = [byte[]]::new(556)
    foreach ($field in @{0=0x46464952;4=548;8=0x45564157;12=0x20746d66;16=16;20=65537;24=48000;
                          28=96000;32=1048578;36=0x61746164;40=512}.GetEnumerator()) {
        [BitConverter]::GetBytes([int]$field.Value).CopyTo($wav,$field.Key)
    }
    [IO.File]::WriteAllBytes("$unpack/quiet.wav",$wav)
    & "./runtime/bin/vgm-rhythm-rom$ext" quiet.rom quiet.wav quiet.wav quiet.wav quiet.wav quiet.wav quiet.wav
    $rom = [IO.File]::ReadAllBytes("$unpack/quiet.rom")
    if ($rom.Length -ne 8192 -or ($rom -ne 8).Count) { throw 'Unexpected silence encoding' }
} finally { Pop-Location }
