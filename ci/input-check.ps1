# SPDX-License-Identifier: MIT
# The source archive uses Git's tracked files. Build-only dependencies may
# exist outside that set in CI. Staged trees must match in their entirety.
function Assert-DistributionInputs($Root, $Expected, [switch]$Runtime, [switch]$Tracked) {
    $base = (Get-Item -LiteralPath $Root).FullName
    $actual = if ($Tracked) {
        git -C $base ls-files -- third_party generated
    } else {
        foreach ($dir in 'third_party','generated') {
            if (Test-Path -LiteralPath "$base/$dir") {
                foreach ($file in Get-ChildItem -LiteralPath "$base/$dir" -Recurse -Force -File) {
                    [IO.Path]::GetRelativePath($base,$file.FullName).Replace('\','/')
                }
            }
        }
    }
    $remaining = [Collections.Generic.Dictionary[string,string]]::new([StringComparer]::Ordinal)
    foreach ($path in $Expected.Keys) {
        if (!$Runtime -or $path -match '^third_party/(manifest\.toml|.*/(LICENSE[^/]*|COPYING|BSD-3-Clause|AUTHORS-JSNES\.md|THIRD_PARTY_NOTICES\.md))$') {
            $remaining.Add($path,$Expected[$path])
        }
    }
    foreach ($path in $actual) {
        if (!$remaining.ContainsKey($path)) { throw "Unexpected dependency: $path" }
        if ((Get-FileHash -LiteralPath "$base/$path" -Algorithm SHA256).Hash -ne $remaining[$path]) {
            throw "Changed dependency: $path"
        }
        [void]$remaining.Remove($path)
    }
    if ($remaining.Count) { throw "Missing dependency: $($remaining.Keys -join ', ')" }
}
