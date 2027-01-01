# Player 1.7 リファレンス

[English](player-reference.en.md)

以下の音源キーは Player 1.7 の値です。1.6 は[音源 ID の移行方法](player-api.md)を参照してください。

[初回再生](quickstart.md) ・ [組込み手順](player-api.md) ・ [実践例](player-guide.md)

C11 は [player.h](../include/vgm/player.h)、C++20 は [player.hpp](../include/vgm/player.hpp) を使う。共通型は [plugin_api.h](../include/vgm/plugin_api.h) にある。下表は呼出し順で並べた。C の整数はヘッダーの固定幅型、文字列は NUL 終端 UTF-8。添字はすべて0から始まる。

## 入口・寿命・エラー

製品 1.0.0 以降、同じ OS・CPU・呼出規約では、同一 major の Player C ABI の後方互換性を維持する。初版より前の開発版は同じ番号でも互換性を保証しない。移行時は正式版のヘッダーとライブラリをそろえて再ビルドする。

`vgm_get_player_api(major, minor)` は現行表なら (1, 6) を指定する。動的ロードには vgm_get_player_api_fn を使う。(1, 0) には minor 0 で last_error までの旧表（対応64ビット環境で248バイト）を返す。(1, 1) は volume と pitch まで（264バイト）、(1, 2) は pcm まで（272バイト）、(1, 3) は peaks まで（280バイト）、(1, 4) は open_with_opl4_rom まで（288バイト）、(1, 5) は format_info まで（296バイト）、(1, 6) は nsf_mix まで（344バイト）。他の版は NULL。使用前にポインタ、要求した major・minor と要求版の表サイズ以上の struct_size を確認する。公開関数とコールバックは VGM_CALL（Windows では __cdecl）。関数表は読み取り専用でアンロードまで有効。Player と Plugin の版交渉は独立。

vgm_player は不透明。1曲・1所有スレッドにつき1つ用意し、すべて破棄後にライブラリを解放する。入力文字列とバイト列は呼出し中保持。出力文字列は借用なので次の操作までにコピーする。構造体はヘッダーの標準配置でゼロ初期化し、struct_size を持つ入出力はその型の sizeof を設定する。指定した型より短い領域、必須ポインタの NULL、無効な状態・添字・列挙値は原則 VGM_INVALID_ARGUMENT。成功するまで出力を読まない。

| vgm_status | 意味と対応 |
|---|---|
| VGM_OK (0) | 成功。必要に応じて警告を列挙する |
| VGM_INVALID_ARGUMENT (1) | 入力破損、設定、サイズ、手順を確認 |
| VGM_UNSUPPORTED (2) | 版・命令・コア・能力・Voice の対応を確認 |
| VGM_OVERFLOW (3) | 長さ・音量・処理量・RIFF の上限を確認 |
| VGM_OUT_OF_MEMORY (4) | 確保失敗。ハンドルを破棄し入力や上限を見直す |
| VGM_CORE_ERROR (5) | コア処理・音色・内部失敗。診断を保存し破棄する |
| VGM_SINK_ERROR (6) | WAV 出力先の失敗。途中のファイルは未完成 |
| VGM_FAILED_INSTANCE (7) | Plugin の失敗状態、または生成・シーク失敗後のピーク操作（有効化・無効化、クリア、取得）。復旧後に再試行する |

C には例外を返さない。ハンドル操作に失敗したら次の操作の前に last_error を読む。defaults、create、件数取得、warning、last_error 自身の成否は直接の戻り値で判断する。生成・再生途中の失敗で巻き戻しは保証しない。失敗時も destroy が必要。

C++ の `vgm::Player` は構築時に版・サイズを確認して生成し、デストラクタで破棄する。コピー不可、ムーブ構築可。移動元は破棄のみ。版不一致は std::runtime_error、操作失敗はその派生の vgm::PlayerError。what() は説明、diagnostic() は診断のコピーで message は例外の寿命まで有効。PlayerError(vgm_player_diagnostic) は説明を複製し、message が NULL なら空文字列を使う。pull の奇数要素数・UINT32_MAX を超える tap 数は std::invalid_argument。C++ でもコールバック内から例外を送出しない。

## 関数表

C 欄では表を指す api-> を省略した。p はハンドル、& は呼出側の出力先。件数と destroy 以外の戻り値は vgm_status。C++ は同名メソッドから p と出力先を省略し、出力先の値を返す。値を返さない操作は void。例外は表中に示す。

| C の呼出し | C++ の結果・既定値 | 挙動、引数の条件 |
|---|---|---|
| create(&p) | Player() | 空の登録簿を持つ。確保失敗では p は NULL |
| destroy(p) | ~Player() | 戻り値なし。NULL 可。生成側に解放を任せる |
| defaults(&limits, &options) | limits() と options() が各構造体を返す | 片方は NULL 可。両方 NULL は不可 |
| add_standard(p) | void | open 前に組込みを一度登録。重複登録に注意。登録対象はビルド設定による |
| load(p, path) | void | open 前に信頼する絶対パスからネイティブモジュールを実行。無効な版・記述子・重複 ID、ロード無効構成で失敗し得る |
| core_count(p) | uint64_t | 登録した対応組の総数。NULL は0 |
| core(p, index, &core) | vgm_player_core | index は core_count 未満。1コアが複数行を持つ |
| probe(p, bytes, mode, limits) | probe(span<const uint8_t>, mode = VGM_PLAYER_COMPAT, limits = nullptr) | VGM/VGZ と 1.5 以降の非圧縮 S98 V3・限定 V1 をメモリから検証。1.6 から KSS・HES・NSF v1・SPC・PSF1（MiniPSF 含む）・MDX・FMP・ZMD にも対応。成功は1回。C では VGM_PLAYER_STRICT または VGM_PLAYER_COMPAT を明示。limits が NULL なら既定。入力は復帰後解放可 |
| format_info(p, &out) | format_info() | 1.5 追加。probe 成功後に vgm_player_format_info をコピー。struct_size を設定。未解析・NULL・短い出力は VGM_INVALID_ARGUMENT。format は VGM_PLAYER_FORMAT_VGM（1、VGZ 含む）または VGM_PLAYER_FORMAT_S98（2）。Player 1.6 から VGM_PLAYER_FORMAT_KSS（3）、VGM_PLAYER_FORMAT_HES（4）、VGM_PLAYER_FORMAT_NSF（5）、VGM_PLAYER_FORMAT_SPC（6）、VGM_PLAYER_FORMAT_PSF1（7、単体・MiniPSF、BIOS 代替は InitHeap・setjmp・HookEntryInt の一部、ChangeClearPAD(0)、ChangeClearPAD(1)、ChangeClearRCnt(2,0)、ChangeClearRCnt(3,0)、ChangeClearRCnt(3,1)、CD 未初期化時の A0/72、空の通常例外入口での SYS(01h/02h)、SPU 完了イベントの登録・有効化など。互換モードの限定的な起動補正は [Player API](player-api.md) 参照）、VGM_PLAYER_FORMAT_MDX（8）、VGM_PLAYER_FORMAT_FMP（10）、VGM_PLAYER_FORMAT_ZMD（11）にも対応。ZMD の版は 0x20 または 0x30。FMP の版は FMC 直後の生値。format_version は VGM の BCD 値、S98 の整数版、KSS・HES・MDX は0、NSF v1 と PSF1 は1、SPC v0.30 は30。NSF の内部番号は0始まり。NSF の拡張フラグは下位6ビットの全組合せに対応し、上位2ビットの指定は probe で拒否する。実行無効時も情報取得と一覧の照合は可能。reserved は0。借用データなし |
| info(p, &info) | vgm_player_info | probe 成功後。再生可否は open で判定 |
| chip(p, index, &chip) | vgm_player_chip | index は info.chip_count 未満。コア不要 |
| volume(p, index, &volume) | volume(index) → vgm_player_volume | 1.1 追加。probe 成功後、chip と同じ添字。コア登録や open は不要。 |
| choose(p, key, id, from_config) | choose(key, id, config = false) | open 前。空でないコア ID。0 は直接指定、1 は設定由来。優先順は instance 直接、instance 設定、全 instance 直接、全 instance 設定、自動。各枠の重複不可。明示指定の不一致は自動代替しない |
| initial_gain(p, key, gain) | void | open 前にインスタンス別の有限・非負の線形係数を設定。再指定で更新 |
| required_bank(p, &bank) | uint32_t | probe と登録・選択後に差し替え対象を照会。外部ファイルは不要。VGM_PLAYER_NO_BANK、VGM_PLAYER_YM2413、VGM_PLAYER_VRC7 のいずれか。OPNA は別途指定 |
| open(p, options) | open() または open(const vgm_player_options&) | probe 後に1回成功可。NULL は既定。選択・音色・レート・ループ条件を検査し、必要な素材をコピー。全要求音源が除外されると VGM_UNSUPPORTED。次の open まで warning で各理由を確認できる。要求自体がない曲は対象外 |
| `open_with_opl4_rom(p, options, rom, expected_crc32)` | `open(options, rom, expected_crc32 = std::nullopt)` | 1.4 追加。`open` と同じく `probe` 成功後に1回成功可。[YMF278B 用 ROM](yamaha.md)（`vgm_player_bytes`、C++ は `std::span<const uint8_t>`）と期待 CRC32 を呼出し中だけ借用。C では options が NULL なら既定値、expected_crc32 が NULL なら照合を省略。サイズ不正、ROM データが NULL、対象なし、曲内 0x84 との競合、CRC 不一致は `VGM_INVALID_ARGUMENT`。互換モードでも YMF278B を除外せず、`VGM_CAP_ROM` を持つ適合コアがない場合や ROM 転送を拒否された場合は `VGM_UNSUPPORTED` |
| warning_count(p) | uint64_t | 曲の警告と再生警告の合計。NULL・解析前は0 |
| warning(p, index, &diag) | vgm_player_diagnostic | index は warning_count 未満。曲の警告が先 |
| last_error(p, &diag) | PlayerError::diagnostic() | 戻り値は照会の成否。直前の操作結果は diag.status |

次の呼び出しには probe・open が不要。PCM 表で再生中の声を扱う場合と Voice Peak 表の各関数を呼ぶ場合は open が必要。

| C の呼出し | C++ の結果・既定値 | 挙動、引数の条件 |
|---|---|---|
| `pcm(1, 0)` | `identify_copy`、`pcm_state`、`analyze_pcm` ほか下記参照 | 1.2 追加。PCM 用の借用表を返す。未対応版は NULL |
| `peaks(1, 0)` | `peak_count`、`peak_info`、`enable_peaks`、`voice_peak`、`clear_peaks` | 1.3 追加。Voice Peak 用の借用表を返す。未対応版は NULL |
| `pitch(p, &state, a4_hz, &out)` | `pitch(state, a4_hz = 440.0)` → vgm_player_pitch | 1.1 から。取得済みの状態を十二平均律に変換。probe・open 不要。再生位置は変化しない |

以下は open 成功後に使う。位置や長さはステレオの片側1サンプルずつを1フレームとする。

| C の呼出し | C++ の結果・既定値 | 挙動、引数の条件 |
|---|---|---|
| position(p, &pos) | vgm_player_position | 生成位置を取得。デバイスが消費した位置はアプリで管理 |
| pull(p, stereo, capacity_frames, &frames, taps, tap_count) | pull(span<float>, span<const vgm_player_tap> = {}) → size_t | 正の容量、左右交互で容量の2倍の float を用意。C++ の span は float 数。実フレーム数は容量以下で、成功かつ0で終了。tap_count が0なら taps は NULL 可 |
| seek(p, frame) | void | 同期的に再生成。PSF1・MiniPSF は利用可能な保存点から再開し、それ以外は先頭から再実行。途中キャンセル不可。終端まで、上限 INT64_MAX。KSS・HES・NSF・SPC・PSF1 は先頭から600秒まで。特に PSF1 は再生成に時間がかかるため、音声コールバックや UI スレッドからの呼出しは避ける。範囲外は位置維持。制御値は保持される |
| seek_seconds(p, seconds) | void | 有限・非負の秒数 × rate の小数部を切り捨てて seek |
| track(p, index, &track) | vgm_player_track | index は position.track_count 未満。採用したトラックだけを列挙 |
| control(p, key, field, value) | void | VGM_PLAYER_GAIN は有限・非負、VGM_PLAYER_MUTE と VGM_PLAYER_SOLO は0か1。未知のトラックは失敗。複数ソロ可、ミュート優先 |
| observe(p, fn, user) | observe(fn, user = nullptr) → void | 同期通知先を設定。fn が NULL なら解除。seek の再実行も通知 |
| voice_count(p, key, &count) | uint32_t | 指定トラックの声数。非対応は VGM_UNSUPPORTED |
| voice(p, key, index, &voice) | vgm_player_voice | index は voice_count 未満。制御には返された id を使う。声一覧を取得できた場合、状態取得・制御で未知の id は VGM_INVALID_ARGUMENT、既知の声の未対応機能は VGM_UNSUPPORTED |
| voice_state(p, key, id, &state) | vgm_voice_state_v1 | 状態対応の声だけ。未知 ID、非対応、無効な状態で失敗 |
| voice_control(p, key, id, field, value) | voice_control(key, id, field, bool) | MUTE / SOLO に0か1。声単位の GAIN は不可。ソロは同じチップ内の全声をミュート制御できる場合のみ |
| write_wav(p, format, sink, user) | void | VGM_PLAYER_S16 または VGM_PLAYER_F32。現在位置から有限の残りを RIFF に出力。無期限、非対応形式、4 GiB 級のサイズ超過、出力失敗を診断。S16 は範囲内に制限、F32 は過大値を保持 |

## 構造体とコールバック

- MDX の PCM8 は VGM_PLAYER_PCM8（0x102）、instance 0 を使用。Player 専用でプラグインのチップ ID やチップ配列の添字には使えません。
- FMP の名前付き PPZ8 バンクは Player 専用の VGM_PLAYER_PPZ8（0x103）、instance 0 を使用。プラグイン ID や配列の添字には使えません。
- vgm_player_key の chip は VGM_CHIP_*、instance は0または1。choose のみ VGM_PLAYER_ALL_INSTANCES を許す。SPC は VGM_PLAYER_S_DSP、PSF1 は VGM_PLAYER_SPU を使い、ともに instance は0。
- vgm_player_bytes の data は先頭、size はバイト数。probe は有効なポインタが必須。任意の音色は size が0なら省略。
- vgm_player_limits は input と decoded が各256 MiB、gd3 が1 MiB、banks が256 MiB、memory が2 GiB。commands は16000000命令、same_tick は1000000命令、stream_writes は 2^30 回。上限超過は診断される。シークでもストリーム書込みのセッション累計は戻らない。
- vgm_player_options の rate は既定48000 Hz（8000〜192000、コアと SRC 比にも依存）。quality は VGM_PLAYER_SINC、試験用は VGM_PLAYER_LINEAR。master_gain は open 時に固定（再生中の調整は [GUI の例](player-guide.md) を参照）、既定は1、fade_seconds は0、両方とも有限・非負。フェードは末尾に適用される。
- loop_mode は VGM_PLAYER_AUTO で曲の設定を使う。VGM_PLAYER_REPEAT は repeats（既定0）を追加周回数とする。VGM_PLAYER_UNBOUNDED はループ点必須。limit_ticks は44100 Hz 単位の上限、0は制限なし。無期限時は終端フェードと WAV 不可。
- opll_melody と vrc7_melody は各120バイト、opll_rhythm は24バイト、opna_rhythm は8192バイト。YM2413 は一体形式の opll_bank（144バイト）も指定できる。バッファの既定はすべて空。melody_mode は既定0（既知の旋律の CRC を照合）、任意の120バイト旋律には1を指定する。OPNA 素材は YM2608 の曲に限る。required_bank は YM2413 / VRC7 用。OPNA は [chip の照会例](player-guide.md) を参照。check_crc が1で opna_crc32 を照合する。両方の既定は0。旋律の固定 CRC 検査は独立。
- vgm_player_info は version（ヘッダーの BCD 整数。0x150 は 1.50、0x171 は 1.71）、ヘッダーの declared_ticks / declared_loop、計測した ticks / loop_ticks、chip_count、gd3[11]。info 成功時の11要素はすべて非 NULL の UTF-8 文字列で、タグなし・空欄は空文字列。GD3 の順は曲名・ゲーム・システム・作曲者の各英語と日本語、日付、作成者、注記。
- vgm_player_chip は key、variant、clock_hz、required_caps。vgm_player_core は chip、variant、external（外部なら1）、capabilities、id、version、revision、license。`core` と `track` の `core.version` は各実装の版、`revision` は Plugin の `upstream_revision`（上流の固定リビジョン、自作では空の場合あり）。組み込み標準コアの版は [対応表](core-matrix.csv) の `core_version` に対応し、製品版・ABI・上流版とは独立している。
- vgm_player_track は key、core、clock_hz、required_caps、selection（VGM_PLAYER_DEFAULT、CLI_INSTANCE、CONFIG_INSTANCE、CLI_CHIP、CONFIG_CHIP。各定数に VGM_PLAYER_ 接頭辞）、channels、ネイティブ Hz の分数 rate_num / rate_den、gain、mute、solo。channels は出力バス数。
- vgm_player_position は rate、次の frame、累積 play_tick、曲内 file_tick、completed_loops、fading、ended、track_count、直近のシーク後からの peak。has_total が0なら total_frames は UINT64_MAX。
- vgm_player_diagnostic は status、message。has_source のとき offset（元データ位置）、tick、order、has_chip のとき key、has_opcode のとき opcode が有効。
- vgm_player_tap は key、point（VGM_PLAYER_BEFORE / VGM_PLAYER_AFTER はトラック制御前後）、samples、capacity_frames。容量は pull の要求以上。マスターと全 tap の領域を分ける。
- vgm_player_voice は id、name、kind、group、capabilities、mute、solo。VGM_VOICE_INFO_MUTE と VGM_VOICE_INFO_STATE で能力を判別する。[対応範囲](player-api.md) はコアごとに異なる。
- vgm_voice_state_v1 は time、kind と valid_fields。VGM_VOICE_ACTIVE / KEY_ON / FREQUENCY / PAN / INSTRUMENT / POSITION / LEVEL の各ビットに対して active、key_on、frequency_hz、pan_mask、instrument、sample_position、level が有効。無効な値を0として表示しない。
- vgm_player_observer は void (user, event)。vgm_player_event は time、file_tick、offset、source_tick、order、key、variant、stream（DAC 由来）、replay（シーク再実行）。write と memory が共に NULL のリセット通知では以前の表示を破棄する。CPU 由来の書込みで入力位置が不明なら offset は UINT64_MAX。source_tick は書込み時の整数仮想 tick、order は0始まりの書込み実行順。
- vgm_time_v1 は tick と frac（2^-32 tick 単位）。vgm_write_v1 は kind、port、address、value、width_bits、flags。vgm_memory_v1 は region_kind、region_id、flags、image_size、address、byte_count、bytes。reserved は予約。時刻は秒換算時に44100で割る。
- vgm_player_sink は vgm_status (user, bytes, size)。size はバイト数。全量受領時だけ VGM_OK、それ以外は失敗を返す。両コールバックとも同期・再入禁止。user は通知登録中または WAV 呼出し中保持し、借用データはコールバック中だけ読む。

## ファイル音量と組込みコアの参考倍率

vgm_player_volume.struct_size を設定する。結果は値だけで借用ポインタはない。添字範囲外、probe 前、出力不足・NULL、合成倍率が非有限なら VGM_INVALID_ARGUMENT。成功は VGM_OK。

- raw_modifier は 0x7C の生値。modifier は変換した指数（0〜192 はそのまま、193 は −64、194 以上は 256 を引く）。master = 2^(modifier / 32)。
- main と ssg は各インスタンスの主音量と paired 音量の線形倍率。初期値は1。Extra Header の下位15ビットを256で割り、絶対指定で倍率と指定履歴を置き換え、相対指定で乗算する。main_mode と ssg_mode は VGM_VOLUME_DEFAULT（0）、VGM_VOLUME_ABSOLUTE（1）、VGM_VOLUME_RELATIVE（2）、両フラグ（3）のいずれか。
- effective_main = master × main。YM2203・YM2608・YM2610/B は has_ssg と builtin_ssg が1。strict では effective_ssg = master × ssg。独立した SSG 出力がない音源は has_ssg、builtin_ssg、effective_ssg が0。ファイル側の paired 指定は確認できる。
- 互換モードでは組込み YM2203・YM2608 だけ effective_ssg を補正する。SSG がゼロならゼロを保つ。主音量だけがゼロなら master × ssg に YM2203 は0.25、YM2608 は0.5を掛ける。それ以外は PC-98 系・機種不明・FMP で effective_main × 0.25、PC-88 系を含む他機種で effective_main × 0.5（[機種判定](yamaha.md)）。main、ssg と両方の mode はファイル指定のまま。
- コア選択前の参考倍率。レジスタ音量、外部コアの挙動、実際の経路、ユーザー操作、フェード、実測ピークを含まない。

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
| 12 | AY8910 | 0x104 | AY8914 | AY8914 | 有 |
| 12 | AY8910 | 0x111 | YM3439 | YM3439 | 無 |
| 12 | AY8910 | 0x112 | YMZ284 | YMZ284 | 無 |
| 12 | AY8910 | 0x113 | YMZ294 | YMZ294 | 無 |
| 13 | Game Boy | 0 | STANDARD | Game Boy | 有 |
| 14 | NES APU | 0 | STANDARD | NES APU | 有 |
| 14 | NES APU | 1 | NES_FDS | NES APU + FDS | 有 |
| 15 | MultiPCM | 0 | STANDARD | MultiPCM | 有 |
| 16 | uPD7759 | 0 | STANDARD | uPD7759 master | 有 |
| 16 | uPD7759 | 1 | UPD7759_SLAVE | uPD7759 slave | 有 |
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

標準コアは未指定部分に自作 MIT 音色を使う。差し替える場合は required_bank に従い YM2413 は opll_melody、VRC7 は vrc7_melody だけに番号1〜15の順で各8バイト、計120バイトを渡す。`melody_mode` は `VGM_PLAYER_MELODY_REFERENCE`（0、既定）で明示した旋律の固定 CRC を検査し、`VGM_PLAYER_MELODY_CUSTOM`（1）で任意旋律を受け付ける。C++ の `vgm::set_opll_melody(options, bytes)` と `vgm::set_vrc7_melody(options, bytes)` は該当欄とモード1を設定する。`std::span<const uint8_t>` の参照先は open、open_program または open_entry が戻るまで保持する。検査はその呼出時に行う。既知の反対機種の表は拒否する。内容の破損は任意表では検出できない。

YM2413 の opll_bank に144バイトを渡すと、先頭120を任意旋律、末尾24をリズムとして使用する。既定は空。指定時は melody_mode を0、opll_melody、vrc7_melody、opll_rhythm を空にする。opna_rhythm は併用可能。

YM2413 の opll_rhythm は空（既定）または24バイト。BD、HH/SD、TOM/CYM の順に各8バイト。旋律を省略してリズムだけ変更できる。VRC7 への指定は禁止。全素材は open 中にコピーし両インスタンスとシークで再利用する。機種・状態・長さ・必須引数・モードの不備は VGM_INVALID_ARGUMENT。拡張非対応は VGM_UNSUPPORTED、不正な拡張表やコアによる拒否は VGM_CORE_ERROR。詳細は last_error を参照。

## コピー済み PCM 素材の識別

Player 1.2 以降の `api->pcm(1, 0)` は独立した読み取り専用表を返す。ポインタ、major・minor、struct_size、identify_copy を確認する。関数は Player ハンドルを使用せず、last_error は更新しない。

`identify_copy(format, samples, count, &key)` には復号済みモノラル全体を int16_t 配列と標本数で渡し、key.struct_size を初期化する。C++20 は `player.identify_copy(format, samples)` に span を渡す。配列は呼出中だけ借用する。形式は VGM_PCM_SIGNED_8、VGM_PCM_C140_COMPRESSED、VGM_PCM_ASIC219_MULAW、VGM_PCM_MULTIPCM_12、VGM_PLAYER_PCM_SPC_BRR（6）、VGM_PLAYER_PCM_PSX_ADPCM（7）。入力の振幅や部分範囲を自動補正しない。

成功時の vgm_player_sample_key は schema と decoder_version が各1、format、sample_count、sha256（全標本を符号付き16ビット LE 順に並べたバイト列の SHA-256、32バイト）。照合にはこの5項目すべてを使う。再生速度・物理番地は含まない。解析区間やループ条件は別に照合する。NULL・空配列・未知形式・短い出力は VGM_INVALID_ARGUMENT、表現可能なバイト長の超過は VGM_OVERFLOW。内部確保があるため音声コールバック内で呼ばない。

## PCM 声の観測と相対音程

SPC・PSF1（MiniPSF を含む）の PCM は `pull` 後に `pcm_state` で照会する。レジスタイベントによる PCM 通知はなく、これらの音源だけでは `observe_pcm` は未対応。照会間の短い発音を見逃す場合がある。未対応の旧版では状態取得に失敗する。

- 再生速度は変調・ノイズ時には無効。停止速度0では音程を決められない。POSITION は未提供。完全試料と正の速度が揃えば、外部定義や解析結果を `resolve_pcm` に渡せる。
- RAM 末尾をまたがない非ループ試料だけが対象。復号開始時の予測履歴を使い、終端ブロックを含む補間・包絡前の全標本を返す。origin と start は0、end は length。実際に聞こえる長さとは異なる。ノイズ、終端不明、ループ、開始後に同じ256バイトページに書込みがあった場合はコピー・識別できない。書戻しで値が復元されても再発音まで失効する。
- 部分コピーでも予測のため先頭から復号する。全体を一度コピーし、音声コールバックの外で `identify_copy` と `analyze_pcm` を行う方法を推奨する。

Player ABI 1.2 以降の `vgm_player_api_v1` で `api->pcm(1, 0)` を呼び、`vgm_player_pcm_api_v1` の関数表を取得する。`observe` に登録する `vgm_player_pcm_observer` は user、状態、読出し関数 `vgm_player_pcm_read` を受け取る。通知中に `read(ticket, offset, count, out)` で指定範囲を呼出側の `int16_t` 配列にコピーできる。再生中の操作は open 後、同じ所有スレッドで行う。

| C | C++20 | 意味 |
|---|---|---|
| state(p, key, id, &ticket) | pcm_state(key, id) | vgm_player_pcm_state の struct_size を初期化して取得。state.voice.time はコア時刻で先読みを含む |
| copy(p, &ticket, offset, count, dst, capacity, &needed) | copy_samples(ticket, offset, dst) | origin からの標本単位。count は正。容量不足なら必要標本数と VGM_OVERFLOW を返し転記なし |
| identify(p, &ticket, &key) | identify(ticket) | COMPLETE の全範囲をコピーして識別。未確定なら VGM_UNSUPPORTED |
| observe(p, fn, user) | observe_pcm(fn, user = nullptr) | 発音・素材変更を命令順に同期通知。NULL で解除。対象なしは VGM_UNSUPPORTED |
| analyze(&s, samples, count, &def) | analyze_pcm(s, samples) | 全体の復号済み int16_t 配列からキーと代表音程を取得。count は origin からの標本数で s.length と一致させる。Player ハンドル不要 |
| define_reference(&key, &s, hz, rate, &def) | define_reference(key, s, hz, rate) | 基準周波数と基準速度（復号標本/秒）から hz / rate を求める。出所は VGM_PCM_REFERENCE |
| define_cycles(&key, &s, cycles, &def) | define_cycles(key, s, cycles) | 外部解析による復号1標本あたりの周期数を指定。出所は VGM_PCM_EXTERNAL_ANALYSIS |
| resolve(&key, &s, &def, a4, &out) | resolve_pcm(key, s, def, a4 = 440) | 現在の速度 × cycles_per_sample を frequency_hz に返す。source は定義の出所。MIDI 0〜127 外では成功しても has_note が 0 となり note は無効 |
| relative(&current, speed, &reference, base, &out) | relative(current, speed, reference, base) | 同じ素材キーで 12 × log2(speed / base) 半音。基準より低ければ負。キー不一致や正の有限値以外の速度は VGM_INVALID_ARGUMENT。ハンドル不要 |

analyze は同期処理で、入力を保持しない。全標本を識別し、ループ有効時はループ先、それ以外は発音開始から末尾までの先頭最大4096標本を解析する。短い区間を複製しない。音声コールバックや通知の外で、単音と見込む素材にだけ明示的に使う。部分コピー・範囲未確定・不正な引数は VGM_INVALID_ARGUMENT。識別時のエラーもそのまま返す。

- VGM_PCM_AUTOCORRELATION は正規化自己相関による推定。analysis_version は1。analysis_offset は origin からの相対標本位置、analysis_count は解析した標本数。外部定義ではこの3項目は0。探索周期8〜512標本、最低4周期。強い倍音によるオクターブ誤認や、和音・打音での誤表示があり得る。
- 内蔵推定に成功すると has_periodicity が1で、periodicity は選択した整数周期での正規化相関（0〜1）。和音でも1に近づくため、音名の信頼度は不明（has_confidence が0）。推定不能なら両方無効。
- 外部解析の信頼度は define_cycles の戻り値に対し、任意で has_confidence = 1、confidence = 0〜1 の有限値を設定してから resolve に渡す。0は有効な値。未指定時は両方0とする。外部定義の周期性、基準音程や内蔵推定への信頼度の指定、範囲外や非有限値は VGM_INVALID_ARGUMENT。信頼度による自動選択は行わない。
- 推定不能も VGM_OK。def.has_pitch が0なら周期数は無効で、resolve の has_frequency と has_note も0。周波数が有効でも MIDI 範囲外では音名がない。推定は区間外も含めた発音の代表値で、瞬時音程や正解確率を示さない。
- 別の発音には新しいキーと状態を取得して保存した def を resolve に渡す。再解析は行わず速度だけを換算する。方式版や区間の破損は VGM_INVALID_ARGUMENT。照合失敗時は古い推定を使わない。

上記の定義と照合には同じ素材から得たキーと s（ticket.state）を渡す。全範囲が既知の C140 系、MultiPCM、SPC、PSF1 が対象。vgm_player_pcm_definition はキーと origin 基準の start、has_loop、loop、source、cycles_per_sample を保持する値で、登録や再読込みは行わない。照合時にキー・相対開始・ループ有無・有効な相対ループ位置が異なれば VGM_UNSUPPORTED。入力不備、非正・非有限の周波数、速度、周期数や不正な商は VGM_INVALID_ARGUMENT。積が無限大または 0 なら VGM_OVERFLOW。成功時のみ vgm_player_pcm_pitch を使用する。C++ では失敗時に PlayerError を送出する。

照会票は同一 Player の生存中だけ使い、編集・永続化しない。再発音、素材世代の更新、seek 後は取り直す。速度だけの変更では失効しない。通知中は fn(user, &ticket, read) の read(&ticket, offset, count, dst) だけを使い、十分な転記先を用意する。再入・例外送出は禁止。通知の引数は復帰までの借用。解析・ハッシュ計算は通知外で行う。seek の再実行は通知せず、完了時に再照会する。ROM・RAM 更新やバンク切替では同じ内容でも再通知され得る。

state.valid_fields の VGM_PCM_SPEED は復号後の標本数/秒（MultiPCM は LFO 前）、START・END・LOOP は発音開始・排他終端・ループ先、RANGE は範囲コピー可、COMPLETE は全体の長さ length が既知。POSITION が有効な場合、state.voice.sample_position は次回処理前の整数カーソル。C140 系はバンク内で origin が開始と有効ループ先の小さい方、MultiPCM は素材先頭が0。開始とループ位置は origin を引いて照合する。線形8ビットは符号付き値の256倍で統一する。RF 系は発音時の開始位置を origin として RAM を1周まで指定可。0xFF を含む範囲や全体識別は未対応。通常の再生出力に変化はない。

## 基準周波数から音階を求める

C では state と out の struct_size を初期化し、基準 A4 を Hz で渡す。入力は呼出中だけ参照する。VGM_VOICE_FREQUENCY がない場合、周波数または A4 が正の有限値でない場合、NULL や短い構造体は VGM_INVALID_ARGUMENT。69 + 12 × log2(f / A4) を最近傍の整数に丸め、中間は高い側を採る。結果が 0〜127 の外なら VGM_OVERFLOW。成功時は VGM_OK。vgm_player_pitch は midi、name（C、C#、…、B、終端 NUL 込み4バイトの配列）、octave（中央 C は4）、cents（基準音より高ければ正、半音の中間は −50）を値で返す。取得時刻は入力の time を使う。

## Voice Peak 1.0

`vgm_peak_info_v1.path` は測定経路を示す。`VGM_PEAK_DIRECT`（0）は声の出力、`VGM_PEAK_DRY_ONLY`（1）は共用エフェクトを除く直達音のみを測る。

Player 1.3 以降の `api->peaks(1, 0)` が返す vgm_player_peak_api_v1 はライブラリ所有。未対応版は NULL。表の版・サイズ・各関数を確認する。以下は open 後に同一の所有スレッドで pull の外から呼ぶ。C は先頭にハンドルとトラックキーを渡し、出力構造体の struct_size を初期化する。

| C の残りの引数 | C++20（先頭に key） | 動作 |
|---|---|---|
| count(&n) | peak_count() | 対象数を取得。未対応なら VGM_UNSUPPORTED |
| info(index, &info) | peak_info(index) | 0始まりの添字から vgm_peak_info_v1 を取得。voice_id、借用名 name、測定経路 path、対象 bus_mask、channel_roles を返す |
| enable(0 または 1) | enable_peaks(bool) | 初期 OFF。ON で開始し、重複 ON は保持。OFF で破棄 |
| read(voice_id, &peak) | voice_peak(id) | vgm_voice_peak_v1 のスナップショット。繰り返し取得可 |
| clear() | clear_peaks() | 対象トラックの全声を一括クリア。再生位置と有効設定は維持 |

begin 以上 end 未満が集計区間。各位置に track.rate_den / track.rate_num を掛けるとリセット起点の秒数になる。先読み分を含み、デバイス消費位置とは異なる。seek は再実行終了までの集計を捨て、ループは継続。flags の VGM_PEAK_SKIPPED_FIRST は復元できない途中標本を除外した印。

state は VGM_PEAK_DISABLED（無効）、VGM_PEAK_EMPTY（新しい標本なし）、VGM_PEAK_UNAVAILABLE（分離不能）、VGM_PEAK_VALID（測定済み）。valid_mask のビットが立つ peak[i] のみ有効で、測定済みの0は無音。声のパン・音量反映後、共通飽和や DAC 丸め、SRC・トラック制御前の絶対値最大。1を超えても保持する。バス別ピークの和はマスターピークと一致するとは限らない。不正な声ID・引数は VGM_INVALID_ARGUMENT、不正な観測結果は VGM_CORE_ERROR。

## 実行型入力（Player 1.6 以降）

SPC の chip(0) は VGM_PLAYER_S_DSP（0x100）、インスタンス0、クロック 1024000 Hz を返します。track(0) は32 kHz ステレオで、交換可能なコアの ID は空です。[操作と制限](player-api.md)を参照してください。

PSF1 は VGM_PLAYER_SPU（0x101）のインスタンス0を使い、44,100 Hz ステレオで出力する。SPU（ID 0〜23）と S-DSP（ID 0〜7）はトラック操作と声別の状態・ミュート・ソロに対応する。

両機種とも KEY_ON はキー保持、ACTIVE は包絡が残っている状態を示し、消音中も更新する。PAN は左右の非ゼロ経路。LEVEL は S-DSP では ENVX 相当の0〜127、SPU では現在の包絡0〜32767（手動の負値は無効）。S-DSP の INSTRUMENT は現在の SRCN。ノイズ選択中は状態の種類が NOISE になる。再生速度から周波数を推測しない。

ピークは声別消音後、共通音量と残響処理前の左右の直接音（DRY_ONLY）の絶対値を32768で除した最大値。測定には先読みが含まれる。消音は復号・他声への変調・捕捉を継続して新たな残響入力を止める。既存の残響は残り、共有 RAM への書戻しの変化が他の処理に影響する場合がある。

実行型入力は KSS・HES・NSF v1・SPC・PSF1・MDX・FMP・ZMD。KSS の実行には Z80 と AY8910 コア、HES には HuC6280 CPU と PSG コアが必要。以下は対応する入力の probe が成功した場合だけ使える。従来の open は実行型を受け付けない。C の出力構造体は struct_size に sizeof を設定する。誤った形式、短い構造体、範囲外の番号、不正な呼出し順は VGM_INVALID_ARGUMENT。C++ では PlayerError で通知する。

| C | Player のメソッド | 入出力と寿命 |
|---|---|---|
| nsf_mix(p, &out) | nsf_mix() | NSF の probe 後に vgm_player_nsf_mix をコピー。実行・コア登録不要。probe 前、他形式、出力が NULL またはサイズ不足なら VGM_INVALID_ARGUMENT。[宣言と基準倍率](player-api.md) を参照 |
| program_info(p, &out) | program_info() | vgm_player_program_info をコピー。first〜last は0始まりの指定範囲。initial は既定曲、selected は open 前は既定曲、以後は選択曲。count は has_count のときだけ有効。resources は全資源数、missing は未供給数 |
| resource_name(p, i, &out) | resource_name(i) | i は0以上 resources 未満。vgm_player_resource の name は破棄まで借用する UTF-8 名、supplied は供給済みフラグ |
| add_resource(p, name, bytes) | add_resource(name, bytes) | open 前に宣言された名前で一度だけ登録。C は両方 vgm_player_bytes、名前の長さに終端を含めない。完全一致で照合し、内容をコピーする。ZMD の外部 ZPD、FMP の PVI バンク と MDX の単声・PCM8 用 PDX もここで渡す。MiniPSF は登録後に resources と missing を再取得。自動探索なし |
| open_program(p, options, program) | open_program(options, program = {}) | options は既存の出力設定。C では NULL で既定。program は vgm_player_program_options へのポインタで NULL は全項目省略。準備失敗後は登録内容を保って再試行可能。ゲスト初期化は最初の pull または seek の再実行時。実行失敗時は Player を破棄する |

program はゼロ初期化し、C では struct_size を設定する。reserved は0。fields に VGM_PROGRAM_SONG、VGM_PROGRAM_DURATION、VGM_PROGRAM_FADE を必要な分だけ OR し、対応する song、duration_ms、fade_ms を指定する。明示した0も有効。既存の fade_seconds は0にする。選曲変更には別の Player を使う。

MDX・FMP・ZMD は probe 時に外部波形なしで譜面を走査し、program_info と song_info に本編時間を VGM_TIME_MEASURED（5）で返します。有限パートの終了と各ループパートの2周完了を待ち、ミリ秒に切り上げます。パート間で反復位置が異なるため、曲全体の intro_ms・loop_ms は設定しません。通常の追加フェードは既定5秒で、MDX の曲中フェード完了時は計測由来の0秒です。計測不能時は診断付きで180秒＋5秒を使います。

program_info の duration_ms と fade_ms は上限適用前の値。duration_source、fade_source は各々 VGM_TIME_EXPLICIT、VGM_TIME_PLAYLIST、VGM_TIME_TAG または VGM_TIME_MEASURED、VGM_TIME_DEFAULT（180秒、5秒。警告あり）の優先順。VGM_PLAYER_UNBOUNDED では unbounded が真、両方 VGM_TIME_ABSENT で時間指定不可。反復回数は非対応。limit_ticks は最後に適用し、フェードを前倒ししない。総長の有無は position の has_total で確認する。

NSF の NES APU:0 には voice_count、voice、voice_state、voice_control と Voice Peak を使えます。voice の列挙添字と声 ID は一致しない場合があります。N163 は使用声数が変化しても8枠を維持します。状態の時刻は CPU 先読み位置、ピークの区間は引渡し済みの 96 kHz 標本に基づきます。[声別の対応表](player-api.md) を参照してください。

NSF の volume(i) は NES APU:0 で main = effective_main = 1、独立した VRC7・5B では両方とも4です。いずれも main_mode は VGM_VOLUME_DEFAULT です。同期音源の倍率は合成時に適用済みです。nsf_mix() の倍率を出力に重ねて掛けないでください。

KSS の volume(i) は chip(i) に対応し、 raw_modifier と modifier が0、master が1。追加長16の KSSX は PSG、SCC 候補、FMPAC それぞれに 0x1C、0x1D、0x1E の符号付き値 v を main = effective_main = 2^(v/16) として返し、main_mode は VGM_VOLUME_ABSOLUTE。その他は既定の等倍。初期ゲインやトラック操作とは独立する。

## songs 関数表（Player 1.6 以降）

songs(1, 0) は読取専用の vgm_player_song_api_v1 へのポインタを返します。未対応版は NULL です。C では出力と任意の診断の struct_size を設定します。destroy_playlist 以外は vgm_status を返します。短い構造体、未 probe の曲照会、範囲外や矛盾する曲番号は VGM_INVALID_ARGUMENT。未対応形式は VGM_UNSUPPORTED。C++ は PlayerError を送出します。

- catalog(p,out) は vgm_player_catalog、song_at(p,index,out) と song_info(p,id,out) は vgm_player_song を返します。valid_fields の VGM_SONG_* と各 *_source（VGM_TIME_ABSENT、DEFAULT、TAG、EXPLICIT、PLAYLIST）で未設定と明示0を区別します。題名・作者は UTF-8。raw_type は INFO の種別値です。INFO の本編・フェードはミリ秒、0xffffffff は未設定。曲名は Shift_JIS 系または UTF-8 BOM 付きです。
- parse_playlist(bytes,encoding,out,diagnostic) は VGM_M3U または VGM_M3U8 を受け取り、成功時に独立した一覧を作ります。失敗時の診断は物理行番号（1始まり、全体は0）、行頭バイト位置、静的メッセージです。playlist_count(list,out) と playlist_entry(list,index,out) で件数と vgm_playlist_entry を取得し、has_song で番号の有無を確認します。destroy_playlist(list) で解放します。C++ は Playlist::parse、size、entry と自動解放を使います。
- resolve(p,list,index,program,out) は実行型入力専用で、有限再生の有効値を返します。外部指定なしなら NULL と0。open_entry(p,options,program,list,index) は KSS・HES・NSF・SPC・PSF1 の選択行を開きます。C++ は resolve(&list,index,program) と open_entry(options,list,index,program)。program の省略は既定設定。題名は外部優先。本編とフェードは個別に明示、外部、内部、既定（180000 / 5000 ms）の順です。無期限再生では時間を適用しません。
- C の文字列は各所有元（Player または一覧）からの借用で、両者を使う照会ではどちらかを破棄する前にコピーします。open_entry 成功後は一覧を解放できます。C++ の SongInfo と PlaylistEntry は文字列を所有します。
