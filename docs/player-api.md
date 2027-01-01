# Player API 1.7

[English](player-api.en.md)

[導入](quickstart.md) ・ [関数と型](player-reference.md) ・ [実践例](player-guide.md) ・ [配置と配布条件](distribution.md)

製品 1.0.0 から同じ major の C ABI を後方互換に保つ。対象は同じ OS・CPU・呼出規約での `vgm_get_player_api` と共有型を含む公開契約。C++20 ラッパーはソース互換を基本とする。開発版から移行する場合は正式版のヘッダーとライブラリを揃えて再ビルドする。

## S98 の利用

Player 1.7 のヘッダーとライブラリを揃え、probe 後に format_info() で形式と版を取得する。発行済みの 1.1.0 は Player 1.4 まで。1.5 を使う場合は製品版指定に加え関数表の取得成功を確認する。CLI は info、play、render に非圧縮 S98 V3・限定 V1 を直接指定できる。gzip は VGM 専用。

```sh
vgmplay info song.s98 --json
vgmplay render song.s98 -o song.wav --rate 48000 --loops 0
vgmplay play song.s98 --strict
```

```cpp
vgm::Player p;
p.probe(bytes);
const auto format = p.format_info();
if (format.format == VGM_PLAYER_FORMAT_S98 && format.format_version == 3) {
    p.open();
}
```

上例の `bytes` は入力全体。V3 だけを開く例で、V1 は版番号 1。C では `vgm_get_player_api(1, 5)` の取得後、probe 成功時に `struct_size` を設定した `vgm_player_format_info` を format_info に渡す。従来の info.version は S98 で 0。旧表 1.0〜1.4 は VGM/VGZ 専用。ビルド時に `-DVGM_ENABLE_S98=OFF` で S98 を外せる。文字変換表はプレイリストなどでも使うため残る。関数表は同じで S98 の probe は失敗する。

- V1 は暗黙の YM2608（7,987,200 Hz）1台。分子はミリ秒（0 は10）、0x08 は0か1000。タイトルは任意で命令列より前の NUL 終端に限る。
- V3 の機器番号は 1 YM2149、2 YM2203、3 YM2612、4 YM2608、5 YM2151、6 YM2413、7 YM3526、8 YM3812、9 YMF262、15 AY-3-8910、16 SN76489。機器表なしは V1 と同じ音源。YM2608 のリズムには [外部 ROM](yamaha.md) が必要。
- 最大64枠、0 は空き。YM2149 と AY は同じ ID を共有し、各 ID の先頭2台を使う。未使用の超過枠は許容する。超過枠への書込み、未知機器、未対応 PAN ビットは strict で拒否し、互換モードで警告して該当部分を無視する。全除外時は開けない。PSG の PAN bit 5 は第3声右、YM3812 は下位2ビットを左右と解釈する。
- V3 の `[S98]` 直後に BOM があれば UTF-8、それ以外と V1 は Windows-932 系。読めない値は警告して除外。既存のタグ欄を使い、genre と copyright はコメントに付加する。V0・V2、内部圧縮、未知長命令には非対応。
- Windows x64 で非圧縮の各版2例を全長変換し、合成 AY ログで VGM と時刻・PCM を比較した。旧版全体の互換性や実機との一致は未確認。

## インストール先からの利用

`find_package(libvgmplay 1.3.0 CONFIG REQUIRED)` とし、`libvgmplay_DIR` で展開先の `lib/cmake/libvgmplay` を指定してください。展開先の `VERSION.txt` が `1.3.0-rc.2` であることを確認してください。1.1.0 用の既存バイナリは Player 1.4 までの関数表を引き続き要求できます。C++ ラッパーには Player 1.7 が必要です。1.2.0 は Player 1.6 までです。MDX・FMP・ZMD と PCM8・PPZ8 の識別定数を利用するには新しいヘッダーと対応ライブラリの両方が必要です。

再生用 API は、音源を実装する [Plugin API 1.0](plugin-sdk.md) と独立している。両者はチップ ID、status、書込み、Voice などの固定幅型を共有する。Player はデバイスを開かない。

```cmake
cmake_minimum_required(VERSION 3.24)
project(listen LANGUAGES C CXX)
find_package(libvgmplay CONFIG REQUIRED)
add_executable(listen main.cpp)
target_compile_features(listen PRIVATE cxx_std_20)
target_link_libraries(listen PRIVATE libvgmplay::shared)
```

インストール先を `-DCMAKE_PREFIX_PATH=<prefix>` で指定する。Windows では実行時に DLL をアプリの隣に置く。Static は `libvgmplay::static` を指定する。C11 ソースから Static を利用する場合も CXX を有効にする。Windows の Release 配布物で Debug アプリを開発するときは Shared を選ぶ。[Visual Studio の構成と制約](quickstart.md) を参照。内部アーカイブ、C++ ランタイム、必要な OS ライブラリを含めたリンクは CMake に任せる。C++ の型や内部ターゲットにバイナリ互換性は保証しない。

```cpp
#include <vgm/player.hpp>
void render(std::span<const uint8_t> file) {
    vgm::Player p;
    p.add_standard();
    p.probe(file);
    p.open(); // 外部データ不要の曲。外部 OPL4 ROM は p.open(p.options(), rom)
    float stereo[1024];
    while (auto frames = p.pull(stereo)) {
        // stereo の先頭 frames * 2 サンプルを出力する
    }
}
```

同梱の share/libvgmplay/examples/player は 64 KiB 未満で 800 フレーム以上の曲を対象に、C11 と C++20 で先頭 800 フレームとシーク後の一致を確認する。各実行例の引数は入力ファイルと出力先の raw ファイル。cpp_shared はさらに共有ライブラリの絶対パスを取り、ロード先を照合する。

## C11 の呼出規約と所有権

- `<vgm/player.h>` を使用。公開シンボルは `vgm_get_player_api` だけ。VGM_CALL は Windows で __cdecl。標準の構造体配置で呼ぶ。`vgm_get_player_api(VGM_PLAYER_MAJOR, VGM_PLAYER_MINOR)` で 1.7 を要求し、異なる版や NULL、短い表を拒否する。テーブルはライブラリ所有でアンロードまで有効。すべてのハンドル破棄後にアンロードする。
- create で曲ごとに作り、途中失敗時も同じテーブルの destroy で解放する。destroy(NULL) は安全。ハンドルは単一スレッドで順に操作する。コールバックからの再入・例外送出は禁止。C++ の Player は RAII で破棄し、エラーは呼出側で PlayerError に変換する。C ABI には例外を通さない。
- サイズ付き入出力はゼロ初期化し、先頭の struct_size にその型の sizeof を設定する。指定した型より短い領域は拒否する。defaults で limits と options の片方または両方に既定値を受け取る。未指定の probe の limits、open の options は NULL 可。
- 入力バイト列・UTF-8 の NUL 終端文字列は呼出し中だけ保持する。probe と open は必要な入力をコピーする。出力文字列は借用で、次のハンドル操作までに必要分をコピーする。出力 PCM は呼出側所有。通知のイベント・メモリ・WAV バイト列は同期呼出し中だけ有効。user は登録解除または破棄まで呼出側で維持する。
- VGM_OK 以外では次の操作前に last_error で status、message、has_source・has_chip・has_opcode に対応する位置と識別子を読む。warning_count と warning で曲と再生の警告を順に取得する。create、defaults、照会関数の引数不正は戻り値で判定する。

## Player の操作

| 目的 | Player の対応 |
|---|---|
| 登録と選択 | add_standard、信頼した絶対パスだけを load、core_count と core で対応組を列挙。choose は chip と instance、全インスタンスなら VGM_PLAYER_ALL_INSTANCES。明示指定失敗時は代替しない |
| 入力 | probe で VGM/VGZ・S98・KSS・HES・NSF v1・SPC・PSF1・MDX・FMP・ZMD の入力を1件保持。info、chip、warning は音源登録なしでも使用可。C++ は互換モードが既定。厳密な解析は `player.probe(bytes, VGM_PLAYER_STRICT)`。C はモードを明示する |
| vgm_player_options | defaults または C++ の options() で 48 kHz、帯域制限 SRC、等倍を取得。YM2413 / VRC7 は内蔵音色で再生可能。差し替え時は登録・選択後に required_bank を照会。OPNA は opna_rhythm に8192バイト、CRC 指定時は check_crc も1。initial_gain は open 前に設定 |
| 生成 | open 後に position、track、control、pull、seek、seek_seconds。C の容量と実長はステレオフレーム数、C++ span は交互配置 float の要素数。正常時の実長0は終了。tap にはマスターと同じ容量以上の別領域を渡す |
| ループ | AUTO は曲の設定、REPEAT の repeats は追加回数。UNBOUNDED で上限なしなら has_total が0、total_frames は UINT64_MAX。limit_ticks は 44100 Hz 単位、0は上限なし |
| モニター | observe に NULL を渡して解除。write と memory が共に NULL ならシークのリセット。replay と stream を区別。voice_count と voice で声を列挙し、voice_state と voice_control は対応コアのみ。mute と solo は 0 / 1 |
| write_wav | 現在位置から有限長の残りを S16 または F32 で同期出力。sink が VGM_OK 以外を返したら VGM_SINK_ERROR で中断 |

無期限再生でも DAC stream の書込み上限はセッション累計で既定 2^30 回。毎秒88,200書込みなら約3時間23分で超過する。複数 stream とチャンネル選択も合算する。長時間使う場合は probe に渡す vgm_player_limits の stream_writes を調整する。

probe 後に各チップの添字で Player::volume(i) を呼ぶと、コアを開かずにファイル音量と組込み SSG 補正を確認できる。[音量のリファレンス](player-reference.md) を参照。この機能には Player ABI 1.1 が必要。既存の 1.0 利用者には従来の関数表を返す。

## Voice 対応表（任意拡張 1.0）

現行の全48 ID はホストの音源別制御と PCM 取得の対象。次の25コアで声を列挙して状態を取得でき、うち7コアでは制御もできる。その他の標準コアは Voice 非対応。外部コアは VGM_EXT_VOICE の照会結果に従う。SDK の [拡張契約](plugin-sdk.md) も参照。

上記の音源別 PCM 取得とは別に、C140 系・MultiPCM・RF5C68/164 では [PCM 声の位置・速度・素材](player-reference.md) を観測できる。速度は発音周波数ではない。

SPC・PSF1 は pull 後に pcm_state で照会する。現在位置や発音通知は提供しない。

| 形式 | 声 ID | 復号形式 | 基準速度（ピッチ値 0x1000） |
|---|---|---|---|
| SPC | 0〜7 | BRR | 32,000 標本/秒 |
| PSF1・MiniPSF | 0〜23 | PSX ADPCM | 44,100 標本/秒 |

ノイズや前声による変調中は速度を返さない。完全な非ループ試料を取得できる場合は、下の例と同様に外部定義を再利用できる。解析で音程が得られない場合もある。

C140 系と MultiPCM では、例えば毎秒16,000標本で 440 Hz と分かっている素材から次のように音名を求める。show_note はアプリの表示処理。再発音時にはキーと状態を取り直し、保存した def と照合する。

```cpp
auto ticket = player.pcm_state(chip, voice_id);
auto key = player.identify(ticket);
auto def = player.define_reference(key, ticket.state, 440.0, 16000.0);
auto result = player.resolve_pcm(key, ticket.state, def);
if (result.has_note) show_note(result.note.midi, result.note.cents);
```

基準音程が不明の単音では次のように解析できる。上の例と同じ有効な ticket と `<vector>` を使用する。以下は解析区間内だけを表示する例。発音全体で代表値を表示する場合は inside の条件を外す。

```cpp
std::vector<int16_t> samples(ticket.state.length);
player.copy_samples(ticket, 0, samples);
auto estimate = player.analyze_pcm(ticket.state, samples);
auto pitch = player.resolve_pcm(estimate.key, ticket.state, estimate);
const auto& voice = ticket.state.voice;
const auto begin = ticket.state.origin + estimate.analysis_offset;
const bool inside = (voice.valid_fields & VGM_VOICE_POSITION) &&
                    voice.sample_position >= begin &&
                    voice.sample_position - begin < estimate.analysis_count;
if (pitch.has_note && inside) show_note(pitch.note.midi, pitch.note.cents);
```

### PCM 音程の保存と補正

配布物を runtime に展開し、新しい出力ディレクトリ名を指定する。C++20 の `examples/player/pcm_cache.cpp` は合成した復号済み標本を使うため、音楽ファイルは不要。Windows では実行ファイル名に .exe を付けてもよい。

```sh
cmake -S runtime/share/libvgmplay/examples/player -B consumer -G Ninja -DCMAKE_BUILD_TYPE=Release "-Dlibvgmplay_DIR=$PWD/runtime/lib/cmake/libvgmplay"
cmake --build consumer --target cache_static
./consumer/cache_static pcm-results
```

tone.txt と silent.txt に識別情報・発音条件・方式版・解析区間・周期数・周期性・手動補正をテキストで保存し、読み直す。手動補正は毎秒16,000標本での Hz を別に保持し、再解析で上書きしない。実行例では保存済み推定400 Hz、信頼する外部定義480 Hz、手動補正440 Hz の順に表示が変わる。無音は推定不能も保存し、解析は計1回。

利用側は同じキーと発音条件の候補を手動補正、信頼する外部定義、保存済み解析、新規解析の順に選び、絶対音程を得られなければ基準速度に対する相対半音だけを利用できる。方式版や区間が異なる推定を使い回さない。例のファイル形式はアプリ固有。ライブラリは保存や再試行を行わない。

鍵盤表示では STATE の対応を確認し、取得した valid_fields に VGM_VOICE_FREQUENCY があり、frequency_hz が正の場合だけ Player 1.1 の `auto note = player.pitch(state);` で音階に変換する。MIDI 範囲外は PlayerError になる。音高の設定が残っていても発音中とは限らない。KEY_ON と ACTIVE は各ビットがあるときだけ参照する。

| コア | voice_id と名称 | 状態で有効な値 | 消音位置 |
|---|---|---|---|
| emu76489 | 0〜2 Tone、3 Noise | 左右経路、減衰値、周期値が2以上の Tone の基準 Hz | ステレオ加算の入力 |
| emu2413 | VRC7 は FM 0〜5 のみ。YM2413 は 0〜8 FM、リズム時は末尾3 ID の役割が変化 | key-on、旋律の基準 Hz・音色番号・減衰値 | 各声計算後のモノラル和 |
| ymfm.opll | emu2413 の YM2413 と共通 | emu2413 と共通 | 消音群も計算し、加算先を分ける |
| tetorica.nes | 0・1 Pulse、2 Triangle、3 Noise、4 DMC、FDS 付きのみ5 Wave | ゲート・長さ等に基づく active、Pulse・Triangle の周期値8〜2047で基準 Hz、Triangle 以外の内部音量値、DMC の読出し番地 | APU は非線形表の前、FDS は加算前 |
| mame.c140 | System 2・21 は0〜23、ASIC219 は0〜15 | LEVEL は左右の大きい設定値、PAN は有効経路。周波数レジスタが0なら ACTIVE は偽。ASIC219 のノイズは素材なし | 読み取り専用 |
| mame.multipcm | 0〜27（スロット順） | LEVEL は現在の TL、PAN は有効経路。キーオフ後のリリース中も ACTIVE | 読み取り専用 |
| mame.rf5c68 / mame.rf5c164 | 各0〜7 | LEVEL は音量設定、PAN は左右経路、KEY_ON は声別ゲート、ACTIVE は全体有効時の声別ゲート | 読み取り専用 |
| mame.pokey | ID 0〜3 | LEVEL は AUDC 下位4ビット。ACTIVE は音量が非ゼロでカウンター動作中または Volume Only。直接クロックの純音で基準 Hz | 読み取り専用 |
| mame.huc6280 | ID 0〜5 | LEVEL は声別音量下位5ビット。PAN は主音量と声別バランスを含む有効な左右経路。ACTIVE は出力有効かつ経路あり | 左右加算前。変調元の消音中も LFO は継続 |
| mame.scc | SCC・SCC+ の波形 0〜4 | KEY_ON はキー指定、LEVEL は音量下位4ビット。周期値が9以上で周波数が有効、さらにキー有効かつ音量非ゼロで ACTIVE | 声別加算前。共有波形と位相を維持 |
| emu2149 | AY8910・YM2149・AY8914 の A〜C は ID 0〜2 | ゲート・パン・基準 Hz、LEVEL は音量レジスタ下位5ビット（AY8914 は6ビット） | 左右加算前。共有ノイズと包絡線は継続 |
| mame.t6w28 | トーン 0〜2、ノイズ 3。SN76489 の instance 0 に集約 | ゲート・パン、トーンの基準 Hz | 読み取り専用 |
| mame.saa1099 | ID 0〜5 | ゲート・パン・トーンの基準 Hz | 読み取り専用 |
| ymfm.opl / ymfm.opl2 / ymfm.y8950 | YM3526・YM3812・Y8950 の FM 1〜9 は ID 0〜8 | キー・活動状態・旋律の基準 Hz | 読み取り専用 |
| ymfm.opl3 / ymfm.opl4 | YMF262・YMF278B の FM 1〜18 は ID 0〜17 | 同上と左右の出力経路（A+C、B+D） | 読み取り専用 |
| ymfm.opm | FM 1〜8 は ID 0〜7 | FM キー・活動状態・パンと KC/KF による基準 Hz。ノイズ有効時の FM8 は周波数なし | 読み取り専用 |
| ymfm.opn | FM 1〜3 は ID 0〜2、SSG A〜C は 3〜5 | FM・SSG は下記 | 読み取り専用 |
| ymfm.opna / ymfm.opnb-b | FM 1〜6 は 0〜5、SSG は 6〜8 | FM・SSG、FM パン | 読み取り専用 |
| ymfm.opnb | FM 2・3・5・6 は 1・2・4・5、SSG は 6〜8 | 同上。列挙添字と ID が異なる | 読み取り専用 |
| ymfm.opn2 | YM2612 / YM3438 の FM 1〜6 は 0〜5 | FM、パン。DAC 有効時の FM6 は有効フィールドなし | 読み取り専用 |

POKEY の連結時は上位側（ID 1 または3）に合成音高を表示する。下位側、ハイパス対象、Two-tone 時の ID 0・1、多項式による波形やゲート、Volume Only、カウンター停止中は周波数なし。フィルター用クロックを供給する声は個別に判定する。

HuC6280 は周期0を4096として波形32点の基準 Hz を返す。変調中の ID 0 は変調前の値。変調元の ID 1、DDA、ノイズでは周波数のみ無効。ノイズ時は state.kind が NOISE になる。

SCC・SCC+ の基準 Hz は補正後のクロックで波形32点を1周する頻度。波形内に複数周期がある場合は聴感上の音程と異なり得る。

emu2149、mame.t6w28、mame.saa1099 は KEY_ON を持たない。ACTIVE は音量・左右出力と音源の有効設定によるゲートで、瞬時の波形やエンベロープ値を示さない。PAN は AY 系ではステレオマスク、他の2コアでは左右の音量設定が無音でない側。左右独立の音量を LEVEL にはまとめない。ノイズ単独時と AY 系・T6W28 の周期0では周波数なし。SAA1099 の周波数レジスタ値0は有効。

上記 OPL 系5コアは group 0。4オペレーター結合時も列挙は固定し、各バンクの FM 1〜3 がそれぞれ FM 4〜6 と結合した場合、後者の valid_fields は0になる。リズム時は ID 6〜8 の state.kind が RHYTHM に変わる。順にバスドラム、ハイハットとスネア、タムとシンバルで、群内のいずれかのキー指示で KEY_ON になる。ACTIVE はキャリアのリリースを含む。リズム時の3群と F-Number が0の声は周波数なし。Y8950 の ADPCM と YMF278B の PCM は列挙しない。

YM2151 と OPN 系の FM は group 0。KEY_ON は最後の手動キー指示で1つ以上のオペレーターがオン、ACTIVE は出力側のエンベロープがリリースの静音域に達していない状態。YM2608 の3声モードでは FM 4〜6 は非活動。YM2151 は位相表の量子化と入力クロックを反映し、オペレーターの倍率・デチューン・LFO を除く。OPN 系の周波数は確定した F-Number、Block と分周から求め、F-Number が0のときと特殊モードの FM3 は無効。SSG は group 1。LEVEL は音量レジスタ下位5ビット（bit 4 はエンベロープ指定）。ACTIVE はトーンかノイズが有効で LEVEL が非ゼロ。周波数はトーン有効かつ正の周期のみ。いずれも実音量や可聴性を保証しない。ADPCM・リズムは列挙しない。

YM2413 の ID 6 はバスドラム、7 はハイハットとスネア、8 はタムとシンバルに切り替わる。ID と設定は維持し、動作中の種類は state.kind で判別する。ペアの key-on は少なくとも一方のオンを示す。リズム時のペア内の個別制御はできない。

- voice_count(key) と voice(key, index) で列挙する。各要素の mute / solo は指定値。voice_control(key, id, field, enabled) は同じ音源・instance 内で合成し、複数 solo と mute 優先を許す。solo は全声を消音制御できる場合のみ有効。
- voice_state(key, id) の time はコアの時刻。次のコア生成分から変更するため、先読み済みの PCM とデバイスキューには以前の音が残る。NES では共有フィルターの履歴も残る。消音中も内部計算は続行する。seek の結果は現設定で先頭から再実行した場合と同じになる。過去の操作履歴は再生しない。
- 状態の valid_fields が示す値だけを使う。基準 Hz はクロックと周期レジスタ由来で、ビブラート等を含む実測音程とは異なる。`level` の意味は上のコア別対応表を参照。例えば NES ではパルス・ノイズの音量、DMC の DAC 値、FDS のゲインを表す。Triangle の音量表示には LEVEL ではなく Voice Peak を使う。非線形混合があるため単独音の和との一致を保証しない。

## 音色の指定

音色は open のオプションで指定する。C++ では `vgm::set_opll_melody` または `vgm::set_vrc7_melody`、C では旋律欄と `melody_mode = VGM_PLAYER_MELODY_CUSTOM` を使う。YM2413 の打楽器の差し替えには opll_rhythm を設定する。[版と引数の検査](player-reference.md) と [実例](player-guide.md) を参照。コアの license はコードを示す。外部音色の許諾条件は別途管理する。

## Voice Peak

標準51コア中50コアで利用可能（一部は下記の経路に限定）。tetorica.pwm は左右の DAC を独立した発音チャンネルとみなさないため対象外。

VGM・VGZ の tetorica.nes はコア版 1.1.0 からモノラルのバス0に対応。ID 0〜4 は mute 後、非線形合成前の各入力の絶対値最大を返す。矩形波・ノイズは15、DMC は127を1とする。三角波は補間後の最大値256を1とし、255は約0.996となる。FDS 付きの ID 5 は専用フィルターと mute の後、APU への加算前の絶対値最大。DAC の保持値やフィルターの履歴により、聞こえる音がなくても値は残り得る。声同士の音量比や合成後の振幅は表さない。旧版ではピーク取得が未対応なので能力を確認する。

Player 1.3 以降の任意機能。emu2149、emu76489、mame.t6w28、mame.saa1099、mame.scc、mame.huc6280、mame.pokey、emu2413、ymfm.opll、ymfm.opm、ymfm.opn2、ymfm.opn、ymfm.opna、ymfm.opnb、ymfm.opnb-b、ymfm.opl、ymfm.opl2、ymfm.y8950、ymfm.opl3、ymfm.opl4、mame.c140、mame.multipcm、mame.rf5c68、mame.rf5c164 が対応する。YM2203・YM2608・YM2610/B は FM と SSG が対象。FM は保持中の出力も測定し、リズム・ADPCM は含めない。SSG はホストの音量補正前で、3声をまとめる機種は各声に 2/3 倍を適用する。OPL 系は FM 部が対象。4オペレーター結合は出力元に計上し、OPL4 の C/D はバス0・1、A/B は混合倍率反映後の4・5で測る。Y8950 の ADPCM と OPL4 の PCM は対象外。YM2413 の打楽器は物理声 ID 6〜8 ごとに合算する。RF5C68 は共通の量子化前に測る。YM2612・YM3438 の ID 5 は FM6 と DAC で共有し、YM2612 の無信号時の固定値を含む DAC 不連続補正は測定から除く。既存の LEVEL は音量設定等を表す。実際の信号の最大振幅には [Voice Peak](player-reference.md) を使う。

次のコアでは通常の Voice 情報がなくてもピークを取得できる。物理チャンネル順の ID は0から始まり、表示名は Channel 1 から始まる。C352 は前後左右の4バス、VSU は共通の下位ビット切捨て前、MSM5232 は声ごとのタップ合成とグループ音量を反映した標本を測る。

| ID | Core ID |
|---|---|
| 0 | mame.upd7759, mame.okim6258, mame.msm5205 |
| 0–1 | mame.k007232, mame.k005289 |
| 0–3 | mame.dmg, mame.okim6295, mame.k053260, mame.ga20, laoo.mikey, tetorica.wonderswan |
| 0–5 | rustual.vsu |
| 0–7 | mame.ymz280b, native.msm5232, mame.k054539 |
| 0–11 | pinmame.bsmt2000 |
| 0–15 | mame.segapcm, mame.x1_010, qsound.hle |
| 0–31 | mame.c352, mame.scsp, mame.es5503, mame.es5505, mame.ics2115 |
| 0–47 | mame.ymf271 |

WonderSwan はヘッドホンを左右別に測る。内蔵スピーカーのみ有効なら各声の左右和にシフト分の倍率を掛け、整数丸めと8ビット折り返し前の値を両バスに記録する。最終出力が小さくてもピークが1を超える場合がある。両経路有効時はヘッドホン優先。

YMF271 は固定スロット ID。群 j（0〜11）で sync 0 は j に FM 1声、1 は j と j+12 に FM 2声、2 は j に FM、j+36 に PCM、3 は j、j+12、j+24、j+36 に独立 PCM を記録する。FM は各バスでキャリアを合成し、使わない枠の寄与はゼロ。モード変更前の区間内ピークも保持する。

K005289 は4クロックの符号付き平均。K054539 は左右交換を反映してリバーブを除き、SCSP は主音量を反映して DSP 戻りを除く（ともに `VGM_PEAK_DRY_ONLY`）。

BSMT2000 はモードにより未使用の枠を無音とする。ES5503 は出力先と最終発振器の3倍加算を反映し、AM 専用の声は無音。ES5505/5506 はフィルター・音量後の寄与を実際のバス別に、ICS2115 は前後半の保持値を、符号付きで平均してから測る。

QSound HLE の PCM 16声は、音量と直達パンを反映した `VGM_PEAK_DRY_ONLY`。クロスフィード、エコー、FIR、共有遅延とその出力音量は対象外で、最終出力が無音でも値が出ることがある。

```cpp
// open 後、対応するトラックを選んで再生ワーカーで実行
auto key = player.track(0).key;
auto count = player.peak_count(key);
player.enable_peaks(key, true);
float audio[1024]{};
while (player.pull(audio)) {
    for (uint32_t i = 0; i < count; ++i) {
        auto info = player.peak_info(key, i);
        auto value = player.voice_peak(key, info.voice_id);
        if (value.valid_mask & 1u) {
            // value.peak[0] が最初のバスのピーク。用途に応じて表示側へ渡す
        }
    }
    player.clear_peaks(key);
}
```

非対応の場合は C API の VGM_UNSUPPORTED または C++ の PlayerError を処理し、観測を省いて再生を続ける。実際の音声出力・描画・履歴はアプリが管理する。

## 実行型入力の準備

Player 1.7 にはKSS・HES・NSF v1・SPC・PSF1・MDX・FMP・ZMD を明示的に開く関数があります。標準ビルドでは MSX PSG・SCC・SCC+・FMPAC の KSS に対応します。次の例は、対応形式を probe した直後に呼び、曲を0始まりで選択します。必要な資源はアプリ側の既知の名前と照合してください。入力に書かれた名前をそのままファイルパスとして使わないでください。

```cpp
void start_program(vgm::Player& p, uint32_t song) {
    vgm_player_program_options selection{};
    selection.fields = VGM_PROGRAM_SONG;
    selection.song = song;
    p.open_program(p.options(), selection);
}
```

事前に program_info() と resource_name(i) を使い、未供給の各資源に add_resource(name, bytes) を呼びます。曲数不明でも first〜last の範囲内で選べます。[時間指定と寿命](player-reference.md)も参照してください。

### Z-MUSIC（ZMD）と ZPD

Player 1.7 の ZMD 対応ビルドでは形式値11、版は Ver.2 が 0x20、Ver.3 が 0x30、単曲 ID は0です。製品版 1.2.0 や VGM_ENABLE_ZMD=OFF の構成では開けません。既定の本編時間は譜面から計測し、5秒のフェードを加えます。

probe 後に program_info().resources を確認します。外部波形が必要な場合は resource_name(0) の名前と完全に一致する名前と ZPD の内容を open_program の前に add_resource で渡します。登録時に内容をコピーし、演奏開始時に波形表を検査します。埋込み波形の外部指定は不要です。トラックの割当に応じて YM2151・OKIM6258 のコアを登録します。[CLI の例](render.md)と[制限事項](open-issues.md)も参照してください。

### FMP と PVI バンク

組込み YM2608 は両モードで同時刻のキーオフと再発音を区別します。SSG の主音量比は互換モードで25%、厳密モードで100%です。info の JSON では effective_ssg を確認できます。

FMC 形式1では SSG の2引数 63h をミキサー設定として扱います。互換モードではトーンとノイズを両方無効にした声だけを消音し、内部の音量変化は継続します。どちらかを有効にすると、その時点の音量に戻ります。厳密モードではミキサー設定をそのまま反映します。レジスタへの直接書込みは両モードともそのまま実行します。

Player 1.7 の FMP 対応ビルドは PC-98 の FMC 形式1〜3を形式値10、版は FMC 直後の1バイト、曲 ID は0として返します。先頭コメント行を曲名として表示します。製品版 1.2.0 や VGM_ENABLE_FMP=OFF の構成では利用できません。MDX や PMD と二重に成立する入力は拒否します。

probe 後に program_info と resource_name を確認します。ADPCM の音色参照がある場合は曲内の設定を使う場合も PVI バンク が必要です。拡張子がなければ .PVI を補います。表示された仮想名を大文字小文字も含めてそのまま add_resource に渡し、open_program で開始します。ライブラリはファイルを探索しません。PVI バンクの登録前から譜面上の本編時間を取得できます。既定のフェードは5秒です。

互換モードでは、YM2608 の ADPCM 用にサイズ付き PVI1 を警告付きで受け付けます。音色番号0〜127は曲内定義、128〜255はバンクの索引0〜127と共通 Delta-T を使います。PVI2 と同じく外部索引は32バイト単位で両端を含み、未登録 (0,0)、開始・終了の逆転、波形範囲外の参照は拒否します。0x210 のリトルエンディアン32ビット値は 0x214 以降の実バイト数と一致し、32バイトの倍数で32バイト以上256 KiB 以下である必要があります。PVI1 には終了位置補正を適用しません。厳密モードと PPZ8 には PVI2 が必要です。

PVI2 は先頭528バイトに128組の索引を含みます。YM2608 に転送する波形は最大256 KiB です。開始・終了は32バイト単位で両端を含みます。YM2608 用の外部索引の (0,0) を参照する場合は未対応です。リズム用の8 KiB ROM は別途 opna_rhythm で渡します。

互換モードでは、YM2608 が参照する全音色が先頭256 KiB に収まる場合、これより大きい PVI2 も登録できます。登録時に警告し、YM2608 への転送では超過部分を除きます。バンクを PPZ8 と共有する場合、PPZ8 は引き続き波形全体を使えます。容量制限には波形全体を算入します。厳密モードでは YM2608 用の波形が256 KiB を超えると登録を拒否します。

YM2608 用 PVI2 で、曲内定義の音色が1件だけ波形末尾直後から完全に欠ける場合、互換モードでは登録時に命令位置と音色番号を警告します。その音色の発音時には直前の ADPCM を停止し、次の有効な音色は通常どおり再生します。対象の索引が空で、先行する全定義が有効な索引と一致し、先頭から末尾まで隙間なく連続すること、要求範囲が256 KiB 以内で、ほかに有効な音色参照があることが条件です。厳密モードでは拒否します。

互換モードでは、曲内の終了位置が波形末尾をちょうど1ブロック超え、同番号の有効な PVI2 項目が同じ開始位置から波形末尾までを指す場合に限り、登録時に警告して終了位置を合わせます。厳密モードでは拒否します。両モードともバンク名が空の PPZ8 フラグだけでは再生を拒否しません。

FMC 形式2・3で PPZ8 フラグがありバンク名が空の場合、互換モードでは SSG の2引数ミキサー命令（63h）でトーンとノイズを両方禁止しても、そのパートが休符だけで終わるか、発音前に SSG に戻れば再生できます。PPZ8 の発音が必要になると、遅延指定がある場合はその遅延後に停止します。厳密モードでは両方を禁止した時点で停止します。4引数の 63h は両モードで未対応です。

公開済みの 1.3.0-rc.1 には PPZ8 の演奏機能がありません。対応ビルドでは名前付きの PPZ8 用 PVI2 も列挙・登録できます。通常用、拡張用の順に必要な名前だけを返し、同名なら一度の登録で両用途を検査します。登録順は自由です。PPZ8 用は 256 KiB を超える波形にも対応し、先頭から連続する索引を読みます。先頭の (0,0) は32バイトの波形です。拡張 PDZF はコメントの明示的な `using PDZF` と名前付き PPZ8 バンクが必要です。曲長を測定できても未登録の波形を参照すると再生は停止します。

YM2608 と別の 62,400 Hz ステレオトラックを `{VGM_PLAYER_PPZ8, 0}` で指定します。通常の PPZ8 はトーンとノイズの両方を禁止した SSG パートで使います。拡張 PDZF の声 ID は SSG が0〜2、全スロットをマスクした FM3 拡張が3〜5、リズム2組が共用で6です。7は未使用です。発音状態、設定音量（0〜15）、定位、波形番号、標本位置は valid_fields を確認してください。再生速度から音階は断定しません。左右ピークは声別消音前の値で、消音中も位相が進みます。シークは先頭から再実行します。この同期トラックを含む場合、レジスタ・PCM イベント通知は使えません。

明示的な PDZF 指示がない場合、4行目以降のコメントは Z8X の使用を示す場合があります。厳密モードでは再生を拒否します。互換モードでは警告して演奏を続けますが、全スロットがマスクされた FM パートで音符に達すると、未対応の Z8X 発音として停止します。

### MDX、PDX と PCM8

単声 ADPCM は互換・厳密の両モードで音符番号から直接 PDX の波形を選びます。FD 命令の引数は読み取りますが、バンクは切り替えません。FM パートの FD は音色を選択します。

PCM8 では通常 P〜W がそれぞれバンク0で始まり、FD で次の新規発音に使うバンク（0〜255）を選びます。タイで保持した音は変わりません。反復・曲末ループでも選択を保持します。Voice の instrument は発音開始時の通算番号（バンク番号 × 96 ＋ 音符番号）です。

互換モードでは PCM8 の全パートに FD がなく、バンク0の96項目がすべてゼロの場合に限り、譜面が参照する全音色を含む後続バンクを探します。該当するバンクが1つなら登録時に番号を警告し、全 PCM8 パートの初期バンクにします。候補がない場合や複数ある場合は拒否します。厳密モードや FD 00 の明示時には補正しません。

初期バンクを補正する場合や PCM8 パートに非ゼロの FD がある場合も、登録する PDX は1ファイルです。生データと LZX 展開後のどちらも、先頭波形までを96項目単位の索引として検査します。最大256組で、短縮索引は使えません。空きは位置・長さともに0、各波形は最大16,777,215バイトです。曲長測定に波形は不要です。未収録バンクでの新規発音は両モードでエラーになります。

PCM8 の互換モードでは、索引内で位置と長さがともに0の音色を新たに鳴らすとき、その音だけを同じ長さの休符として扱います。初回にパート、命令位置、バンク、音符番号を警告します。タイで保持中の音は変わりません。単一バンクでは譜面が参照する有効な音色が最低1つ必要です。厳密モードでは空き音色の発音を拒否します。

単一バンクの PDX の標準索引は96項目です。互換モードでは、最も早い波形の開始位置が8バイト境界にあれば、その位置までを短縮索引として検査します。空き枠がすべてゼロで、各波形が65,535バイト以下かつ索引直後からファイル末尾まで重複や隙間なく並ぶ場合に、元の番号を維持して受理します。登録後の警告を確認してください。厳密モードでは短縮索引を拒否します。

Player 1.7 の MDX 対応ビルドでは、形式 ID 8、版0、単曲 ID 0 です。製品版 1.2.0 や VGM_ENABLE_MDX=OFF の構成では認識しません。専用の識別子がないため、タイトル終端とパート表、命令境界を検査します。

FM の音程 LFO（EC）は両モードで通常波形0〜2と拡張波形4〜6に対応します。拡張波形の変移量は1/64半音単位です。鋸波（4）と矩形波（5）は変移0から、三角波（6）は変移1回分から始まります。

YM2151 のタイマー制御レジスタ（14h）への直接書込みは、互換・厳密とも FE 14 3A のみ対応します。書込みは譜面の順序どおりに音源へ渡し、テンポは FF または FE 12 で制御します。14h にほかの値を書き込むと再生が停止します。

単声 ADPCM と PCM8 では、互換・厳密とも音程 LFO の停止（EC 80）と音量 LFO の停止（EB 80）を受理します。単声 ADPCM は音程 LFO の波形0（EC 00）と再開（EC 81）も受理します。再開だけを指定しても再生速度は変わりません。PCM8 は音量 LFO の波形2（EB 02）も受理します。これらの設定では周期と深さを読み取りますが、発音中の音にも次の音にも変調をかけません。各 PCM パートで上記以外のソフトウェア LFO 設定や再開命令を実行すると再生が停止します。

互換モードでは、FM パートで最初の音色選択（FDh）より前に実行した音符を、同じ長さの休符として扱います。曲長測定でもこの時間を含め、最初の該当箇所を警告として通知します。音色を一度も選択しないパートでは、これらの音符は鳴りません。厳密モードは該当音符で再生を停止します。未定義の音色番号を明示した場合は両モードとも拒否します。

probe 後に警告と資源一覧を確認します。単声 ADPCM・PCM8 とも、全 PCM パートに音符がなければ、ヘッダーに PDX 名があっても要求一覧には載りません。両モードとも宣言名の検査は行います。休符や制御命令だけなら PDX は不要です。例えば一覧に B があれば、アプリで対応する B.pdx を読み、`p.add_resource("B", bank);` の後に `p.open_program(p.options());` を呼びます。宣言名に拡張子を追加しないでください。一覧が空なら登録は不要です。外部 PDX は未圧縮のバンクも X68000 用 LZX 0.42 の圧縮バンクも、そのまま登録できます。圧縮バンクは登録時に展開し、未圧縮の場合と同じ波形範囲の検査を行います。互換モードの単声 ADPCM では、譜面が参照する音色のうち1つ以上が有効なら、開始位置と長さがともにゼロの空き枠や短縮索引の範囲外を指す音符を同じ長さの休符として扱います。直前の音とタイを止め、演奏中の初回に MDX 内の命令位置と音色番号を警告します。単声の厳密モードではどちらも拒否します。PCM8 は両モードで短縮索引外の参照を拒否します。開始位置がゼロ以外で長さがゼロの音色を参照すると、どのモードでも登録に失敗します。MDX の単声と PCM8 はともに12ビットで ADPCM を復号します。VGM と ZMD の設定は変わりません。

PCM8 のパート P〜W では、ED 00〜04 は ADPCM、ED 05 は 15,625 Hz のモノラル符号付き16ビット PCM（上位バイト先行）を選びます。各値を −2047〜2047 に制限し、12ビット ADPCM と同じ音量基準で再生します。形式は次の新規発音から適用し、タイで保持中の音は変わりません。ED 05 で奇数バイト長の波形を鳴らすと両モードでエラーになります。単声 ADPCM の ED 05 と PCM8 の ED 06 以上は未対応です。

PCM8 の 62,500 Hz ステレオトラックは `{VGM_PLAYER_PCM8, 0}` で指定します。声 ID 0〜7 はパート P〜W に対応します。発音状態とキーオンを取得でき、定位と波形番号（instrument）は valid_fields を確認して使います。周波数と設定音量は無効です。メーターには声別ミュート前の左右ピークを使えます。シークは先頭から再実行します。

FM 8声は YM2151、単声 ADPCM は OKIM6258 を使います。組込み YM2151 は同じ時刻の離鍵と再発音を声ごとに処理します。既定は譜面から計測した本編と5秒のフェードです。譜面内フェードで全声が停止した場合は追加フェードを0秒とします。パート終了後も指定時刻まで音源を進めます。シークは先頭から再実行します。

### PSF1・MiniPSF の再生と情報取得

**同じ曲の中を繰り返し移動する場合**、組込みの PSF1・MiniPSF プレーヤーは演奏状態を自動で保存します。追加の API 呼出しは不要です。例えば60秒まで生成してから15秒へ戻ると、12秒の保存点が残っていれば、そこから3秒分だけ再実行します。まだ生成していない区間は実行が必要です。シーク先の上限は従来どおり先頭から600秒です。

- 通常再生中とシーク中に、4秒ごとに最大20点を保持します。満杯になると保存した順に古い点を捨てます。目標以前に使える点がなければ先頭から再実行します。
- 追加のデータ領域は再生ごとに既存の `memory` 予算の残量と64 MiBの小さい方が上限です。復元準備などに4 MiB、1点当たり3 MiBを見込み、残量が7 MiB未満なら保存しません。保存や復元のためのメモリを確保できないときは、その再生では以後保存を停止します。
- 先頭に戻すと保存点を破棄します。トラックのゲイン、トラックや声のミュート・ソロを変更した場合も破棄し、現設定で先頭から再実行するまで保存を再開しません。保存点は別の再生やファイルには引き継ぎません。
- イベント通知を登録している間は先頭から再実行します。Voice 状態やピークの照会、トラック別の PCM 取得には保存点を利用できます。シーク後は試料の情報を再取得してください。

Player 1.7 の `probe` と `vgmplay info song.psf --songs --json` で PSF1 の曲名・作者・時間を取得できます。曲 ID は0、一覧では `song.psf,1` または `song.psf,$00` です。演奏時間とフェードは個別に明示値、一覧、タグ、既定値（180秒と5秒）の順で解決します。`chip(0)` は VGM_PLAYER_SPU（0x101、インスタンス0、33868800 Hz）、`volume(0).effective_main` は符号付きの volume（省略時1）です。ReplayGain は加算しません。

対応範囲内の PSF1 プログラムでは、`open_program`、一覧経由の `open_entry`、`vgmplay play song.psf`、`vgmplay render song.psf --rate 44100 -o out.wav` を使用できます。SPU は24声を44.1 kHz ステレオの1トラックにまとめ、volume を一度だけ適用します。ゲイン、ミュート、ソロ、tap に対応します。単体と MiniPSF のどちらでも声 ID 0〜23 の状態、左右ピーク、ミュート・ソロを利用できます。外部コアとレジスタ通知はありません。残響は共有 RAM と32語の設定を使う近似です。BIOS 代替は InitHeap の範囲登録（割当てなし）、setjmp の48バイト保存・直接復帰、HookEntryInt の保存領域登録・VBlank と DMA4 完了およびタイマー2の配送、ChangeClearPAD(0)、ChangeClearPAD(1)、ChangeClearRCnt(2,0)、ChangeClearRCnt(3,0)、ChangeClearRCnt(3,1)、CD 未初期化時の `_96_remove()`（A0/72）、EnterCriticalSection、ExitCriticalSection、`OpenEvent(0xF0000009, 0x0020, 0x2000, 0)`、`EnableEvent`、`DeliverEvent(0xF0000009, 0x0020)`、`WaitEvent` の即時復帰、`TestEvent`、`ReturnFromException` に限ります。タイマー2の `OpenEvent(0xF2000002, 2, 0x1000, callback)` も1件まで扱います。callback はゼロ以外の4バイト境界の RAM 番地です。SPU と合わせて CPU ごとに無効状態で16件まで登録でき、満杯時は `0xFFFFFFFF` を返します。`EnableEvent` は発行済みの対象枠だけを有効化し、未発行・不正な値でも1を返します。`DeliverEvent` はSPU の全有効枠を通知済みにします。再通知は蓄積せず、再有効化でも通知済み状態を維持します。`WaitEvent` は指定した枠の通知だけを消費し、有効のまま1を返します。発行済みの無効枠には0を返します。有効で未通知の枠では待機に対応していないため停止します。`TestEvent` は同じ通知を消費し、未通知・無効なら0を返します。どちらも未発行のハンドルは診断して停止します。ENDX0・ENDX1 への16ビット書込みはフラグを変更しません。DEV4（`0x1F801014`）は初期値 `0x200931E1` で整列32ビットの読書きに対応します。設定によらず DMA4 は1語4周期です。ChangeClearRCnt は旧設定を返します。タイマー2は0のみ、VBlank は0と1を受け付け、初期値はどちらも0です。設定操作では保留中の割込みを消去しません。通常例外入口が空で、設定1のまま VBlank の自動確認が必要になると、他の割込みとの同時保留時も診断して停止します。通常例外入口が空でタイマー2（IRQ6）の通知が有効なら、ゲストのコールバックを呼びます。未指定時は復帰後に IRQ6 のみ自動確認します。この自動確認が有効でフックが登録されている場合、ゲストが確認する VBlank（0x41）、DMA4 完了（0x48）、またはその両方（0x49）がタイマー2と同時に保留されると、タイマー2を先に処理します。復帰後に残った要求を再判定し、DMA4 と VBlank の両方が残れば1回のフックで扱います。明示の ChangeClearRCnt(2,0) では単独要求時にコールバックが終了すると、割込みを確認せずに登録フックへ進みます。登録済みで通知が無効な場合（登録直後を含む）、受理時に IRQ6 だけが有効なら、既定では IRQ6 のみ自動確認し、コールバックもフックも呼ばずに復帰します。未登録の場合や通知無効で手動確認を指定した場合は、単独要求を直接フックへ渡します。タイマー2イベントが未登録で、ChangeClearRCnt(2,0) を指定し、VBlank もゲストが確認する場合、有効な要求がこの2つだけ（0x41）なら、両方を保留したまま登録フックへ1回渡します。ゲストが確認しなかった要求は復帰後に再判定します。`DisableEvent` は登録済みタイマー2だけを対象に通知を止めて1を返します。登録は残り、同じハンドルで再有効化できます。タイマーのポーリングは未対応です。通常例外入口の先頭8語がすべてゼロの場合のみ、分岐遅延スロット外の SYS(01h) で割込みを禁止し、SYS(02h) で許可します。自動確認が無効の場合、この空の入口では VBlank（IRQ0）と DMA4 完了（IRQ3）を扱い、両方が保留中でも登録した保存領域から12語を読み、13周期の近似で1回フックへ移ります。割込み確認はゲストが行います。他の SYSCALL や割込み要因、未登録・多重例外は診断して停止します。PAD・カード処理は未起動のため、ChangeClearPAD はどちらの指定でも保留中の割込みを消去しません。登録は CPU ごとにゲスト番地を保持し、リセットで解除します。`ReturnFromException` はフック処理中の分岐遅延スロット外でのみ、中断時の EPC から再開します。ゲストの書込みと通知状態は保持します。下記の互換処理を除き、その他の BIOS 呼出しや未対応の命令・機器操作は再生中でも診断して停止します。情報取得の成功だけでは再生可否は分かりません。VGM_ENABLE_PSF1 または VGM_ENABLE_BUILTIN_CORES が OFF の場合は情報取得だけが可能です。

互換モードでは、左右の主音量値（0x007F）を両方とも出力先アドレスとして渡す特定のドライバー処理を識別します。通常例外入口が空の場合に限り、左右の不正な半語書込みを各1回だけ抑止し、警告を1件通知します。厳密モードではアドレス例外を維持します。その他の不整列書込みにはこの補正を適用しません。44.1 kHz 出力で指定時間がフレームの途中で終わる場合、ゲストの実行時間を延長せず、最後に完了した左右の標本を最終フレームにも使用します。

PSF1 の互換モードでは、特定の初期化処理に限り警告付きで次の動作を行います。RAM からゼロを読み込んだ直後の分岐で、新しい値を比較に使う命令列が2種類あります。また、27語を書き換える特定の起動ループでは、ロード値を直後の XOR に反映し、分岐成立時は遅延スロットのジャンプより分岐先を優先します。このループで生成した呼出し列に限り SetMem からメモリを変更せず復帰します。一般の SetMem は未対応です。他のロードは通常の遅延を維持します。SPU の声別 ADSR 設定はリトルエンディアンの該当バイトを読み出せます。CD-ROM はコマンド未発行の初期操作だけを扱い、COMMON_DELAY の設定値 0x1325 は保持しても待ち時間を変えません。SPU レジスタの先頭から連続してゼロを書き込み、転送制御が0になった場合は、通常値4に戻るまで転送できません。BIOS の `strcat` は空文字列の追加だけを処理し、読出し専用の `sim:` への `open` は失敗値 −1 を返します。ホストのファイルは開きません。厳密モードではこれらの補正を行いません。

再生中の割込み処理で、特定のドライバー命令列が索引75から番地0を呼び出す場合があります。引数・表の内容が一致し、番地0から0x9Fまでがすべてゼロの場合に限り、互換モードでは呼出しを省略し、リセット後の初回だけ警告します。遅延スロットは実行しますが、本来の制御効果が失われる可能性があります。厳密モードでは呼出し元の PC と索引を報告して停止します。

圧縮データの CRC32、展開上限（ヘッダー込み2,033,664バイト）、PS-X EXE の配置と入口を検査します。タグは [TAG] を含め最大50,000バイト。ASCII または utf8=1 の UTF-8 を使用してください。互換モードのみ未指定の非 ASCII を Windows-31J として解釈し、SP が0なら 0x801FFF00、地域不明なら60 Hz を警告付きで補います。_refresh=50 または60は地域より優先します。PSF2 は未対応です。

単体 PSF1 では本文の宣言長が正で、宣言範囲の後に非ゼロのデータがある場合、互換モードは警告して展開後の本文全体を使用し、厳密モードは拒否します。余りがすべてゼロなら宣言長を使用します。宣言長がゼロの場合や実際の本文より大きい場合は、どちらのモードでも拒否します。

一覧で拡張子が .minipsf の場合は `song.minipsf::PSF,1` のように形式を明記します。MiniPSF は `vgmplay info song.minipsf` で不足名を確認し、例えば `vgmplay render song.minipsf --resource lib/base.psflib base.psflib -o out.wav` とします。ファイルは自動探索しません。API では `program_info().resources` 件の `resource_name(i)` を調べ、未登録の名前に `add_resource(name, bytes)` で PSF1 全体を渡します。登録後は子から見つかった名前も末尾に追加されるので再列挙してください。CLI でも親から順に指定します。失敗した登録は再試行できます。全件供給前は開けません。`--resource` の引数は仮想名、ローカルファイルの順です。

タグの逆斜線を / に直し、参照元の仮想ディレクトリから解決します。登録名は大文字・小文字を区別する相対 UTF-8 名で、絶対名、コロン、空要素、. と .. は使えません。上限は本体を含め深さ8、外部64名、重複適用込み256回です。循環は拒否します。先行の `_lib`、本体、`_lib2` 以降の番号順に、子の穴をゼロとして上書きします。PC・SP は先行をたどった最深の EXE、表示・音量・時間は本体から取得します。地域と更新周波数は本体を優先し、なければ入口側を使います。互換モードだけが欠番以後を警告して無視し、依存付きの各層で本文不足または宣言外の非ゼロ値があれば警告して実長を使います。

### SPC の再生と情報取得

Player 1.7 は単体 SPC v0.30 を形式6、版30、単曲 ID 0 として認識します。標準ビルドでは `probe` 後に `open_program` で保存時点から再開します。組込みコアまたは `VGM_ENABLE_SPC` が無効なら情報取得のみ可能です。CLI では `vgmplay info song.spc --songs --json` で曲名・作者と時間を確認できます。外部一覧では `song.spc,1` または `song.spc,$00` を指定します。

S-DSP は32 kHz ステレオの同期トラック1本です。SPC のみ `VGM_PLAYER_S_DSP`（0x100）、インスタンス0で初期ゲイン・音量・ミュート・ソロ・tap を指定できます。VGM の音源一覧をこの番号で参照しないでください。声 ID 0〜7 の状態、左右ピーク、ミュート・ソロを利用できます。コア交換・レジスタ通知には対応しません。シークは保存状態から共有 RAM とタイマーを含めて再実行します。

時間は本編とフェードを個別に解決し、本編時間を計算できる完全な xid6 と明示されたフェード時間は、それぞれ ID666 より優先します。導入時間が省略されている場合、ID666 の本編時間も未設定で、ループ時間と反復回数がともに正なら、ループ時間×反復回数に終了時間（符号付き、省略時0）を加えて本編時間を補います。導入時間自体は未設定のままです。両者の出典は VGM_TIME_TAG です。ID666 で形式不明の全 NUL は未設定、数字の0や判別済みバイナリの0は明示値です。破損した xid6 は既定で警告して全体を除外し、strict では拒否します。状態本体が 0x10200 バイト未満なら両モードで拒否します。

### NSF の選曲と再生

nsf_mix() の declared_mask は NSF ヘッダー 7Bh の宣言、synchronous_mask は NES APU:0 に合成する部分です。残りは独立トラックです。apu_gain は1、expansion_gain[0〜5] はビット順に VRC6、VRC7、FDS、MMC5、N163、Sunsoft 5B の基準倍率です。宣言時は順に 1、4、1.5、1.5、4、4、未宣言は0です。VRC6 と MMC5 は DAC 換算後、FDS はフィルター込み、N163 は最大振幅を APU 矩形波1声に合わせた値、VRC7 と 5B は各コア出力が基準です。倍率には利用者の音量設定を含みません。発音の有無、音源間の実際の音量比、コアの利用可否は示しません。

Player 1.7 は NSF v1 の内蔵 APU（パルス2声、三角波、ノイズ、DMC）を再生します。probe 後に program_info で曲数と初期曲を確認し、open_program で初期曲または0始まりの ID を、open_entry で外部一覧の行を選びます。NTSC と PAL の周期に対応し、両対応の入力は地域フラグの bit 0（0 は NTSC、1 は PAL）に従います。拡張は VRC6、VRC7、FDS、MMC5、N163、Sunsoft 5B を任意に組み合わせられます。未対応の拡張や必要なコアの欠落がある場合、両モードとも部分再生は行いません。

VGM_ENABLE_NSF、VGM_ENABLE_BUILTIN_CORES、VGM_CORE_NES がすべて有効な場合に実行できます。無効時も情報取得は可能です。5B は AY8910:0、VRC7 は YM2413:0 の通常トラックとして追加され、対応コアが必要です。VRC7 対応の emu2413 を登録・選択した場合は required_bank が VGM_PLAYER_VRC7 を返し、一覧から開く場合も同じ音色指定を使えます。CPU と同期する NES APU:0 は 96 kHz モノラルの1トラックです。VRC6 の矩形波2声と鋸歯状波、FDS の波形音源、MMC5 の矩形波2声と PCM、N163 の1〜8声はこのトラックに加算され、APU とまとめて音量・ミュートを制御します。コアの交換とレジスタ通知には非対応です。track の core.id・version・revision・license は空文字列、要求・提供能力は0です。

NSF の NES APU:0 は内蔵5声の Voice とピークを提供します。ID 0・1は矩形波、2は三角波、3はノイズ、4はDMCです。矩形波と三角波は有効な周期から基準 Hz を取得できます。LEVEL は矩形波・ノイズの包絡適用音量（0〜15）、DMC の DAC 値（0〜127）です。三角波の LEVEL と DMC の KEY_ON・ACTIVE は未提供です。三角波のピークは VGM と同じく補間後の最大値256を1とします。

拡張は宣言された群だけを列挙します。下記の固定 ID には欠番があるため、操作には voice が返す ID を使ってください。NES APU:0 での solo は同じトラックの内蔵声と同期拡張に適用されます。VRC7 と 5B はそれぞれ独立したトラックです。

| ID | 声 | 基準 Hz（C は地域別 CPU クロック） | LEVEL |
|---|---|---|---|
| 5・6 | VRC6 矩形波 | C / (16 × (シフト後周期+1))。停止・定値出力では無効 | 0〜15 |
| 7 | VRC6 鋸歯状波 | C / (14 × (シフト後周期+1))。停止時無効 | なし |
| 8 | FDS 波形 | 現行コアの無変調時の C × freq / 4194304。停止・波形書込み中・freq=0 は無効 | 有効ゲイン 0〜32 |
| 9・10 | MMC5 矩形波 | C / (16 × (周期+1))。短周期も有効 | 包絡適用後 0〜15 |
| 11 | MMC5 PCM | なし。KEY_ON・ACTIVE も未提供 | DAC 0〜255 |
| 12〜19 | N163 波形 | C × F / (15 × N × 65536 × L) | 0〜15 |

N163 は8枠を固定で列挙します。ID 12から順に RAM 0x78、0x70、…、0x40 に対応します。N は現在の使用声数、F は18ビット位相増分、L は波形長（4〜256標本）です。ACTIVE は現在の巡回対象を示し、KEY_ON は未提供です。巡回対象外または F=0 の声は周波数無効です。声数を減らしても mute 設定は残ります。時分割 DAC は更新まで直前の声の出力を保持します。声ごとに保持値を符号付きで積算し、96 kHz の標本区間全体の CPU サイクル数で割ってから絶対値を測ります。

拡張のピークには nsf_mix の倍率を反映し、VRC6・MMC5・N163 は共有 DC 除去前、FDS は専用フィルター後に測ります。消音しても位相、波形や音量の読戻し、PCM の読出しと割込みは維持します。

内蔵5声のバス0のピークは声別 mute 後、非線形ミキサー直前の各入力を個別のフルスケールで割った絶対値最大です。DAC の保持値を含み、聴感上の無音時にも値が残り得ます。声間の音量比や合成後の振幅は表しません。完成標本はレンダラーへの引渡し時に集計します。状態は CPU の先読み位置を示します。消音しても DMA と IRQ は進み、フィルター履歴は残ります。

### HES の選曲と再生

Player 1.7 は HESM v0 の初期曲、MPR と DATA の配置を検査します。選択範囲は0〜255で、総曲数は不明です。内蔵一覧は空です。外部 HES 行を resolve すると曲名と時間を補えます。配置の重複と予約値の非ゼロは strict で拒否し、互換モードでは警告して後の DATA を優先します。

probe 後に open_program で初期曲または指定した ID を、open_entry で外部一覧の選択行を開きます。本編とフェードは個別に明示指定、一覧、既定値（180秒と5秒）の順で決まります。HuC6280 の常駐ループと初期化後の割込み待ちを扱い、内蔵 PSG を鳴らします。実行には VGM_ENABLE_HES と HuC6280 音源コアが必要です。実行を無効にしたビルドでも曲情報を取得できます。

### KSS の対象範囲

非圧縮 KSCC と追加長0または16の KSSX が対象です。標準構成ではリトルエンディアンの Z80 実行と AY8910（1,789,773 Hz）を使用します。外部 BIOS や資源は不要です。VGM_ENABLE_KSS=OFF でも probe と info は利用でき、open_program は VGM_UNSUPPORTED になります。Player 1.5 以前は KSS を認識しません。

- MSX PSG、RAM、8 / 16 KiB バンクに対応します。SEGA モードと MSX-AUDIO は未対応です。実行中の未対応操作で pull や seek が失敗することがあります。probe 成功は全曲の再生を保証しません。
- KSCC で初期データ末尾（バンクなし）または最後のバンクの一部が欠けていると、strict は拒否し、互換モードは警告して未供給領域を読む時点で停止します。曲数不明では0〜255が選択範囲ですが無音の番号もあります。
- 非 RAM モードまたは追加バンクがある場合は PSG の次に SCC:0（SCC_PLUS）を候補として表示します。実際の使用は曲によります。9800h〜988Fh（声4・5は波形共有）と B800h〜B8AFh（独立波形）の書込みを同じ5声に反映します。RAM モードでは追加 ROM が選択された窓だけが対象です。実機の有効化操作は不要です。自動選択で組込み候補がなければトラックを省き、初回の有効書込みで停止します。コア明示指定の失敗は開始時に通知します。
- MSX の FMPAC 宣言（0Fh の bit 0）があれば YM2413:0 が必要です。7Ch の下位6ビットで選択し、7Dh に書き込みます。未宣言の使用や読戻しはできません。emu2413 と ymfm.opll で内蔵音色と任意の外部音色を使えます。SCC と YM2413 は各 3,579,545 Hz です。
- INIT と各 PLAY の実行は仮想1秒までです。通常60 Hz、KSSX の PAL 指定は50 Hzです。前回の復帰前に過ぎた PLAY は飛ばし、初回に警告します。

## 曲一覧とプレイリスト（Player 1.7）

probe 後に catalog() を確認します。VGM・VGZ・S98・SPC・PSF1・MDX・FMP・ZMD は単曲です。KSSX の16バイト拡張では first〜last の両端を含む曲数を返します。追加長0では has_count=0、list_count=0 です。0〜255 は選択範囲です。song_at(index) は一覧位置、song_info(id) はドライバー番号から照会します。

外部一覧は入力と独立しています。次の例では先頭行が KSS を参照すると仮定します。実際には row.file と row.format を確認し、アプリで対応するファイルを読み込みます。resolve は再生前に有効な時間と出典を返します。各呼出しの失敗は PlayerError で扱います。

```cpp
// list_bytes: UTF-8 M3U8. kss_bytes: the first row's file, read by the application.
auto rows = vgm::Playlist::parse(list_bytes, VGM_M3U8);
auto row = rows.entry(0);
vgm::Player p;
p.probe(kss_bytes);
auto song = p.resolve(&rows, 0);
p.add_standard();
p.open_entry(p.options(), rows, 0);
```

[CLI と一覧の記法](render.md)・[関数と寿命](player-reference.md) を参照してください。

## 保存済み音源 ID の移行

ハンドル生成時の関数表で番号体系が決まり、個別出力、診断、Voice・Peak・PCM の各操作にも適用されます。chip() または track() が返したキーをそのまま使ってください。C++ ラッパーは 1.7 を要求します。新しい C ヘッダーで明示的に 1.6 を要求する場合は VGM_PLAYER_1_6_ で始まる定数を使います。

| 音源 | Player 1.6 | Player 1.7 |
|---|---|---|
| S-DSP | 0xF0 | 0x100 |
| SPU | 0xF1 | 0x101 |
| PCM8 | 0xF2 | 0x102 |
| PPZ8 | 0xF3 | 0x103 |

保存時は ABI 版を併記し、ID には16ビット以上を確保してください。1.6 で上記の音源を保存したと確認できる場合だけ表に従って変換し、インスタンスは0を維持します。由来が不明な場合は再列挙してください。1.7 は 0〜255 を VGM 用に確保し、旧番号の指定を拒否します。対応音源はビルドに依存します。プラグイン ID と声番号は変わりません。
