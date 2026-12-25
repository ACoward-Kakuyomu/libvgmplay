# SPDX-License-Identifier: MIT
# Called in the isolated, relocated installation test directory.
param([string]$Prefix, [string]$Shared, [string]$Static, [switch]$Clang)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$work = $PWD.Path
$dir = "$Prefix/lib/cmake/libvgmplay"
if (Select-String -Path "$dir/*.cmake" -Pattern 'googletest|gtest|gmock|CMakeFiles|/staging/|third_party/') {
    throw 'Non-relocatable Player export or development dependency'
}
foreach ($config in Get-ChildItem -LiteralPath $dir -Filter '*.cmake') {
    if ((Get-Content -LiteralPath $config.FullName -Raw).Replace('\','/').Contains($work.Replace('\','/'))) {
        throw 'Player export refers to an absolute build directory'
    }
}
$version = Get-Content "$Prefix/VERSION.txt" -Raw
$version = $version.Trim()
foreach ($cli in $Shared,$Static) {
    if ((& $cli --version) -cne "libvgmplay $version") { throw "Version mismatch: $cli" }
}
New-Item -ItemType Directory version-test | Out-Null
@'
cmake_minimum_required(VERSION 3.24)
project(version_probe LANGUAGES CXX)
string(REGEX REPLACE "-.*" "" numeric "${product}")
foreach(request IN ITEMS "1.0" "1.0.0" "1.0.0;EXACT" "${numeric};EXACT" "2.0")
    find_package(libvgmplay ${request} CONFIG QUIET PATHS "${root}" NO_DEFAULT_PATH)
    if(product MATCHES "-" OR request STREQUAL "2.0" OR
       (request STREQUAL "1.0.0;EXACT" AND NOT product STREQUAL "1.0.0"))
        if(libvgmplay_FOUND)
            message(FATAL_ERROR "Unexpected match for ${request}")
        endif()
    elseif(NOT libvgmplay_FOUND)
        message(FATAL_ERROR "Missing stable version ${request}")
    endif()
endforeach()
find_package(libvgmplay CONFIG REQUIRED PATHS "${root}" NO_DEFAULT_PATH)
if(NOT libvgmplay_VERSION STREQUAL product)
    message(FATAL_ERROR "Expected ${product}, got ${libvgmplay_VERSION}")
endif()
'@ | Set-Content version-test/CMakeLists.txt
$flags = @()
if ($Clang) { $flags = @('-DCMAKE_C_COMPILER=clang','-DCMAKE_CXX_COMPILER=clang++') }
cmake -S version-test -B version-build -G Ninja "-Droot=$dir" "-Dproduct=$version" -DCMAKE_BUILD_TYPE=Release @flags
cmake -S "$Prefix/share/libvgmplay/examples/player" -B player -G Ninja "-Dlibvgmplay_DIR=$dir" -DCMAKE_BUILD_TYPE=Release @flags
cmake --build player
if ($IsWindows) {
    $lib = "$Prefix/bin/vgmplay.dll"
    $symbols = dumpbin /exports $lib | Select-String '^\s*\d+\s+[\dA-F]+\s+[\dA-F]+\s+(\S+)' |
        ForEach-Object { $_.Matches[0].Groups[1].Value }
    $deps = dumpbin /dependents $lib
    $linked = dumpbin /dependents $Shared
    $standalone = dumpbin /dependents $Static
} elseif ($IsMacOS) {
    $lib = "$Prefix/lib/libvgmplay.1.dylib"
    $symbols = nm -gUj $lib | ForEach-Object { $_ -replace '^_', '' }
    $deps = otool -L $lib
    $linked = otool -L $Shared
    $standalone = otool -L $Static
} else {
    $lib = "$Prefix/lib/libvgmplay.so.1"
    $symbols = nm -D --defined-only -j $lib
    $deps = readelf -d $lib
    $linked = readelf -d $Shared
    $standalone = readelf -d $Static
}
"Exports: $symbols"
$deps
$linked
$standalone
if ("$symbols" -cne 'vgm_get_player_api') { throw 'Player export mismatch' }
$pattern = 'vgmplay(\.1\.dylib|\.so\.1|\.dll)'
if ("$linked" -notmatch $pattern -or "$standalone" -match $pattern -or
    "$deps" -match 'miniaudio|libasound|CoreAudio' -or
    "$deps $linked $standalone" -match 'gtest|gmock|libvgm\.|libsamplerate|libz\.|zlib|/staging/|CMakeFiles') {
    throw 'Player dependency mismatch'
}
$gzip = [IO.Compression.GZipStream]::new([IO.File]::Create("$work/tone.vgz"),[IO.Compression.CompressionMode]::Compress)
try { $gzip.Write([IO.File]::ReadAllBytes("$work/tone.vgm")) } finally { $gzip.Dispose() }
foreach ($kind in 'static','shared') {
    $cache = "$work/player/cache_$kind"
    if ($IsWindows) {
        $cache += '.exe'
        if ($kind -eq 'shared') {
            Copy-Item -LiteralPath $cache -Destination "$Prefix/bin/" -Force
            $cache = "$Prefix/bin/cache_shared.exe"
        }
    }
    $report = & $cache "cache-$kind"
    if ($report -notcontains 'reused 400 external 480 manual 440 Hz' -or
        $report -notcontains 'unknown, analyses 1') { throw "PCM cache example failed for $kind" }
}
$expected = $null
foreach ($inputPath in 'tone.vgm','tone.vgz') {
    foreach ($cli in $Shared,$Static) {
        & $cli render $inputPath --format f32 -o tone.wav
        $wav = [IO.File]::ReadAllBytes("$work/tone.wav")
        if ($wav.Length -ne 6458 -or !($wav[58..6457] -ne 0)) { throw 'Incorrect length or silent tone' }
        $pcm = [Convert]::ToBase64String($wav,58,6400)
        if (!$expected) { $expected = $pcm }
        if ($pcm -cne $expected) { throw "CLI PCM mismatch for $cli" }
    }
    foreach ($name in 'c_static','cpp_static','c_shared','cpp_shared') {
        $arguments = @($inputPath,"$name.raw")
        if ($name -eq 'cpp_shared') { $arguments += $lib }
        $program = "$work/player/$name"
        if ($IsWindows) {
            $program += '.exe'
            if ($name -like '*_shared') {
                Copy-Item -LiteralPath $program -Destination "$Prefix/bin/" -Force
                $program = "$Prefix/bin/$name.exe"
            }
        }
        & $program @arguments
        if ([Convert]::ToBase64String([IO.File]::ReadAllBytes("$work/$name.raw")) -cne $expected) {
            throw "Consumer PCM mismatch for $name"
        }
    }
}
'Player API 1.2, relocated Shared/Static C11, C++20 and CLI PCM and seek passed'
