# libvgmplay

[English](README.en.md)

[変更履歴](CHANGELOG.md)

VGM / VGZ、[PSF1・MiniPSF（限定的な BIOS 代替）](docs/player-api.md)、[単体 SPC v0.30](docs/player-api.md)、[KSS（MSX PSG・SCC・SCC+・FMPAC）](docs/player-api.md)、[NSF v1（内蔵 APU、拡張は VRC6・VRC7・FDS・MMC5・N163・5B を併用可能）](docs/player-api.md)、[HES（内蔵 PSG）](docs/player-api.md)、[非圧縮 S98 V3・限定 V1](docs/player-api.md) をステレオ PCM に変換する C++20 ライブラリ。アプリには Shared の Player C API と C++20 ラッパーを用意し、Static でも利用できます。音声機器を開くのはアプリ側です。vgmplay と vgmplay-static は再生・検査用の CLI です。

ビルド済みパッケージを使う場合は、ソースのビルド手順を省略して [クイックスタート](docs/quickstart.md) または [Player API](docs/player-api.md) から始めてください。

Player ABI は 1.6（1.0〜1.5 も利用可）、Plugin ABI は 1.0 です。開発版から更新する場合はヘッダーとバイナリをそろえて再ビルドしてください。VGM 1.71 までの41 ID と 1.72 系の追加7 ID を登録しています。[対応表](docs/core-matrix.csv) と [制限](docs/open-issues.md) を確認してください。

YMF278B の波形 ROM を含まない曲には、`vgmplay play song.vgz --opl4-rom wave.rom` で利用者が用意した 2 MiB の ROM を指定できます。[Yamaha 音源のメモリ構成](docs/yamaha.md)を参照してください。

既定の互換モードでは補正や一部音源の除外を警告します。厳密に処理するには info / play / render に `--strict`、C++ の `Player::probe` に `VGM_PLAYER_STRICT` を指定してください。全要求音源が除外されると再生は開始できません。

## ビルド

この候補版では `find_package(libvgmplay CONFIG REQUIRED)` とし、`libvgmplay_DIR` で展開先の `lib/cmake/libvgmplay` を指定してください。版番号を指定する検索では候補版を選べません。展開先の `VERSION.txt` が `1.2.0-rc.1` であることを確認してください。

CMake 3.24 以上、Ninja、C11 / C++20 コンパイラを用意します。Windows は x64 Developer PowerShell を使います。ソースのルートで実行してください。通常の構築はオフラインで完結します。

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
cmake --install build --prefix runtime
./runtime/bin/vgmplay cores --json
```

[最初の音を出す](docs/quickstart.md) では曲を用意せずに試せます。インストール先では runtime の親から実行します。デバイス出力が不要な場合は -DVGM_ENABLE_AUDIO=OFF を指定します。

- [アプリへの組込み](docs/player-api.md) · [API 一覧](docs/player-reference.md) · [WAV・シーク・観測・外部音色](docs/player-guide.md)
- [Plugin SDK](docs/plugin-sdk.md) · [形式と時刻](docs/format.md) · [Yamaha 系](docs/yamaha.md) · [設計と再生成](docs/design.md)
- [配置と再配布](docs/distribution.md) · [自作部分の MIT](LICENSE) · [第三者の通知](THIRD_PARTY_NOTICES.md) · [固定版一覧](third_party/manifest.toml)

## テスト

テスト時だけ [GoogleTest v1.17.0](https://github.com/google/googletest/tree/52eb8108c5bdec04579160ae17225d66034bd723) のコミット 52eb8108c5bdec04579160ae17225d66034bd723 を別途用意し、ルートの CMakeLists.txt が third_party/googletest/CMakeLists.txt となるように展開します。CMake はダウンロードせず、対象ファイルを照合します。

```sh
cmake -S . -B build/tests-on -G Ninja -DCMAKE_BUILD_TYPE=Release -DVGM_BUILD_TESTS=ON
cmake --build build/tests-on --parallel 4
ctest --test-dir build/tests-on --output-on-failure --no-tests=error
```

## バージョンと更新

両 CLI の `--version` とインストール先の VERSION.txt で製品版を確認できます。更新時は別の場所に展開し、動作確認後に切り替えてください。CMake の版指定検索は正式版で同じ major の要求版以上に一致します。Plugin SDK の検索版、各 ABI、SOVERSION、音源コアの版は製品版と独立です。

## 配布の対象環境

| 対応目標の下限 | CI ランナー | ビルドと実行環境 |
|---|---|---|
| Windows 10 22H2 x64 | windows-2025 | MSVC x64、対応する Visual C++ ランタイム、WASAPI |
| Ubuntu 24.04 x64 | ubuntu-24.04 | GCC、glibc、libstdc++、ALSA |
| macOS 15 ARM64 | macos-26 | Apple Clang、libc++、CoreAudio |

macOS で同じ下限を指定して再ビルドするには、初回の CMake 構成時に `-DCMAKE_OSX_DEPLOYMENT_TARGET=15.0` を追加してください。CI は macOS 26 でビルド・試験し、配布バイナリの最低 OS 指定が macOS 15.0 であることを検査します。macOS 15 と Windows 10 での動作は、それぞれ macOS 26 と Windows Server での試験だけでは確認できません。音声機器は CLI の play に必要です。配布物は Ninja の Release、VGM_DISTRIBUTION=ON、全標準コアとデバイス出力を有効にして作成します。製品版は VERSION.txt、構成と依存は sbom.cdx.json を確認してください。

1.2.0-rc.1 は配布用のコード署名・公証を行っていません。OS が警告を表示したり実行を制限したりすることがあります。同じ配布先のチェックサムだけでは配布者の本人性は確認できません。

main への push と手動 CI では同じコミットのソース ZIP、Windows ZIP、Linux と macOS の tar.gz、SHA256SUMS を14日間保存します。5ファイルを同じ場所に集め、Linux では `sha256sum -c SHA256SUMS`、macOS では `shasum -a 256 -c SHA256SUMS`、Windows では `Get-FileHash -Algorithm SHA256` で照合してください。製品版と一致するタグの push で、同一コミットの検証済み成果物を使って GitHub Release を作成します。今回の候補版タグは `v1.2.0-rc.1` です。対象の実行履歴がない場合や期限切れの場合は再ビルドします。期限内の欠落・重複や再実行回の混在は公開を停止します。その場合は同じコミットで全ジョブを再実行し、5件を揃えてください。公開済みの版は上書きしません。

## 問い合わせ・変更提案

Issue で不具合や要望を受け付けます。使用した版、OS、設定、再現手順、診断と期待結果を記載してください。共有の許諾がない曲や ROM の添付は避けてください。PR は事前に Issue で相談した変更を対象とします。変更の出典、適用ライセンス、自作部分を MIT で提供できることを明記してください。採用した変更では出典と帰属を維持します。
