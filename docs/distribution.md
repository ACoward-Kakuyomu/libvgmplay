# アプリへの配置と再配布前の確認

[English](distribution.en.md)

対象は [Player 1.6](player-reference.md) を使うアプリ。配布物には独自 MIT 音色を同梱する。既知の外部旋律は含まれない。1.2.0-rc.2 には配布用の署名・公証がない。

## 実行用の配置

| 構成 | 配置と確認 |
|---|---|
| Windows x64 | アプリの隣に bin/vgmplay.dll。lib/vgmplay.lib はビルド時のインポートライブラリ。対応する MSVC ランタイムを用意し、dumpbin /dependents で確認 |
| Linux x64 | 配布 CLI は bin から $ORIGIN/../lib の libvgmplay.so.1 を参照。自作アプリでも install RPATH と配置を合わせる。readelf -d で NEEDED と RUNPATH / RPATH を確認 |
| macOS ARM64 | macOS 26 でビルドし、最低 OS は 15.0 を指定。配布 CLI は @loader_path/../lib から libvgmplay.1.dylib を解決。otool -L と otool -l で依存と LC_RPATH を確認 |
| Static | libvgmplay::static で vgmplay_static、vgm_engine、vgm_format、vgm_samplerate、vgm_zlib を推移リンク。Player の共有ライブラリは不要。OS・C++ ランタイム、ライセンス表示は引き続き必要 |

開発時は include/vgm、lib/cmake/libvgmplay、lib の関連ファイル、Windows の DLL を同一 prefix に保持する。Unix 系ではリンク用の libvgmplay.so / libvgmplay.dylib と実体の両方を保つ。Static と Shared のうちアプリごとに一方を選ぶ。Static ではアプリ側にある別版の zlib 等との混在を避ける。

## ライセンスの適用範囲

[MIT](../LICENSE) は自作部分の条件。Shared をアプリと一緒に配る場合も、Static を組み込んで配る場合も、[第三者通知](../THIRD_PARTY_NOTICES.md) と対象コードの許諾全文・著作権表示を保持するのが本製品の配布方針。各ライセンスが要求する表示内容と、プロジェクトが選んだファイル名・配置を区別する。

| 対象 | 確認する事項 |
|---|---|
| MIT、BSD-2-Clause、BSD-3-Clause | MIT の著作権・許諾表示、BSD の著作権・条件・免責を同梱。BSD-3-Clause の対象者名を無断で推奨・宣伝に使わない |
| Zlib | 出所を偽らず、改変ソースを明示。ソース配布時に原文の表示を維持 |
| tetorica-nes | JSNES 部分の Apache-2.0 全文・帰属、変更したファイルの変更表示、FDS 部分の MIT 表示を確認。配布ソースから生成される nes_core.cpp の冒頭にも変更内容を記載。NSF 用の nsf_apu.cpp・NsfApu.cmake も対象 |
| ICU 79.1（Unicode-3.0） | Shared・Static ともに変換データの著作権表示と許諾表示を保持する。事前の書面による許可なく権利者名を宣伝に使わない |
| CLI と変換ツール | 両プレイヤーは miniaudio（MIT-0）、vgm-rhythm-rom は ace88（MIT と BSD-3-Clause）。Player 本体にこれらはリンクしない |

### GPL-2.0-only のアプリで検討する場合

[Apache Software Foundation の説明](https://www.apache.org/licenses/GPL-compatibility.html) によれば Apache-2.0 と GPLv2 は非互換。結合物を GPL-2.0-only で配布する前に NES APU / FDS を外す構成を検討する。動的リンクの選択だけで問題が解消するとは限らない。残るコード、素材、配布形態も個別に確認する。NES 無効化は GPL 互換性の保証を意味しない。

### NES を除いてビルドする

NES コアを無効にすると NSF の実行も無効になる。NSF のメタデータは引き続き取得できる。

ソースのルートで次を実行する。

```sh
cmake -S . -B build/no-nes -G Ninja -DCMAKE_BUILD_TYPE=Release -DVGM_CORE_NES=OFF
cmake --build build/no-nes --parallel 4
cmake --install build/no-nes --prefix stage-no-nes
./stage-no-nes/bin/vgmplay cores --json
./stage-no-nes/bin/vgmplay-static cores --json
```

空の prefix を使い、標準版に上書きしない。どちらも NES APU と FDS の2登録が外れ、47 ID・50コア・59登録になる。ID 0x14 の要求自体は解析できる。組込みコアだけを使う場合、厳密モードでは NES を要求する曲を再生できない。既定の互換モードでは、ほかに再生できる音源があれば NES を警告付きで除外する。NES だけの曲など、要求した音源がすべて除外される場合は、Player の open が VGM_UNSUPPORTED を返し、CLI の play / render は終了コード 3 で停止する。

構成を変更してもソースには NES と許諾文が残る。配布時は実際のリンク内容を確認する。

## 素材と通知

1. share/libvgmplay/instruments/original に YM2413 旋律・リズム・一体表と VRC7 旋律の4ファイル、MIT の LICENSE を置く。内蔵表を使用するだけならファイル読込みは不要。単独で音色を渡す場合にも許諾文を維持する。[差し替え方法](player-guide.md)を参照。
2. 既知の旋律・リズムは同梱しない。利用者が供給する素材の条件を別途確認する。
3. YM2608 の rhythm.rom、元の WAV、利用者の曲や ROM は配布物に含まれない。変換しても素材の許諾は変わらない。外部プラグインも個別に出所・許諾と信頼性を確認する。
4. ルートの [LICENSE](../LICENSE)、[THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md)、[third_party/manifest.toml](../third_party/manifest.toml) と各成分の許諾全文・著作権表示・変更表示を照合する。Static にも適用される。CLI の miniaudio、変換ツールの ace88 はそれぞれの配布に対応する表示を保持する。ヘッドレスの Player にはデバイス実装を含まない。
[既知の制限](open-issues.md)

### ace88 の上流通知

[ace88 の通知原本](../third_party/ace88/THIRD_PARTY_NOTICES.md) はエミュレータ全体を説明する。音色変換ツールは Z80 を使わないため、原本が参照する `third_party/ace88/third_party/chips/LICENSE` は含まれない。KSS の Z80 用には別途 `third_party/chips/LICENSE` を同梱する。適用される表示と許諾文は [本製品の NOTICE](../THIRD_PARTY_NOTICES.md) に収録した。
