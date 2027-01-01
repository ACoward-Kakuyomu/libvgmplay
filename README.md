# libvgmplay

[English](README.en.md)

[変更履歴](CHANGELOG.md)

libvgmplay は、チップチューンの再生とステレオ PCM レンダリングのためのクロスプラットフォーム C++20 ライブラリです。VGM や S98 の音源ログ、NSF や PSF1 のような CPU エミュレーションを使う形式、MDX・FMP・ZMD の演奏データを、共通の Player API で扱えます。

アプリケーションは C API または C++20 ラッパーを使って PCM を取得し、音声機器への出力を管理します。ライブラリは共有・静的リンクに対応します。音源コアを交換でき、[Plugin SDK](docs/plugin-sdk.md) で独自のコアを追加できます。

## 主な機能

- 再生位置のシーク、ループ、フェード、WAV 出力
- 曲情報の取得、複数曲を含むファイルからの選曲、M3U / M3U8 プレイリストの利用
- 音源別の PCM 取得、音量調整、ミュート、ソロ、レジスタ操作の観測
- 声別の発音状態・基準音程・出力ピークの取得とミュート
- PCM サンプルの識別、音程の推定、解析結果の保存と再利用（保存はアプリ側）

利用できる操作や観測項目は形式・音源コア・声の種類によって異なります。[Player API の対応表](docs/player-api.md)を参照してください。

## 対応フォーマット

| 形式 | 主な対象 | 標準構成での対応範囲 |
|---|---|---|
| VGM / VGZ | ゲーム機・アーケード・PC | VGM 1.00〜1.71、1.72 系の一部拡張、gzip 圧縮 VGM |
| S98 | 日本のレトロ PC など | 非圧縮 V3 と非圧縮 V1 の一部 |
| FMP | PC-98 | FMC 形式1〜3、YM2608、PVI2、互換モードで一部の PVI1。名前付き PVI2 で PPZ8・拡張 PDZF に対応 |
| Z-MUSIC（ZMD） | X68000 | Ver.2・Ver.3 の一部。YM2151 と ZPD による単声 ADPCM |
| MDX | X68000 | YM2151 と PDX の単声 ADPCM または PCM8 の最大8声 |
| KSS | MSX | PSG、SCC、SCC+、FMPAC（YM2413） |
| HES | PC エンジン | 内蔵 PSG |
| NSF | ファミコン / NES | NSF v1、内蔵 APU と拡張音源6種 |
| SPC | スーパーファミコン / SNES | 単体 SPC v0.30 |
| PSF1 / MiniPSF | PlayStation | BIOS 機能の一部を代替。MiniPSF の依存ファイルは明示的に指定 |

NSF では VRC6、VRC7、FDS、MMC5、N163、Sunsoft 5B を組み合わせて使えます。VGM では 1.71 までの41音源 ID と 1.72 系の追加7 ID に対応し、標準コアは計51種類です。[音源対応表](docs/core-matrix.csv)と[既知の制限](docs/open-issues.md)を確認してください。

## クイックスタート

[GitHub Releases](https://github.com/ACoward-Kakuyomu/libvgmplay/releases) から OS・CPU に合うアーカイブをダウンロードして展開します。ビルド済みパッケージならライブラリの再ビルドは不要です。[最初の音を出す](docs/quickstart.md)では、曲を用意せずに再生と WAV 保存を試せます。

### アプリケーションへの組み込み

C11 では `<vgm/player.h>`、C++20 では `<vgm/player.hpp>` を使います。CMake の構成時に `libvgmplay_DIR` を展開した `runtime/lib/cmake/libvgmplay` に設定し、アプリのターゲットを定義した後に次を追加します。

```cmake
find_package(libvgmplay CONFIG REQUIRED)
target_link_libraries(my_player PRIVATE libvgmplay::shared)
```

`my_player` はアプリのターゲット名に置き換えます。静的リンクには `libvgmplay::static` と C++ リンカーを使います。`runtime/VERSION.txt` が `1.3.0-rc.2` であることを確認してください。

### CLI で試す

`vgmplay` と `vgmplay-static` は、このライブラリを使ったリファレンス実装です。以下は `runtime` の親ディレクトリで実行する例です。ファイル名は手元のものに置き換えてください。

```sh
./runtime/bin/vgmplay info music.vgz
./runtime/bin/vgmplay play music.s98
./runtime/bin/vgmplay play music.nsf --song 2
./runtime/bin/vgmplay play playlist.m3u --song 1
./runtime/bin/vgmplay render music.spc -o output.wav
```

上の例では NSF の2曲目とプレイリストの先頭項目を再生します。`--song` は1から数えます。

CLI と C++ は互換モードが既定です。補正や音源の除外は警告され、全要求音源が除外されると再生できません。厳密に処理するには `info`、`play`、`render` に `--strict`、C++ の `Player::probe` に `VGM_PLAYER_STRICT` を指定します。C API ではモードを明示してください。

### 外部データ

- YM2413 と VRC7 は内蔵の独自 MIT 音色で再生でき、[外部音色に差し替えられます](docs/player-guide.md)。
- YM2608 のリズム ROM や YMF278B の波形 ROM は必要に応じて利用者が用意します。波形 ROM を含まない YMF278B の曲には `--opl4-rom wave.rom` で 2 MiB の ROM イメージを指定できます。[Yamaha 音源のメモリ構成](docs/yamaha.md)を参照してください。
- ZMD の ZPD、FMP の PVI、MDX の PDX と MiniPSF の依存ファイルはアプリ側で読み込んで登録します。CLI では `--resource 名前 ファイル` を使います。[Player API](docs/player-api.md)に依存解決の手順があります。

## ドキュメント

- [アプリへの組み込み](docs/player-api.md) · [API 一覧](docs/player-reference.md) · [WAV・シーク・観測の実践例](docs/player-guide.md)
- [Plugin SDK](docs/plugin-sdk.md) · [VGM の形式と時刻](docs/format.md) · [設計と再生成](docs/design.md)
- [CLI と再生設定](docs/render.md) · [配置と再配布](docs/distribution.md)

## ソースからのビルド

CMake 3.24 以上、Ninja、C11 / C++20 コンパイラを用意します。Windows は x64 Developer PowerShell を使います。ソースのルートで実行してください。通常の構築はオフラインで完結します。

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
cmake --install build --prefix runtime
./runtime/bin/vgmplay cores --json
```

CLI のデバイス出力が不要な場合は、CMake の構成時に `-DVGM_ENABLE_AUDIO=OFF` を追加します。

## テスト

テスト時だけ [GoogleTest v1.17.0](https://github.com/google/googletest/tree/52eb8108c5bdec04579160ae17225d66034bd723) のコミット 52eb8108c5bdec04579160ae17225d66034bd723 を別途用意し、ルートの CMakeLists.txt が third_party/googletest/CMakeLists.txt となるように展開します。CMake はダウンロードせず、対象ファイルを照合します。

```sh
cmake -S . -B build/tests-on -G Ninja -DCMAKE_BUILD_TYPE=Release -DVGM_BUILD_TESTS=ON
cmake --build build/tests-on --parallel 4
ctest --test-dir build/tests-on --output-on-failure --no-tests=error
```

## バージョンと更新

Player ABI は 1.7（1.0〜1.6 も利用可）、Plugin ABI は 1.0 です。開発版から更新する場合はヘッダーとバイナリをそろえて再ビルドしてください。

両 CLI の `--version` とインストール先の VERSION.txt で製品版を確認できます。更新時は別の場所に展開し、動作確認後に切り替えてください。CMake の版指定検索は正式版で同じ major の要求版以上に一致します。Plugin SDK の検索版、各 ABI、SOVERSION、音源コアの版は製品版と独立です。

## 配布の対象環境

| 対応目標の下限 | CI ランナー | ビルドと実行環境 |
|---|---|---|
| Windows 10 22H2 x64 | windows-2025 | MSVC x64、対応する Visual C++ ランタイム、WASAPI |
| Ubuntu 24.04 x64 | ubuntu-24.04 | GCC、glibc、libstdc++、ALSA |
| macOS 15 ARM64 | macos-26 | Apple Clang、libc++、CoreAudio |

macOS で同じ下限を指定して再ビルドするには、初回の CMake 構成時に `-DCMAKE_OSX_DEPLOYMENT_TARGET=15.0` を追加してください。CI は macOS 26 でビルド・試験し、配布バイナリの最低 OS 指定が macOS 15.0 であることを検査します。macOS 15 と Windows 10 での動作は、それぞれ macOS 26 と Windows Server での試験だけでは確認できません。音声機器は CLI の play に必要です。配布物は Ninja の Release、VGM_DISTRIBUTION=ON、全標準コアとデバイス出力を有効にして作成します。製品版は VERSION.txt、構成と依存は sbom.cdx.json を確認してください。

全件を照合する場合は、同じ版の4アーカイブと `SHA256SUMS` を同じディレクトリに置きます。Linux では `sha256sum -c SHA256SUMS`、macOS では `shasum -a 256 -c SHA256SUMS` で照合します。Windows では `Get-FileHash -Algorithm SHA256 <ファイル名>` の結果を対応する行と比較します。

1.3.0-rc.2 は配布用のコード署名・公証を行っていません。OS が警告を表示したり実行を制限したりすることがあります。同じ配布先のチェックサムだけでは配布者の本人性は確認できません。

## ライセンス

自作コードと独自音色は [MIT ライセンス](LICENSE) です。同梱する第三者のコードやデータにはそれぞれの利用条件が適用されます。[第三者の通知](THIRD_PARTY_NOTICES.md)と[依存関係の固定版一覧](third_party/manifest.toml)を参照してください。

## 問い合わせ・変更提案

Issue で不具合や要望を受け付けます。使用した版、OS、設定、再現手順、診断と期待結果を記載してください。共有の許諾がない曲や ROM の添付は避けてください。PR は事前に Issue で相談した変更を対象とします。変更の出典、適用ライセンス、自作部分を MIT で提供できることを明記してください。採用した変更では出典と帰属を維持します。
