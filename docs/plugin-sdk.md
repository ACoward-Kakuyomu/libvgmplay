# ネイティブプラグイン SDK 1.0

[English](plugin-sdk.en.md)

[公開ヘッダ](../include/vgm/plugin_api.h) はVGMのデコードやホスト内部オブジェクトを要求しない。ABIは同じOS・CPU・ポインタ幅・呼出規約の間で使う。構造体は既定のCアラインメント、PCMはIEEE 754 binary32、文字列はNUL終端UTF-8。Windowsは `VGM_CALL` のcdeclと、モジュールをコンパイルする側で `VGM_PLUGIN_EXPORTS` を指定する。

## インストール済み SDK での独立ビルド

例は合成レベルを発生する診断用である。C11 の level は1モジュールに example.level と example.inverted の2コアを持つ。C++20 の example.table は値をインデックスとして256バイトの RAM 領域0を読み、初期値は番地と同じ値。コピーしたメモリは reset で初期状態に戻す。いずれも標準 PSG の8ビット書込みを受け、44.1 kHz モノラルで出力する。再生時は音量に注意する。

以下では展開先の絶対パスを prefix に設定する。CMake 3.24 以上と Ninja、C11 / C++20 コンパイラを使う。自分のプロジェクトでも `find_package(vgm_plugin_sdk 1.0 CONFIG REQUIRED)` と `target_link_libraries(my_module PRIVATE vgm::vgm_plugin_sdk)` を使用できる。ホストのライブラリにはリンクしない。

```sh
cmake -S "$prefix/share/libvgmplay/examples/level" -B c-example -G Ninja -DCMAKE_PREFIX_PATH="$prefix"
cmake --build c-example
cmake -S "$prefix/share/libvgmplay/examples/table" -B cpp-example -G Ninja -DCMAKE_PREFIX_PATH="$prefix"
cmake --build cpp-example
"$prefix/bin/vgmplay" plugin inspect "$PWD/c-example/libvgm_level.so" --json
"$prefix/bin/vgmplay" render dual.vgm -o result.wav --plugin "$PWD/c-example/libvgm_level.so" --plugin "$PWD/cpp-example/libvgm_table.so" --core sn76489:0=example.inverted --core sn76489:1=example.table
```

Windows のモジュール名は vgm_level.dll、vgm_table.dll。macOS も CMake の MODULE が生成する実際のファイル名に合わせる。指定は信頼済みの絶対パスに限る。ネイティブコードの隔離、演奏中の交換は提供しない。第三者が配布するモジュールの許諾、依存、素材の権利は提供者・利用者が別途確認する。明示選択が失敗しても別のコアに切り替えない。自動選択は標準コアのみ。ホストでの再生、seek、ループ、フェード、外部 ROM、strict / compatibility は [CLI](render.md) と [プレイヤー API](player-api.md) を参照。

## 接続、サイズ、所有権

1. ホストは `vgm_get_plugin_api` を呼び、要求するmajor、理解できるminor、`vgm_host_api_v1` の既知領域を渡す。host構造体のmajorとminorは引数と一致させる。major 1、minor 0 だけを受け付け、不一致なら NULL を返す。初版より前の開発版は同じ番号でも互換性を保証しない。移行時は正式版のヘッダーでホストとプラグインを再ビルドする。
2. `core_count` と `describe` で安定したcore IDと対応する `(chip_id, variant, capabilities)` を取得する。`core_id` は実装の識別子で、一つのモジュールが複数のdescriptorを返せる。文字列とsupport配列はモジュール所有で、ロード中有効。`version` はその `core_id` で提供する実装の版、`upstream_revision` は移植元の固定リビジョンを表す。上流revisionがない自作コアは空文字を使える。SPDX表記は別途監査する。
   組み込み標準コアは [対応表](core-matrix.csv) の `core_version` に `major.minor.patch` 形式で記録し、初版を各 `1.0.0` とする。製品版、ABI、上流版とは独立に、変更したコアだけ改版する。外部コアの版は提供者が決める。
3. `create` は選択済みcoreとインスタンス構成を受け取り、成功時に非NULLの `vgm_instance*` を返す。失敗時の出力はNULL。`get_pcm_format` を呼び、rateとroleを検証してから `advance_to`、`write`、必要時 `write_memory` を使う。
4. `reset` は生成直後の状態、時刻0、PCM先頭フレーム0に戻す。演奏中の書き込みで設定したROM/RAMを含め、reset後の再現に必要な操作はホストが先頭から再適用する。初期設定でコア内部にあるデータは生成時と同じ状態に戻す。`destroy` は作成側で所有物を解放する。すべてのインスタンスと関数参照を破棄してからモジュールを解放する。

入力の `struct_size` は提供サイズ、出力の初期値は呼び出し側の容量、成功後は実際に提供した既知サイズ。v1.0で不足した必須領域は拒否し、未知の末尾にはアクセスしない。`vgm_time_v1`、support配列要素、option配列要素は固定レイアウトで扱う。optionの要素サイズはv1.0と一致させる。予約フィールドと未定義flagsは0。作成時のconfig、options、write、memoryのポインタは呼び出し中のみ借用できる。コアが保持するデータは自身でコピーする。異なるモジュール間で割り当てたメモリを直接解放しない。

`write_memory` はROM・RAM・wavetable能力を広告する場合に必須。query_extension は任意。ほかの関数は必須。未知の広告能力は無視し、未知の必須能力を条件にした選択は失敗する。各対応行はサンプル精度かサイクル精度の一方を明示する。descriptorの能力だけでチップ固有のポート・領域・variantすべてを使えるとは判断しない。

## 識別子と構成

| 対象 | v1.0の定義 |
|---|---|
| `chip_id`, `variant`, `instance_index` | Plugin ABI 1.0 は `00`〜`2F`。variant 0は標準、非0はチップ別。定数がある場合はヘッダの `VGM_VARIANT_*`。インスタンスは0または1。 |
| `clock_hz`, `required_caps` | 初期クロックHzと必須能力マスク。クロックは正の整数。 |
| `VGM_CONFIG_VGM_VERSION` | 形式の版を表す整数。例としてVGM 1.71は `0x171`。 |
| `VGM_CONFIG_CHIP_FLAGS` | chip別のヘッダ由来の構成フラグ。variantと別に扱う。 |
| `VGM_CONFIG_NATIVE_RATE_HINT_HZ` | 初期ネイティブ出力の整数Hz。任意ヒントとして渡せる。必須指定で利用不能なら失敗する。 |
| `VGM_OPTION_REQUIRED` | 未認識の必須キーは `VGM_UNSUPPORTED`。任意キーは無視できる。同じキーは重複させない。 |
| `VGM_WRITE_REG` / `PORT` / `MMIO` | レジスタ、ポート、メモリマップ書き込み。`port`、`address`、`value`、`width_bits` の意味はチップの契約に従う。 |
| `VGM_WRITE_STEREO` / `BANK` / `CLOCK` | ステレオマスク、バンク制御、クロックHz。利用しないフィールドは0。 |
| `VGM_REGION_ROM` / `RAM` / `WAVETABLE` | 領域種別と `region_id` の組で識別する。`image_size` と `address` はバイト単位。`byte_count` がゼロの場合を除きデータが必要。転送は領域内に収める。DecoderのDataBankは別の所有物。未供給領域の扱いは機種に依存する。 |
| 能力ビット | `REG8/16`、`PORT`、`PACKED`、`MMIO`、メモリ種別、`BANK`、`RUNTIME_CLOCK`、`STEREO_MASK`、`STEREO`、`MULTI_OUTPUT`、`TIMING_SAMPLE/CYCLE`。数値はヘッダの `VGM_CAP_*` に従う。 |
| `channel_roles` | 先頭 `channels` 件を `MONO`、`LEFT`、`RIGHT`、`FM`、`SSG`、`ADPCM_A`、`ADPCM_B`、`AUX` から記入する。残りは `UNUSED` に設定する。ホストは先頭 `channels` 件だけを検証し、残りは参照しない。 |

## PCMとエラー

`rate_num/rate_den` は両方非ゼロの固定有理数で、1〜16チャネル。クロック変更を広告するコアは内部タイマとサイクルに反映しながら、そのPCMレートを維持する。`vgm_time_v1` は44,100 ticks/sの整数tickと `frac / 2^32` tick。`advance_to(t)` はフレーム区間 `[前回出力済み数, floor(t × rate / 44100))` を生成する。続く操作は現在時刻で適用され、次の該当サンプルより前に反映される。同時刻の書き込みは呼び出し順。同時刻のadvanceは出力なし、時刻の逆行はエラー。

`emit` は同期・非再入で、対象インスタンスのAPIへ再入しない。渡すデータはフレーム単位のインターリーブで、ポインタはコールバック中のみ有効。`first_frame` は0から連続する。ホストは小さな時間区間でadvanceし、連番、容量、有限性を確認する。1.0を超える有限値はミックス前に保持する。インスタンスを操作するrenderスレッドは一つで、他のインスタンスと状態を共有しない。

| Status | 意味 |
|---|---|
| `VGM_OK` | 成功 |
| `VGM_INVALID_ARGUMENT` | サイズ、境界、時刻、引数などが不正 |
| `VGM_UNSUPPORTED` | variant、必須機能、命令、出力roleなどを処理できない |
| `VGM_OVERFLOW` | 時刻・フレーム等が表現範囲外 |
| `VGM_OUT_OF_MEMORY` | 必要な割り当てに失敗 |
| `VGM_CORE_ERROR` | インスタンスの内部処理エラー |
| `VGM_SINK_ERROR` | PCMを受理できない |
| `VGM_FAILED_INSTANCE` | 先行エラーでインスタンスが失敗状態 |

任意拡張の照会・呼出しで状態変更前に入力を拒否した場合（`VGM_INVALID_ARGUMENT` または `VGM_UNSUPPORTED`）は状態を保ち、同じインスタンスで続行できる。通常の `write`、`write_memory`、`advance_to` の失敗には適用しない。内部エラー、例外、PCM sink の失敗など状態を保証できない場合も、`reset` 成功または `destroy` のみ許可する。 例えば拡張の音色転送で NULL・長さ違いは `VGM_INVALID_ARGUMENT`、既知の機種違い・二重登録・順序違反は `VGM_UNSUPPORTED`。登録済みの音色は変化しない。

エラーより前に渡したPCMは取り消されないため、再試行では直前のadvanceを繰り返さず、reset後にホストが再生や出力の基点を作り直す。C++モジュールとC++ホストのコールバックは、境界で例外をstatusに変換する。

外部モジュールは信頼済みの絶対パスで指定する。登録内容は vgmplay plugin inspect で確認できる。詳細は [CLI の使い方](render.md) を参照。

## 標準アダプタ

`emu76489` は標準 variant のみ。VGM_CONFIG_CHIP_FLAGS の下位16ビットは feedback、
続く8ビットは shift、次の8ビットは sn_flags。省略時は 9/16/0。Sega PSG は feedback 9、shift 16 で sn_flags の bit 1（出力反転）と bit 2（GG stereo 無効、左右同一）だけを許す。
PSSJ-3 は 0x05100022（feedback 0x22、shift 16、flags 5）。周期0は1024、左右同一。
REG の address/port は 0、GG stereo は STEREO の port 6。非トーンの継続バイトは
ラッチを維持して低4ビットを書き直す。上流が周波数配列の範囲外へ書くのを避ける。
追加設定は feedback/shift が 0x03/15、0x06/16、0x0C/17、または bit 4 を立てた 0x22/16（白色ノイズ XNOR）。これらは sn_flags の bit 0（周期0を1024）、1、2、3（内部8分周を解除）を組み合わせられる。その他のビットは未対応。指定の帰還・幅を保ち、0x06/16 を補正しない。
clock/16（bit 3 ありは clock/2）の各境界で1回進め、左右の整数出力を32768で除す。サンプル精度。

標準 YM2413 の第一コアは `emu2413`、第二は `ymfm.opll`。両者とも 共有音色を使用する。REG port 0、clock/72 で旋律とリズムを
加算し32768で除した mono。左右はホストで同じ値にする。
両標準コアは VGM_CAP_ROM を宣言する。Player のモード0で既知旋律を明示した場合は create と各 reset の後、レジスタ書込みや時刻進行の前に write_memory で `ym2413-melody.bin` を1回転送する。region_kind は VGM_REGION_ROM、region_id・flags・address は0、image_size と byte_count は120、CRC32 は 0x24F644DD。部分転送や二重転送は不可。コアがコピーし、明示供給されたリズム24バイトと組み合わせる。ホストは同じ ID と能力の動的版にも転送する。他の ID にこの契約は適用しない。既知旋律は CC BY-SA。Player の内蔵音色は MIT で、下記の任意拡張で転送する。
VRC7（VGM_VARIANT_VRC7、1）は emu2413 のみ。Player のモード0で既知旋律を指定した場合は同じ転送契約で `vrc7-melody.bin`（CRC32 0x939C2E88）を用い、FM 6声だけを出力する。リズムと第7〜9声の書込みは無効。既知旋律は同梱しない。外部素材の利用条件は [配布条件](distribution.md) を参照。

`ymfm.opn2` は標準 YM2612、PORT 0/1、clock/144、stereo。直接 DAC と
サンプル境界のタイマを扱う。reset は DAC ラッチも含めて再構築する。
整数出力を32768で除す。無発音時の DAC 直流成分 (504/32768) も保持する。
同じ ID の variant 1（YM3438）は 専用の生成処理 を使い、無発音時の直流成分はゼロ。
[音程の根拠](https://jppass.jp/mdtracer/ym2612-technical-notes/) は
clock/144 × FNUM × 2^(block−1) / 2^20（倍率1）。

AY 系は VGM 種別 0x00 は標準、0x10 は VGM_VARIANT_YM2149、それ以外は 0x100 + 種別を使用する。emu2149 は AY8914（種別04、variant 0x104）も扱う。A0 は AY8910 順、08〜0A の bit 5〜4 は 0 で固定音量、1〜3 で包絡線の索引を 2〜0 ビット右シフトする。

## OKIM6258 と OKIM6295

CHIP_FLAGS は 6258 では 0x94（標準コアは bit 2 にかかわらず4ビット再生）、6295 では pin 7（0 または 1）。B7/B8 は REG8、port 0 を使う。標準 6258 は 01 の最新値を下位ニブル復号時に取り込み、次の上位まで保持する。08〜0B は Hz のリトルエンディアン表現で 0B で確定し、0C は 6258 の分周選択または 6295 の pin 7。これらには RUNTIME_CLOCK が必要。SDK から直接 Hz を渡す CLOCK は幅32、port・address は0。6295 の 0E〜13 は BANK が必要な REG8。ROM 領域0を使用する。

- 0E が0なら 0F で通常の 256 KiB バンクを選ぶ。非ゼロなら NMK112 として 10〜13 で4窓の 64 KiB ページ番号を指定する。
- 0E の bit 7 が1の場合は先頭 1 KiB を 256 バイトずつに分割し、10〜13 の対応するページの同じ位置にある表を参照する。例えば 11 が 0C のとき、論理番地 0x108 は 0xC0108 に対応する。
- 各設定はインスタンス別に保持し、reset でゼロに戻す。再生中の変更は次のニブル読出しから反映する。使用中の論理範囲が ROM から外れる変更は拒否する。

MultiPCM の B5 は REG8、C3 は BANK（port 0、address が窓選択、width_bits 16、value が64 KiB 単位のオフセット）。

uPD7759 の B6 は REG8、port 0。variant 0 は master（ROM 領域0、03 の128 KiB 切替に BANK が必要）、1 は slave（02 に順次データ供給）。00 はリセット、01 は master で立下り、slave で立上り開始。供給期限は DRQ から21クロックまたは次の消費時刻の早い方。

K054539 は D3 の15ビットアドレスを REG8 の address に保持し port 0、データ幅8とする。0x95 を CHIP_FLAGS に渡す。ROM は領域0、リバーブ RAM は内部で管理し 0x22E のバンク選択と 0x22D の書込みで操作する。

### C140 の variant と番地

0x96 と同じ System 2 = 0、System 21 = 1、ASIC219 = 2 を使用する。D4 は REG8 の address に instance bit を除く15ビットを格納する。

### C352

E1 の address は instance を除く15ビットのレジスタ番号、port 0、width_bits 16。必須 CHIP_FLAGS は 0xD6 を4倍した分周値（4〜1020 の4の倍数）。前左・前右・後左・後右を LEFT / RIGHT / LEFT / RIGHT の順で出力する。ホストは左右別に前後を等倍加算する。

### ES5503

D5 は port 0、REG8、E1 データブロックは RAM 領域0（128 KiB）。必須 CHIP_FLAGS にヘッダ 0xD4 の出力数を渡す。標準コアは 1（MONO）、2・4・8（LEFT / RIGHT の組）を扱い、PCM は入力 / 24 で固定する。

### ES5505 / ES5506

ID 25（16進）の標準が ES5505、variant 1 が ES5506。必須 CHIP_FLAGS は左右ペア数（1〜4 / 1〜6）。BE・D6 ともに REG、port 0、バイト番地で、幅は8・16。D6 は偶数番地から上位バイトを先に使う。0x40〜7F は BANK も必要な声別オフセット（2 MiB 単位）。0x90 は ROM 領域0〜1 / 0〜3。8ビット素材はホストで上位に展開済み。リトルエンディアンのバイト列として渡す。

## ABI 1.0 と VGM 1.72

1.0 は 0x29〜0x2F に Mikey、K007232、K005289、MSM5205、MSM5232、BSMT2000、ICS2115 を順に割り当てる。0x30 以上は範囲外。無効な行があればホストはモジュール全体を拒否する。

laoo.mikey は標準 variant、REG8、port 0、入力クロック上限16 MHz、clock/16 のステレオ。0x40 命令の番地上位ビットは instance、残り7ビットが番地。00〜1F の奇数タイマー、20〜3F の4声、40〜43 の減衰、44 と50の左右設定に対応。偶数タイマーは音声に接続されない。その他の番地は未対応。出力レジスタへの直接書込みと明示した DAC stream の双方を扱う。

## ABI 1.0 の拡張取得

- ホストは vgm_plugin_api_v1 全体（64 bit で96バイト）を要求する。拡張がない場合も末尾の query_extension 欄を含め、NULL にする。拡張なしで通常再生できる。
- Core::query_extension(id, major, minor, out) は対応するインスタンスに対して問い合わせる。ID と版は各拡張のもの。未知 ID・未対応 major は VGM_UNSUPPORTED。出力引数自体が NULL の場合は VGM_INVALID_ARGUMENT。失敗時の出力は NULL。成功時の関数表はプラグイン所有でインスタンス生存中のみ使用可能。ホストは各表の版・サイズと使用する関数を確認する。拡張は通常再生の選択条件に加えない。

## VGM_EXT_VOICE 1.0

query_extension(instance, VGM_EXT_VOICE, 1, 0, &table) が VGM_OK の場合に限り vgm_voice_api_v1 として参照する。major 1、予約値0、1.0 の全長以上を確認し、末尾の未知領域は無視する。count と info は必須。列挙 index は0から count 未満。voice_id はインスタンス内で一意、reset・モード切替でも不変。出力バス番号と独立し、声数は VGM_MAX_CHANNELS に制限されない。name はインスタンス生存中有効な UTF-8。group はコア内の分類番号で、標準では0、NES の FDS と OPN の SSG は1。YM2610 などでは列挙添字と ID は異なる。info.kind は基本種別。

- 状態取得と消音は独立した能力。観測専用の声は VGM_VOICE_INFO_STATE のみを宣言できる。音高を一つに定められない場合は VGM_VOICE_FREQUENCY を外す。基準 Hz と発音・キー状態の有効性は別に判定する。SCC のように周期指定で波形の進行が止まる場合、キー指定が残っていても周波数は無効にする。Player 1.1 の [pitch](player-reference.md) は正の有効な Hz を音階に変換する。結合時も ID を維持し、未提供の項目だけを valid_fields から外す。POKEY の連結下位や HuC6280 の変調元は音高が無効でもゲート・音量を返す。リズム切替などで変わる現在の種別は state.kind で示す。
- VGM_VOICE_INFO_MUTE には get_mute と set_mute が必要。0 と1のみ。ABI が扱う値は実効 mute。ホストが solo と合成する。設定は reset でも保持する。複数の声に順次設定する場合、途中で拒否されても先に成功した設定は残る。ホストが一括変更を必要とする場合は再生を破棄する。
- VGM_VOICE_INFO_STATE には state が必要。出力構造体は呼出前に struct_size を設定する。time と kind は常時有効。valid_fields の ACTIVE と KEY_ON はそれぞれゲート状態とキー指示を0か1で示す。FREQUENCY は非負有限の基準 Hz、PAN は bit 0 が左、bit 1 が右。INSTRUMENT は音色番号、POSITION と LEVEL の単位は[対応表](player-api.md) に従う。未提供の値を推定しない。呼出しはインスタンスを進めず、副作用を伴うレジスタ読取りを行わない。
- この拡張の欠落や不適合だけで通常再生の候補から除外しない。能力がなければ VGM_UNSUPPORTED。範囲外の index・voice_id、NULL、容量不足は VGM_INVALID_ARGUMENT。所有権、非再入、例外禁止は再生 API と共通。

emu2149、mame.scc、mame.huc6280 は実装版 1.3.0 から各声の消音に対応する。状態とピークの ID は共通。消音は発振後、声別ピーク測定と加算の前に行う。共有する包絡線・ノイズ・波形・変調は維持する。外部実装では各声の能力を個別に確認する。

NSF の同期 NES APU:0 は Player が同じ操作を提供する内部トラックであり、プラグインとして列挙されない。同期拡張の宣言により声 ID に欠番が生じる。VRC7 と 5B は通常の別トラック。[Player の対応表](player-api.md) に測定位置と ID を示す。

## VGM_EXT_PCM_VOICE 1.0

周期性・信頼度・補正の保存はこの拡張の責務に含めない。完全な素材を取得できるとき、[Player](player-reference.md) が明示要求で推定する。コアは速度や推定値を Voice の基準周波数として報告しない。

任意拡張 ID 4。既存の Voice 1.0 で VGM_VOICE_PCM を列挙し、同じ voice_id で state と copy の両方を提供する。従来の Plugin 表・Voice 表の長さは不変。query_extension が未対応なら通常再生を維持する。表はインスタンスに属し、major 1・予約値0・全長以上と両関数を確認する。

- state(instance, id, &out) は struct_size を受け、voice に通常の Voice 状態とコア時刻を返す。trigger は再発音ごと、material は素材が変わり得るときに更新する。速度だけの変更では世代を変えない。ホストは通知有効時に適用命令の直後に両世代を比較する。命令間だけで発生する自律的な短音は対象外。
- copy(instance, id, offset, count, out) は origin からの相対範囲を補間・音量・位相反転前の int16_t に転記する。符号付き8ビットは256倍。RF の符号絶対値は bit 7 が正で大きさを256倍。C140 圧縮と ASIC219 μ-law は各コアの復号値、MultiPCM 12ビットは左詰め。無効 ID・範囲は VGM_INVALID_ARGUMENT、素材なし・参照不能は VGM_UNSUPPORTED。失敗時は部分転記しない。
- [状態フラグ・照会票の寿命](player-reference.md) に従う。状態取得も転記も再生状態を進めない。速度を VGM_VOICE_FREQUENCY に入れない。

## ABI 1.0 のレイアウト

Windows x64、Linux x64、macOS ARM64 の既定アラインメント。値はバイト単位。各フィールドはヘッダの宣言順。vgm_status は符号付き32ビット、関数ポインタと不透明な vgm_instance へのポインタは8バイト。Plugin ABI と任意の Voice・OPLL・PCM Voice・Voice Peak 拡張は、それぞれ同一 major 内で既存の配置と意味を維持する。PCM Voice と Voice Peak は製品版 1.1.0 で追加した。対応機種、観測精度、消音位置は保証対象外。

| 型 | サイズ | 整列 | オフセット |
|---|---:|---:|---|
| vgm_time_v1 | 16 | 8 | 0, 8, 12 |
| vgm_write_v1 | 32 | 4 | 0, 4, 8, 12, 16, 20, 24, 28 |
| vgm_memory_v1 | 48 | 8 | 0, 4, 8, 12, 16, 24, 32, 40 |
| vgm_config_option_v1 | 24 | 8 | 0, 4, 8, 12, 16 |
| vgm_chip_config_v1 | 48 | 8 | 0, 4, 8, 12, 16, 24, 32, 40, 44 |
| vgm_chip_support_v1 | 16 | 8 | 0, 4, 8 |
| vgm_core_descriptor_v1 | 56 | 8 | 0, 4, 8, 16, 24, 32, 40, 48 |
| vgm_pcm_format_v1 | 88 | 8 | 0, 4, 8, 16, 24 |
| vgm_host_api_v1 | 16 | 4 | 0, 4, 8, 12 |
| vgm_plugin_api_v1 | 96 | 8 | 0, 4, 8, 12, 16, 24, 32, 40, 48, 56, 64, 72, 80, 88 |
| vgm_voice_info_v1 | 32 | 8 | 0, 4, 8, 12, 16, 24 |
| vgm_voice_state_v1 | 64 | 8 | 0, 4, 8, 24, 28, 32, 36, 40, 48, 56, 60 |
| vgm_voice_api_v1 | 56 | 8 | 0, 4, 8, 12, 16, 24, 32, 40, 48 |
| vgm_pcm_voice_state_v1 | 144 | 8 | 0, 4, 8, 12, 16, 80, 88, 96, 104, 112, 120, 128, 136 |
| vgm_pcm_voice_api_v1 | 32 | 8 | 0, 4, 8, 12, 16, 24 |
| vgm_peak_info_v1 | 88 | 8 | 0, 4, 8, 12, 16, 80 |
| vgm_voice_peak_v1 | 96 | 8 | 0, 4, 8, 12, 16, 24, 32 |
| vgm_peak_api_v1 | 56 | 8 | 0, 4, 8, 12, 16, 24, 32, 40, 48 |
| vgm_opll_melody_api_v1 / vgm_opll_rhythm_api_v1 | 24 | 8 | 0, 4, 8, 12, 16 |

## T6W28

mame.t6w28 は SN76489 の variant 2。CHIP_FLAGS は 0x00100006。REG8 と PORT を要求し、VGM_WRITE_PORT の address 0、8 bit、port 1 が 0x50、port 0 が 0x30。物理コアはステレオ1個、ネイティブレートは clock / 16。両側に既存の独立型外部コアを明示した場合は従来の instance ごとの契約を維持する。

## K007232（0x2A）

1.72 の 41 は REG8、94 ブロックは ROM 領域0。ポート0の番地10〜13（16進）は声0左右、声1左右の順で音量を設定する。14・15 は各声の128 KiB 単位のバンク番号。直接書込みと DAC stream とも REG8 に加え BANK 能力を要求する。1F に05・0Bを書くと対応する声を再発音する。標準コア mame.k007232 は clock/128、ステレオ。発音中にバンク番号が変わり、直後の最初の読出しが宣言済み ROM 内の未供給位置なら旧音だけを停止する。

## K005289（0x2B）

1.72 の 42 は PACKED 能力、VGM_WRITE_REG、port 0、幅12ビット。番地00/01は各声の音量・波形、02/03は周期のラッチ、04/05は次回の再ロード値を更新する。C3 は RAM 能力、VGM_REGION_RAM の領域0。転送の image_size は16ビット番地空間の65536で、実際の PROM には 0x000〜0x1FF の範囲で書き込む。標準コア mame.k005289 は音量が非ゼロの声が未供給位置を参照するとエラーを返す。PCM は clock/4、モノラル。

## MSM5205（0x2C）

VGM 1.72 の F0 bit 31 は MSM6585（variant 1、標準コア未対応）。MSM5205 は variant 0。CHIP_FLAGS は D7 の値をゼロでも必須指定し、bit 0〜1 の値 0/1/2/3 は順に /96、/48、/64、外部 VCK、bit 2 は0で3ビット、1で4ビット。上位ビットは予約。標準コア mame.msm5205 はモノラルの固定 PCM。入力 1 MHz 以下は等倍、1 MHz 超〜2 MHz は2クロック平均で入力の半分。2 MHz 超はホスト上限外。組込み版の PC Engine 向け DATA 同期は 互換処理で、外部 ABI には追加しない。

REG8 能力、port 0、VGM_WRITE_REG。直接命令32の幅は4ビット、DAC stream は8ビットで1バイト1書込み。番地0は RESET、1は DATA、2は外部 VCK、4は分周、5はビット幅。DATA は書込み時の幅で保持し、立下りから6クロック後に取り込む。取込み前は直前の出力を保持し、境界に到達した時点で復号して次の PCM に反映する。初回 DATA 前は無音。

## MSM5232（0x2D）

F4 の単一クロックで両群を駆動する。標準 variant 0、REG8、port 0、VGM_WRITE_REG、幅8。43 の番地 bit 7 は instance。00〜07 は GF と PD、08・09 はアタック、0A・0B は減衰、0C・0D は群制御。GF=0 では PD を保持する。1E・1F は群別 TA7630P 音量（下位4ビット、既定15）。10〜1A と20〜23 は未対応。

`native.msm5232` はモノラル、入力 /16、1 µF 固定。PD=00〜54 は音程、7F は近似ノイズ。組込み版の互換モードだけで減衰時の連続キーオンを再トリガし 5F をノイズに割り当てる。専用 ABI や追加オプションはない。revision は外部音量部分の MAME 固定版で、本体は自作 MIT。

## BSMT2000（0x2E）

standard、F8 クロック、REG16 | ROM | STEREO | TIMING_SAMPLE。C9 の番地 bit 7 は instance。残り7ビットを port 0 の VGM_WRITE_REG に渡し、後続2バイトは BE16 を復元した数値で渡す。95 は VGM_REGION_ROM、region_id=0 の部分転送。64 KiB ごとのバンクをそのまま使う。SDK reset では ROM を再供給する。

`pinmame.bsmt2000` は初期モード1。番地7F は上位バイト0、下位バイト0/1/5/6/7 で再初期化し ROM を保持。順に12/11/12/8/9声、内部周期998/1002/1016/772/832入力クロック。PCM 出力は常に入力 /128 の左右2本で、0 は左右同値。初回の右音量指定まで左音量を両側に使う。補間なし、rate 0800h で内部更新ごとに1バイト進む。0/1 では番地77で声1が声0を変調する。圧縮声、試験モード、未定義の特殊操作は VGM_UNSUPPORTED。

## ICS2115（0x2F）

standard、FC クロック、REG8 | ROM | STEREO | TIMING_SAMPLE。44 aa dd の aa bit 7 は instance。下位7ビットを port 0 の VGM_WRITE_REG の address とし、1 でレジスタ選択、2 で下位、3 で上位を順に即時反映する。ほかのポートは未対応。4F 下位は有効声数で剰余を取って声を選ぶ。96 は VGM_REGION_ROM、region_id=0 の部分転送。最大16 MiB、11 上位の下位4ビットで 1 MiB の窓を選ぶ。reset 後は再供給が必要。

`mame.ics2115` は初期32声。0E 上位の下位5ビット＋1 を N とし、進行中の周期終了後に次の周期長を 32N クロックに設定する。32クロック間隔の保持値を2回平均し、入力 /64 の左右2本を出す。8ビット PCM でも音量包絡の終端を処理する。発音に必要な未供給 ROM の参照はエラー。タイマー・IRQ 設定は受理するが割込みを発生させない。

## 任意の旋律拡張 1.0

Plugin ABI 1.0 のテーブル長は変わらない。上記の write_memory は標準表用。CLI の明示旋律は既知表も含めて任意旋律として扱う。内蔵旋律または任意旋律の転送には query_extension(instance, VGM_EXT_OPLL_MELODY, 1, 0, &table) を使用する。非対応なら VGM_UNSUPPORTED。成功時の vgm_opll_melody_api_v1 はプラグイン所有、インスタンスの生存中有効。major 1、reserved 0、1.0 の全長以上と load 非 NULL を要求する。create・reset の直後、通常の転送と排他的に load(instance, bytes, 120) を1回呼ぶ。データは呼出中のみ借用しコアがコピーする。音色番号1〜15の順に各8バイト。既知の他機種用表を拒否する。コアの license_spdx に外部音色は含めない。

YM2413 のリズムには query_extension(instance, VGM_EXT_OPLL_RHYTHM, 1, 0, &table)（ID 3）を使う。vgm_opll_rhythm_api_v1 の版・寿命・検証は旋律と同じ。create / reset 後、旋律の転送前に load(instance, bytes, 24) を一度だけ呼ぶ。BD、HH/SD、TOM/CYM の順に各8バイト。部分転送・再設定は不可。reset で消去し、seek で再供給する。未供給で 0x0E bit 5 を立てると両組込みコアは VGM_UNSUPPORTED を返す。VRC7 にリズムは送らない。Player は有効なリズム拡張にだけ内蔵リズムを送る。拡張なしでも既知旋律の ROM 転送は可能。明示指定時に拡張がなければ失敗する。

## 任意拡張 Voice Peak 1.0

Voice と独立して実装できる。Voice が未対応でもピークのみを列挙してよい。各モードで ID を安定させ、結合声はバスごとに符号付きで合成してから絶対値を取る。無効な測定と値ゼロを区別する。[対応例と測定位置](player-api.md#voice-peak)を参照。

Plugin 1.0 の query_extension で VGM_EXT_VOICE_PEAK（5）、major 1、minor 0 を照会する。vgm_peak_api_v1 の count、info、enable、read、clear は [Player 側](player-reference.md) のハンドルとキーを instance に置き換えた形。表と名称はインスタンス生存中有効。既存 Voice と同じ声は同じ ID を使う。測定経路は VGM_PEAK_DIRECT、共用効果を除く直達音のみなら VGM_PEAK_DRY_ONLY。バス順・役割は get_pcm_format に合わせる。

reset で有効設定を維持し区間をゼロから再開する。end は emit 済みの標本数。無効時は begin = end。clear や有効化時の端数クロックは次の完成標本に含める。復元不能で最初の1標本を除外した場合だけ begin を1進めて VGM_PEAK_SKIPPED_FIRST を付ける。空・無効・分離不能は valid_mask = 0。有効値は有限かつ非負で bus_mask の範囲内。観測のためにコアを二重に進めない。
