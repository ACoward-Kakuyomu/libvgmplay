# SPDX-License-Identifier: MIT
param([Parameter(Mandatory)][string]$Prefix)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true

# Compare minos, not the SDK version used to build the package.
foreach ($item in 'bin/vgmplay','bin/vgmplay-static','bin/vgm-rhythm-rom','lib/libvgmplay.1.dylib',
                  'lib/libvgmplay_static.a','lib/libvgm_engine.a','lib/libvgm_format.a',
                  'lib/libvgm_samplerate.a','lib/libvgm_zlib.a') {
    $path = Join-Path $Prefix $item
    if ((lipo -archs $path).Trim() -cne 'arm64') { throw "Expected arm64: $path" }
    $expected = 1
    if ($item.EndsWith('.a')) {
        $expected = @(ar -t $path | Where-Object { $_ -notmatch '^__\.SYMDEF' }).Count
    }
    $commands = (otool -l $path) -join "`n"
    $versions = [regex]::Matches($commands, '(?m)^\s*cmd\s+LC_BUILD_VERSION\s*$')
    $valid = [regex]::Matches($commands, '(?im)^\s*cmd\s+LC_BUILD_VERSION\s+cmdsize\s+\d+\s+platform\s+(?:1|macos)\s+minos\s+15\.0(?:\.0)?\s*$')
    if (!$expected -or $versions.Count -ne $expected -or $valid.Count -ne $expected) {
        throw "Expected macOS 15.0 deployment target in $path ($($valid.Count) of $expected)"
    }
    "Verified arm64 macOS 15.0 target in $item ($expected)"
}
