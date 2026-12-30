# 設計と再生成

[English](design.en.md)

Player は合成済み PCM を pull で返す。機器出力とバッファ管理はアプリに任せる。プラグインは信頼するものだけを明示的に指定する。ファイルの時刻は 44100 tick/s で、各コアの出力を変換してからミックスする。シークはリセットから再実行するため、曲の後半では時間がかかる。C++ Player と CLI は互換モードが既定。補正や一部音源の除外は警告で確認する。

## 収録ソース

以下の `cmake/`、`generated/`、`assets/original/` はソースアーカイブ内のパスです。配布用バイナリの音色は `share/libvgmplay/instruments/original/` にあります。

[固定版一覧](../third_party/manifest.toml) の files は対象部品に関連する収録パス。アダプタと第三者部分の条件は個々の表示と [通知](../THIRD_PARTY_NOTICES.md) を確認する。GoogleTest は試験専用で別途供給する。ビルドで必要な固定入力のハッシュは cmake/Inputs.cmake にある。出典、許諾、変更差分を確認してから依存を更新する。

- generated/emu2413.c は固定版 emu2413.c の OPLL_TONE_NUM 定義から位相カウンタのコメント直前までをゼロ初期化の単一バンクに置換。符号付き左シフトを2倍の乗算に変更し、AM 位相を表長の64倍で剰余化している。
- generated/opl.cpp は固定版 ymfm_opl.cpp の YM2413 既定配列を144バイトのゼロに置換し、YM2423 節から opl_registers_base<4> の明示インスタンス化直前までを除外した。Voice 観測のため OPL リビジョン1〜3 の `operator_map` を明示的に実体化する。両生成物の再作成は cmake/FilterBanks.cmake の手順を参照。元の音色表は含めない。
- 通常ビルドでは上記の加工済みコードを使い、assets/original 内の MIT 音色から CMake が original_opll.hpp を生成する。YM2413 は旋律120バイトにリズム24バイトを続け、VRC7 は旋律120バイト。実機純正音色の復元ではない。外部指定は [利用例](player-guide.md) を参照。
- NES は cmake/Nes.cmake で固定入力を加工し、変更表示を付ける。ace88 は変換用 CLI の表示名を変更する。対象 OS や構成に依存する配布記録は実際の成果物ごとに確認する。

MSVC の配布検査用 Release ビルドでは -DVGM_DISTRIBUTION=ON で実験的な決定性オプションとパス変換を有効にする。既定は OFF。配布前に生成物のパスを別途検査する。

## リリース成果物の再利用

main への push と手動 CI では、同じコミットから作ったソース ZIP、Windows ZIP、Linux と macOS の tar.gz、SHA256SUMS を14日間保存します。製品版と一致するタグを push すると、そのコミットの検証済み成果物で GitHub Release を作成します。該当する実行履歴がない場合や保存期限が切れた場合は再ビルドします。

期限内の成果物に欠落・重複がある場合や複数の試行が混在する場合は、公開を停止します。同じコミットで全ジョブを再実行して5件をそろえてください。既存の Release は上書きしません。
