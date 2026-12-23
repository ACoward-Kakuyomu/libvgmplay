# 変更履歴

[English](CHANGELOG.en.md)

新しい版から順に記載します。導入と更新は [README](README.md) を参照してください。

## 1.0.1

- macOS ARM64 のビルド・試験環境を macOS 26 に移し、配布バイナリの最低 OS 指定は 15.0 に維持します。
- 組込み [Yamaha コア](docs/yamaha.md) の音量バランスを修正しました。SSG の振幅は 1.0.0 と比べて YM2203 で25%、YM2608 で50%になります。FM・ADPCM・リズム、YM2610/B、外部コアの音量は変わりません。
- **更新時の注意**　SSG を使う曲の PCM 出力が変わります。VGM 内の音量指定は引き続き適用されます。アプリ側でも SSG を下げている場合は、補正が重なるため設定を見直してください。
- Player・Plugin ABI 1.0 の互換性に関する説明と第三者の帰属表示を改善しました。配布物に含まれないテスト専用依存の通知を除きました。API・ABI の変更はありません。

## 1.0.0

- 初版。VGM / VGZ の再生とステレオ PCM 生成に対応し、Shared・Static ライブラリ、Player C API 1.0、C++20 ラッパー、Plugin SDK 1.0 を提供します。
- VGM 1.71 までの41音源 ID と 1.72 系の追加7 ID に対応します。[音源別の制限](docs/open-issues.md)もご確認ください。
- 再生・WAV 出力用 CLI と YM2608 リズム ROM 変換ツールを同梱します。
- YM2413 の旋律・打楽器と VRC7 の旋律には独自の MIT 音色を内蔵しています。[外部音色の指定方法](docs/player-guide.md)に従って差し替えられます。
- C++ の `Player::probe` と CLI の info / play / render は互換モードが既定です。厳密な解析には `VGM_PLAYER_STRICT` または `--strict` を指定します。C API ではモードを明示します。
- 一部の音源が除外された場合は警告付きで続行します。要求した音源がすべて除外された場合、Player の open は VGM_UNSUPPORTED を返し、play / render は終了コード 3 で停止します。
