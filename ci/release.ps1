# SPDX-License-Identifier: MIT
param([Parameter(Mandatory)][ValidateSet('Plan','Publish')]$Mode)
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

$repo = $env:GITHUB_REPOSITORY
$api = "$env:GITHUB_API_URL/repos/$repo"
$sha = $env:GITHUB_SHA
$tag = $env:GITHUB_REF_NAME
$headers = @{Authorization = "Bearer $env:RELEASE_TOKEN"; Accept = 'application/vnd.github+json'}
if ($env:GITHUB_REF_TYPE -cne 'tag' -or $sha -cnotmatch '^[a-f0-9]{40}$' -or
    $tag -cnotmatch '^v(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)(?:-rc\.[1-9]\d*)?$') {
    throw 'Expected a version tag'
}
$version = $tag.Substring(1)
$rc = $tag.Contains('-rc.')
$names = @('windows-x64.zip','linux-x64.tar.gz','macos-arm64.tar.gz','source.zip') |
    ForEach-Object { "libvgmplay-$version-$_" }
$files = $names + 'SHA256SUMS'

function Get-RepositoryData($Path) {
    Invoke-RestMethod -Headers $headers -Uri "$api/$Path"
}
function Assert-Tag {
    $target = (Get-RepositoryData "git/ref/tags/$tag").object
    if ($target.type -eq 'tag') { $target = (Get-RepositoryData "git/tags/$($target.sha)").object }
    if ($target.type -ne 'commit' -or $target.sha -cne $sha) { throw 'Tag moved' }
}
function Assert-NewRelease {
    for ($page = 1; ; $page++) {
        $list = Get-RepositoryData "releases?per_page=100&page=$page"
        if ($list.tag_name -ccontains $tag) { throw "Existing release for $tag" }
        if ($list.Count -lt 100) { break }
    }
}
function Test-TrustedRun($Run) {
    $Run.head_sha -ceq $sha -and $Run.repository.full_name -ceq $repo -and
        $Run.head_repository.full_name -ceq $repo -and $Run.path -ceq '.github/workflows/ci.yml' -and
        ($Run.event -ceq 'workflow_dispatch' -or ($Run.event -ceq 'push' -and $Run.head_branch -ceq 'main'))
}
function Find-Build {
    $runs = @()
    for ($page = 1; ; $page++) {
        $batch = Get-RepositoryData "actions/runs?head_sha=$sha&per_page=100&page=$page"
        if ($null -eq $batch.total_count -or $batch.total_count -gt 1000) { throw 'Incomplete run history' }
        $runs += @($batch.workflow_runs | Where-Object { Test-TrustedRun $_ })
        if ($batch.total_count -le 100 * $page) { break }
    }
    $runs | Sort-Object id -Descending | Select-Object -First 1
}
function Get-BuildFiles($Run) {
    $id = $Run.id
    $jobs = Get-RepositoryData "actions/runs/$id/attempts/$($Run.run_attempt)/jobs?per_page=100"
    foreach ($name in 'verify-windows-x64','verify-linux-x64','verify-macos-arm64','checksums') {
        $match = @($jobs.jobs | Where-Object { ($_.name -split ' / ')[-1] -ceq $name })
        if ($match.Count -ne 1 -or $match[0].conclusion -cne 'success') { throw "Unverified job: $name" }
    }
    $set = Get-RepositoryData "actions/runs/$id/artifacts?per_page=100"
    $now = [DateTimeOffset]::UtcNow
    # GitHub can remove expired entries from the listing.
    if ($Mode -eq 'Plan' -and ($Run.updated_at -and ([DateTimeOffset]$Run.updated_at).AddDays(14) -le $now)) {
        return
    }
    if ($set.total_count -ne 5 -or $set.artifacts.Count -ne 5 -or
        (Compare-Object $files $set.artifacts.name -CaseSensitive)) { throw 'Incomplete or unexpected artifact set' }
    $expired = $false
    foreach ($a in $set.artifacts) {
        if (!$a.id -or $a.workflow_run.id -ne $id -or $a.workflow_run.head_sha -cne $sha -or
            !$a.created_at -or !$a.expires_at -or $null -eq $a.expired -or
            ([DateTimeOffset]$a.created_at) -lt ([DateTimeOffset]$Run.run_started_at)) {
            throw "Wrong artifact provenance: $($a.name)"
        }
        if ($a.expired -or ([DateTimeOffset]$a.expires_at) -le $now) { $expired = $true }
    }
    if (!$expired) { $set.artifacts }
}

Assert-Tag
$cmake = Get-RepositoryData "contents/CMakeLists.txt?ref=$sha"
$content = [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($cmake.content))
if ($content -cnotmatch '(?m)^project\(libvgmplay VERSION ([0-9.]+) LANGUAGES C CXX\)\r?$') {
    throw 'Missing project version'
}
$product = $Matches[1]
if ($content -cnotmatch '(?m)^set\(VGM_PRERELEASE "([^"]*)"\)\r?$' -or
    ($product + $Matches[1]) -cne $version) { throw "Product version does not match $tag" }
Assert-NewRelease
$repoUrl = "$env:GITHUB_SERVER_URL/$repo"
$sourceUrl = "$repoUrl/blob/$sha"
if ($version -match '^1\.0\.0-') {
    $ja = "正式初版に向けたリリース候補です。[変更点と移行手順]($sourceUrl/docs/release-notes.md)をご確認ください。"
    $en = "Release candidate for the first stable version. See [changes and migration notes]($sourceUrl/docs/release-notes.md#english)."
} else {
    $texts = foreach ($name in 'CHANGELOG.md','CHANGELOG.en.md') {
        $file = Get-RepositoryData "contents/${name}?ref=$sha"
        if (!$file.content) { throw "Missing $name at $sha" }
        [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($file.content))
    }
    $ja, $en = Get-ReleaseChanges $texts[0] $texts[1] $version $sourceUrl
}
if ($Mode -eq 'Plan') {
    # Allow a simultaneous main push to appear in the Actions API.
    for ($i = 0; $i -lt 4; $i++) {
        if ($i) { Start-Sleep -Seconds 15 }
        $run = Find-Build
        if ($run) { break }
    }
    $selection = 'build'
    if ($run) {
        while ($run.status -ne 'completed') {
            Start-Sleep -Seconds 20
            $run = Get-RepositoryData "actions/runs/$($run.id)"
            if (!(Test-TrustedRun $run)) { throw 'Run changed' }
        }
        if ($run.conclusion -ne 'success') { throw "CI run $($run.id) did not succeed" }
        if (Get-BuildFiles $run) { $selection = "$($run.id)/$($run.run_attempt)" }
    }
    "run=$selection" >> $env:GITHUB_OUTPUT
    Write-Host "Build selection: $selection"
    return
}

if ($env:SELECTED_RUN -ceq 'build') {
    $run = Get-RepositoryData "actions/runs/$env:GITHUB_RUN_ID"
    if ($run.head_sha -cne $sha -or $run.run_attempt -ne $env:GITHUB_RUN_ATTEMPT -or
        $run.path -cne '.github/workflows/release.yml') { throw 'Wrong fallback run' }
} elseif ($env:SELECTED_RUN -cmatch '^(\d+)/(\d+)$') {
    $attempt = $Matches[2]
    $run = Get-RepositoryData "actions/runs/$($Matches[1])"
    if (!(Test-TrustedRun $run) -or $run.run_attempt -ne $attempt -or
        $run.status -ne 'completed' -or $run.conclusion -ne 'success') { throw 'Selected run changed' }
} else { throw 'Invalid build selection' }
$artifacts = @(Get-BuildFiles $run)
if ($artifacts.Count -ne 5) { throw 'Build artifacts expired' }

$dir = New-Item -ItemType Directory 'assets'
$digests = @{}
foreach ($a in $artifacts) {
    $file = Join-Path $dir.FullName $a.name
    Invoke-WebRequest -Headers $headers -Uri "$api/actions/artifacts/$($a.id)/zip" -OutFile $file
    # upload-artifact stores the raw file (archive: false). Never unpack a product ZIP.
    $hash = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($a.digest -cne "sha256:$hash") { throw "Bad artifact digest: $($a.name)" }
    $digests[$a.name] = $hash
}
$lines = @(Get-Content "$dir/SHA256SUMS")
if ($lines.Count -ne 4) { throw 'Expected four checksums' }
foreach ($name in $names) {
    if ($lines -cnotcontains "$($digests[$name])  $name") { throw "Checksum mismatch: $name" }
}

Assert-Tag
Assert-NewRelease
$message = @"
[English](#english)

## 日本語

$ja

### 配布物の確認

Windows x64、Linux x64、macOS ARM64 用とソースを提供します。macOS 版は macOS 26 で検証し、最低 OS に 15.0 を指定しています。配布署名・公証はありません。展開前に4アーカイブの SHA-256 を SHA256SUMS と照合してください。チェックサムだけでは配布者の本人性を確認できません。

[確認手順]($sourceUrl/README.md) · [既知の制限]($sourceUrl/docs/open-issues.md) · [ビルド記録]($repoUrl/actions/runs/$($run.id))

<a name="english"></a>

## English

$en

### Verify the downloads

Source and builds for Windows x64, Linux x64 and macOS ARM64 are unsigned and not notarized. The macOS build targets 15.0 and is tested on macOS 26. Before extraction, compare the SHA-256 hashes of all four archives against SHA256SUMS. Checksums alone cannot establish publisher identity.

[Verification instructions]($sourceUrl/README.en.md) · [Known limitations]($sourceUrl/docs/open-issues.en.md) · [Build run]($repoUrl/actions/runs/$($run.id))
"@
$body = @{
    tag_name=$tag; target_commitish=$sha; name="libvgmplay $version"; draft=$true; prerelease=$rc
    body=$message
}
$draft = Invoke-RestMethod -Method Post -Uri "$api/releases" -Headers $headers -ContentType 'application/json' -Body ($body | ConvertTo-Json)
if (!$draft.draft -or !$draft.id -or $draft.tag_name -cne $tag) { throw 'Unexpected draft' }
$upload = $draft.upload_url -replace '\{.*$',''
if ($upload -cne "https://uploads.github.com/repos/$repo/releases/$($draft.id)/assets") {
    throw 'Unexpected release upload URL'
}
# Leave an interrupted draft for the maintainer to inspect. Never overwrite an existing release.
foreach ($name in $files) {
    $asset = Invoke-RestMethod -Method Post -Uri "$($upload)?name=$name" -Headers $headers -InFile "$dir/$name" -ContentType 'application/octet-stream'
    if ($asset.name -cne $name -or $asset.state -ne 'uploaded' -or $asset.digest -cne "sha256:$($digests[$name])") {
        throw "Upload verification failed: $name"
    }
}
$endpoint = "releases/$($draft.id)"
$ready = Get-RepositoryData $endpoint
if (!$ready.draft -or $ready.tag_name -cne $tag -or $ready.assets.Count -ne 5 -or
    (Compare-Object $files $ready.assets.name -CaseSensitive)) { throw 'Draft changed' }
foreach ($asset in $ready.assets) {
    if ($asset.digest -cne "sha256:$($digests[$asset.name])") { throw 'Draft asset changed' }
}
Assert-Tag
$result = Invoke-RestMethod -Method Patch -Uri "$api/$endpoint" -Headers $headers -ContentType 'application/json' -Body (@{draft=$false; prerelease=$rc} | ConvertTo-Json)
if ($result.draft -ne $false -or $result.prerelease -ne $rc -or $result.tag_name -cne $tag) { throw 'Check published release' }
Write-Host $result.html_url
