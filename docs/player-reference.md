# Player 1.0 リファレンス

[English](player-reference.en.md)

[初回再生](quickstart.md) ・ [組込み手順](player-api.md) ・ [実践例](player-guide.md)

C11 は [player.h](../include/vgm/player.h)、C++20 は [player.hpp](../include/vgm/player.hpp) を使う。共通型は [plugin_api.h](../include/vgm/plugin_api.h) にある。下表は呼出し順で並べた。C の整数はヘッダーの固定幅型、文字列は NUL 終端 UTF-8。添字はすべて0から始まる。

## 入口・寿命・エラー

製品 1.0.0 以降、同じ OS・CPU・呼出規約では、同一 major の Player C ABI の後方互換性を維持する。初版より前の開発版は同じ番号でも互換性を保証しない。移行時は正式版のヘッダーとライブラリをそろえて再ビルドする。

`vgm_get_player_api(major, minor)` は VGM_PLAYER_MAJOR、VGM_PLAYER_MINOR（1, 0）で呼ぶ。vgm_get_player_api_fn は動的ロード用の同じ関数ポインタ型。major または minor 不一致は NULL。旧 DLL が旧表を返す場合にも備え、major == 1、minor == 0、struct_size >= sizeof(vgm_player_api_v1) を使用前に確認する。公開関数とコールバックは VGM_CALL（Windows では __cdecl）。関数表は読み取り専用でアンロードまで有効。Player と Plugin の版交渉は独立。

vgm_player は不透明。1曲・1所有スレッドにつき1つ用意し、すべて破棄後にライブラリを解放する。入力文字列とバイト列は呼出し中保持。出力文字列は借用なので次の操作までにコピーする。構造体はヘッダーの標準配置でゼロ初期化し、struct_size を持つ入出力はその型の sizeof を設定する。1.0 の型より短い領域、必須ポインタの NULL、無効な状態・添字・列挙値は原則 VGM_INVALID_ARGUMENT。成功するまで出力を読まない。

| vgm_status | 意味と対応 |
|---|---|
| VGM_OK (0) | 成功。必要に応じて警告を列挙する |
| VGM_INVALID_ARGUMENT (1) | 入力破損、設定、サイズ、手順を確認 |
| VGM_UNSUPPORTED (2) | 版・命令・コア・能力・Voice の対応を確認 |
| VGM_OVERFLOW (3) | 長さ・音量・処理量・RIFF の上限を確認 |
| VGM_OUT_OF_MEMORY (4) | 確保失敗。ハンドルを破棄し入力や上限を見直す |
| VGM_CORE_ERROR (5) | コア処理・音色・内部失敗。診断を保存し破棄する |
| VGM_SINK_ERROR (6) | WAV 出力先の失敗。途中のファイルは未完成 |
| VGM_FAILED_INSTANCE (7) | Plugin 側の状態。Player 1.0 は専用の戻り値として使用しない |

C には例外を返さない。ハンドル操作に失敗したら次の操作の前に last_error を読む。defaults、create、件数取得、warning、last_error 自身の成否は直接の戻り値で判断する。生成・再生途中の失敗で巻き戻しは保証しない。失敗時も destroy が必要。

C++ の `vgm::Player` は構築時に版・サイズを確認して生成し、デストラクタで破棄する。コピー不可、ムーブ構築可。移動元は破棄のみ。版不一致は std::runtime_error、操作失敗はその派生の vgm::PlayerError。what() は説明、diagnostic() は診断のコピーで message は例外の寿命まで有効。PlayerError(vgm_player_diagnostic) は説明を複製し、message が NULL なら空文字列を使う。pull の奇数要素数・UINT32_MAX を超える tap 数は std::invalid_argument。C++ でもコールバック内から例外を送出しない。

## 関数表

C 欄では表を指す api-> を省略した。p はハンドル、& は呼出側の出力先。件数と destroy 以外の戻り値は vgm_status。C++ は同名メソッドから p と出力先を省略し、出力先の値を返す。値を返さない操作は void。例外は表中に示す。

| C の呼出し | C++ の結果・既定値 | 挙動、引数の条件 |
|---|---|---|
| create(&p) | Player() | 空の登録簿を持つ。確保失敗では p は NULL |
| destroy(p) | ~Player() | 戻り値なし。NULL 可。生成側に解放を任せる |
| defaults(&limits, &options) | limits() と options() が各構造体を返す | 片方は NULL 可。両方 NULL は不可 |
| add_standard(p) | void | open 前に組込みを一度登録。重複登録に注意。minimal は実コアなし |
| load(p, path) | void | open 前に信頼する絶対パスからネイティブモジュールを実行。無効な版・記述子・重複 ID、ロード無効構成で失敗し得る |
| core_count(p) | uint64_t | 登録した対応組の総数。NULL は0 |
| core(p, index, &core) | vgm_player_core | index は core_count 未満。1コアが複数行を持つ |
| probe(p, bytes, mode, limits) | probe(span<const uint8_t>, mode = VGM_PLAYER_COMPAT, limits = nullptr) | VGM/VGZ をメモリから検証。成功は1回。C では VGM_PLAYER_STRICT または VGM_PLAYER_COMPAT を明示。limits が NULL なら既定。入力は復帰後解放可 |
| info(p, &info) | vgm_player_info | probe 成功後。再生可否は open で判定 |
| chip(p, index, &chip) | vgm_player_chip | index は info.chip_count 未満。コア不要 |
| choose(p, key, id, from_config) | choose(key, id, config = false) | open 前。空でないコア ID。0 は直接指定、1 は設定由来。優先順は instance 直接、instance 設定、全 instance 直接、全 instance 設定、自動。各枠の重複不可。明示指定の不一致は自動代替しない |
| initial_gain(p, key, gain) | void | open 前にインスタンス別の有限・非負の線形係数を設定。再指定で更新 |
| required_bank(p, &bank) | uint32_t | probe と登録・選択後に差し替え対象を照会。外部ファイルは不要。VGM_PLAYER_NO_BANK、VGM_PLAYER_YM2413、VGM_PLAYER_VRC7 のいずれか。OPNA は別途指定 |
| open(p, options) | open() または open(const vgm_player_options&) | probe 後に1回成功可。NULL は既定。選択・音色・レート・ループ条件を検査し、必要な素材をコピー。全要求音源が除外されると VGM_UNSUPPORTED。次の open まで warning で各理由を確認できる。要求自体がない曲は対象外 |
| warning_count(p) | uint64_t | 曲の警告と再生警告の合計。NULL・解析前は0 |
| warning(p, index, &diag) | vgm_player_diagnostic | index は warning_count 未満。曲の警告が先 |
| last_error(p, &diag) | PlayerError::diagnostic() | 戻り値は照会の成否。直前の操作結果は diag.status |

以下は open 成功後に使う。位置や長さはステレオの片側1サンプルずつを1フレームとする。

| C の呼出し | C++ の結果・既定値 | 挙動、引数の条件 |
|---|---|---|
| position(p, &pos) | vgm_player_position | 生成位置を取得。デバイスが消費した位置はアプリで管理 |
| pull(p, stereo, capacity_frames, &frames, taps, tap_count) | pull(span<float>, span<const vgm_player_tap> = {}) → size_t | 正の容量、左右交互で容量の2倍の float を用意。C++ の span は float 数。実フレーム数は容量以下で、成功かつ0で終了。tap_count が0なら taps は NULL 可 |
| seek(p, frame) | void | 同期的に先頭から再生成。途中キャンセル不可。終端まで、上限 INT64_MAX。範囲外は位置維持。制御値は保持される |
| seek_seconds(p, seconds) | void | 有限・非負の秒数 × rate の小数部を切り捨てて seek |
| track(p, index, &track) | vgm_player_track | index は position.track_count 未満。採用したトラックだけを列挙 |
| control(p, key, field, value) | void | VGM_PLAYER_GAIN は有限・非負、VGM_PLAYER_MUTE と VGM_PLAYER_SOLO は0か1。未知のトラックは失敗。複数ソロ可、ミュート優先 |
| observe(p, fn, user) | void | 同期通知先を設定。fn が NULL なら解除。seek の再実行も通知 |
| voice_count(p, key, &count) | uint32_t | 指定トラックの声数。非対応は VGM_UNSUPPORTED |
| voice(p, key, index, &voice) | vgm_player_voice | index は voice_count 未満。制御には返された id を使う。声一覧を取得できた場合、状態取得・制御で未知の id は VGM_INVALID_ARGUMENT、既知の声の未対応機能は VGM_UNSUPPORTED |
| voice_state(p, key, id, &state) | vgm_voice_state_v1 | 状態対応の声だけ。未知 ID、非対応、無効な状態で失敗 |
| voice_control(p, key, id, field, value) | voice_control(key, id, field, bool) | MUTE / SOLO に0か1。声単位の GAIN は不可。ソロは同じチップ内の全声をミュート制御できる場合のみ |
| write_wav(p, format, sink, user) | void | VGM_PLAYER_S16 または VGM_PLAYER_F32。現在位置から有限の残りを RIFF に出力。無期限、非対応形式、4 GiB 級のサイズ超過、出力失敗を診断。S16 は範囲内に制限、F32 は過大値を保持 |

## 構造体とコールバック

- vgm_player_key の chip は VGM_CHIP_*、instance は0または1。choose のみ VGM_PLAYER_ALL_INSTANCES を許す。
- vgm_player_bytes の data は先頭、size はバイト数。probe は有効なポインタが必須。任意の音色は size が0なら省略。
- vgm_player_limits は input と decoded が各256 MiB、gd3 が1 MiB、banks が256 MiB、memory が2 GiB。commands は16000000命令、same_tick は1000000命令、stream_writes は 2^30 回。上限超過は診断される。シークでもストリーム書込みのセッション累計は戻らない。
- vgm_player_options の rate は既定48000 Hz（8000〜192000、コアと SRC 比にも依存）。quality は VGM_PLAYER_SINC、試験用は VGM_PLAYER_LINEAR。master_gain は open 時に固定（再生中の調整は [GUI の例](player-guide.md) を参照）、既定は1、fade_seconds は0、両方とも有限・非負。フェードは末尾に適用される。
- loop_mode は VGM_PLAYER_AUTO で曲の設定を使う。VGM_PLAYER_REPEAT は repeats（既定0）を追加周回数とする。VGM_PLAYER_UNBOUNDED はループ点必須。limit_ticks は44100 Hz 単位の上限、0は制限なし。無期限時は終端フェードと WAV 不可。
- opll_melody と vrc7_melody は各120バイト、opll_rhythm は24バイト、opna_rhythm は8192バイト。既定はすべて空。OPNA 素材は YM2608 の曲に限る。required_bank は YM2413 / VRC7 用。OPNA は [chip の照会例](player-guide.md) を参照。check_crc が1で opna_crc32 を照合する。両方の既定は0。旋律の固定 CRC 検査は独立。
- vgm_player_info は version（ヘッダーの BCD 整数。0x150 は 1.50、0x171 は 1.71）、ヘッダーの declared_ticks / declared_loop、計測した ticks / loop_ticks、chip_count、gd3[11]。info 成功時の11要素はすべて非 NULL の UTF-8 文字列で、タグなし・空欄は空文字列。GD3 の順は曲名・ゲーム・システム・作曲者の各英語と日本語、日付、作成者、注記。
- vgm_player_chip は key、variant、clock_hz、required_caps。vgm_player_core は chip、variant、external（外部なら1）、capabilities、id、version、revision、license。`core` と `track` の `core.version` は各実装の版、`revision` は Plugin の `upstream_revision`（上流の固定リビジョン、自作では空の場合あり）。組み込み標準コアの版は [対応表](core-matrix.csv) の `core_version` に対応し、製品版・ABI・上流版とは独立している。
- vgm_player_track は key、core、clock_hz、required_caps、selection（VGM_PLAYER_DEFAULT、CLI_INSTANCE、CONFIG_INSTANCE、CLI_CHIP、CONFIG_CHIP。各定数に VGM_PLAYER_ 接頭辞）、channels、ネイティブ Hz の分数 rate_num / rate_den、gain、mute、solo。channels は出力バス数。
- vgm_player_position は rate、次の frame、累積 play_tick、曲内 file_tick、completed_loops、fading、ended、track_count、直近のシーク後からの peak。has_total が0なら total_frames は UINT64_MAX。
- vgm_player_diagnostic は status、message。has_source のとき offset（元データ位置）、tick、order、has_chip のとき key、has_opcode のとき opcode が有効。
- vgm_player_tap は key、point（VGM_PLAYER_BEFORE / VGM_PLAYER_AFTER はトラック制御前後）、samples、capacity_frames。容量は pull の要求以上。マスターと全 tap の領域を分ける。
- vgm_player_voice は id、name、kind、group、capabilities、mute、solo。VGM_VOICE_INFO_MUTE と VGM_VOICE_INFO_STATE で能力を判別する。[対応範囲](player-api.md) はコアごとに異なる。
- vgm_voice_state_v1 は time、kind と valid_fields。VGM_VOICE_ACTIVE / KEY_ON / FREQUENCY / PAN / INSTRUMENT / POSITION / LEVEL の各ビットに対して active、key_on、frequency_hz、pan_mask、instrument、sample_position、level が有効。無効な値を0として表示しない。
- vgm_player_observer は void (user, event)。vgm_player_event は time、file_tick、offset、source_tick、order、key、variant、stream（DAC 由来）、replay（シーク再実行）。write と memory が共に NULL のリセット通知では以前の表示を破棄する。
- vgm_time_v1 は tick と frac（2^-32 tick 単位）。vgm_write_v1 は kind、port、address、value、width_bits、flags。vgm_memory_v1 は region_kind、region_id、flags、image_size、address、byte_count、bytes。reserved は予約。時刻は秒換算時に44100で割る。
- vgm_player_sink は vgm_status (user, bytes, size)。size はバイト数。全量受領時だけ VGM_OK、それ以外は失敗を返す。両コールバックとも同期・再入禁止。user は通知登録中または WAV 呼出し中保持し、借用データはコールバック中だけ読む。

## チップと variant の表示名

判定には chip と variant の両方を使う。例えば variant 1 はチップ 01 では VRC7、02 では YM3438。番号だけで判別できない。instance は別に表示する。配布例の share/libvgmplay/examples/guide/chip_names.hpp をインクルードすると次のように使える。

```cpp
auto requested = player.chip(i);
auto label = guide::chip_name(requested.key.chip, requested.variant);
```

採用後は track(i).core の chip と variant を使う。未知の組は Unknown なので元の数値も表示する。表の ID は16進、variant は 0x 付きのみ16進。定数欄は VGM_VARIANT_ に続く名前。— は専用定数なし。「標準」は標準配布での登録有無。実際の選択には要求能力も関係する。[能力表](core-matrix.csv) と core_count() / core(i) を参照。

| ID | チップ | variant | 定数 | 表示例 | 標準 |
|---|---|---|---|---|---|
| 00 | SN76489 | 0 | STANDARD | SN76489 | 有 |
| 00 | SN76489 | 1 | SN76496 | SN76496 | 無 |
| 00 | SN76489 | 2 | T6W28 | T6W28 | 有 |
| 01 | YM2413 | 0 | STANDARD | YM2413 | 有 |
| 01 | YM2413 | 1 | VRC7 | VRC7 | 有 |
| 02 | YM2612 | 0 | STANDARD | YM2612 | 有 |
| 02 | YM2612 | 1 | YM3438 | YM3438 | 有 |
| 03 | YM2151 | 0 | STANDARD | YM2151 | 有 |
| 04 | SegaPCM | 0 | STANDARD | SegaPCM | 有 |
| 05 | RF5C68 | 0 | STANDARD | RF5C68 | 有 |
| 06 | YM2203 | 0 | STANDARD | YM2203 | 有 |
| 07 | YM2608 | 0 | STANDARD | YM2608 | 有 |
| 08 | YM2610 | 0 | STANDARD | YM2610 | 有 |
| 08 | YM2610 | 1 | YM2610B | YM2610B | 有 |
| 09 | YM3812 | 0 | STANDARD | YM3812 | 有 |
| 0A | YM3526 | 0 | STANDARD | YM3526 | 有 |
| 0B | Y8950 | 0 | STANDARD | Y8950 | 有 |
| 0C | YMF262 | 0 | STANDARD | YMF262 | 有 |
| 0D | YMF278B | 0 | STANDARD | YMF278B | 有 |
| 0E | YMF271 | 0 | STANDARD | YMF271 | 有 |
| 0F | YMZ280B | 0 | STANDARD | YMZ280B | 有 |
| 10 | RF5C164 | 0 | STANDARD | RF5C164 | 有 |
| 11 | PWM | 0 | STANDARD | PWM | 有 |
| 12 | AY8910 | 0 | STANDARD | AY8910 | 有 |
| 12 | AY8910 | 1 | YM2149 | YM2149 | 有 |
| 12 | AY8910 | 0x101 | AY8912 | AY8912 | 無 |
| 12 | AY8910 | 0x102 | AY8913 | AY8913 | 無 |
| 12 | AY8910 | 0x103 | AY8930 | AY8930 | 無 |
| 12 | AY8910 | 0x104 | — | AY8914 | 有 |
| 12 | AY8910 | 0x111 | YM3439 | YM3439 | 無 |
| 12 | AY8910 | 0x112 | YMZ284 | YMZ284 | 無 |
| 12 | AY8910 | 0x113 | YMZ294 | YMZ294 | 無 |
| 13 | Game Boy | 0 | STANDARD | Game Boy | 有 |
| 14 | NES APU | 0 | STANDARD | NES APU | 有 |
| 14 | NES APU | 1 | NES_FDS | NES APU + FDS | 有 |
| 15 | MultiPCM | 0 | STANDARD | MultiPCM | 有 |
| 16 | uPD7759 | 0 | STANDARD | uPD7759 master | 有 |
| 16 | uPD7759 | 1 | — | uPD7759 slave | 有 |
| 17 | OKIM6258 | 0 | STANDARD | OKIM6258 | 有 |
| 18 | OKIM6295 | 0 | STANDARD | OKIM6295 | 有 |
| 19 | SCC | 0 | STANDARD | SCC | 有 |
| 19 | SCC | 1 | SCC_PLUS | SCC+ | 有 |
| 1A | K054539 | 0 | STANDARD | K054539 | 有 |
| 1B | HuC6280 | 0 | STANDARD | HuC6280 | 有 |
| 1C | C140 | 0 | C140_SYSTEM2 | C140 System 2 | 有 |
| 1C | C140 | 1 | C140_SYSTEM21 | C140 System 21 | 有 |
| 1C | C140 | 2 | ASIC219 | ASIC219 | 有 |
| 1D | K053260 | 0 | STANDARD | K053260 | 有 |
| 1E | POKEY | 0 | STANDARD | POKEY | 有 |
| 1F | QSound | 0 | STANDARD | QSound | 有 |
| 20 | SCSP | 0 | STANDARD | SCSP | 有 |
| 21 | WonderSwan | 0 | STANDARD | WonderSwan | 有 |
| 22 | VSU | 0 | STANDARD | VSU | 有 |
| 23 | SAA1099 | 0 | STANDARD | SAA1099 | 有 |
| 24 | ES5503 | 0 | STANDARD | ES5503 | 有 |
| 25 | ES5505 | 0 | STANDARD | ES5505 | 有 |
| 25 | ES5505 | 1 | ES5506 | ES5506 | 有 |
| 26 | X1-010 | 0 | STANDARD | X1-010 | 有 |
| 27 | C352 | 0 | STANDARD | C352 | 有 |
| 28 | GA20 | 0 | STANDARD | GA20 | 有 |
| 29 | Mikey | 0 | STANDARD | Mikey | 有 |
| 2A | K007232 | 0 | STANDARD | K007232 | 有 |
| 2B | K005289 | 0 | STANDARD | K005289 | 有 |
| 2C | MSM5205 | 0 | STANDARD | MSM5205 | 有 |
| 2C | MSM5205 | 1 | — | MSM6585 | 無 |
| 2D | MSM5232 | 0 | STANDARD | MSM5232 | 有 |
| 2E | BSMT2000 | 0 | STANDARD | BSMT2000 | 有 |
| 2F | ICS2115 | 0 | STANDARD | ICS2115 | 有 |

AY 系は種別 0 が標準、0x10 が YM2149、その他は 0x100 + 種別。表外の種別や YM2151 の variant 1 に標準の再生保証はない。PSSJ-3 は SN76489 の variant 0 に含まれる。

## open の音色指定（1.0）

旋律と打楽器の音色は `open` のオプションで指定する。

標準コアは未指定部分に自作 MIT 音色を使う。差し替える場合は required_bank に従い YM2413 は opll_melody、VRC7 は vrc7_melody だけに番号1〜15の順で各8バイト、計120バイトを渡す。melody_mode は0（既定）で明示した旋律だけ既知 CRC、1で任意旋律。既知の反対機種の表は拒否する。内容の破損は任意表では検出できない。

YM2413 の opll_bank に144バイトを渡すと、先頭120を任意旋律、末尾24をリズムとして使用する。既定は空。指定時は melody_mode を0、opll_melody、vrc7_melody、opll_rhythm を空にする。opna_rhythm は併用可能。

YM2413 の opll_rhythm は空（既定）または24バイト。BD、HH/SD、TOM/CYM の順に各8バイト。旋律を省略してリズムだけ変更できる。VRC7 への指定は禁止。全素材は open 中にコピーし両インスタンスとシークで再利用する。機種・状態・長さ・必須引数・モードの不備は VGM_INVALID_ARGUMENT。拡張非対応は VGM_UNSUPPORTED、不正な拡張表やコアによる拒否は VGM_CORE_ERROR。詳細は last_error を参照。
