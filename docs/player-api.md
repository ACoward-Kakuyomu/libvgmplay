# Player API 1.4

[English](player-api.en.md)

[導入](quickstart.md) ・ [関数と型](player-reference.md) ・ [実践例](player-guide.md) ・ [配置と配布条件](distribution.md)

製品 1.0.0 から同じ major の C ABI を後方互換に保つ。対象は同じ OS・CPU・呼出規約での `vgm_get_player_api` と共有型を含む公開契約。C++20 ラッパーはソース互換を基本とする。開発版から移行する場合は正式版のヘッダーとライブラリを揃えて再ビルドする。

## インストール先からの利用

Player 1.4 を使う場合は `find_package(libvgmplay 1.1.0 CONFIG REQUIRED)` で製品版 1.1.0 以上の 1.x 正式版を選ぶ。複数の版があるときは `libvgmplay_DIR` を目的の prefix の lib/cmake/libvgmplay に設定し、VERSION.txt と照合する。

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

- `<vgm/player.h>` を使用。公開シンボルは `vgm_get_player_api` だけ。VGM_CALL は Windows で __cdecl。標準の構造体配置で呼ぶ。`vgm_get_player_api(VGM_PLAYER_MAJOR, VGM_PLAYER_MINOR)` で 1.4 を要求し、異なる版や NULL、短い表を拒否する。テーブルはライブラリ所有でアンロードまで有効。すべてのハンドル破棄後にアンロードする。
- create で曲ごとに作り、途中失敗時も同じテーブルの destroy で解放する。destroy(NULL) は安全。ハンドルは単一スレッドで順に操作する。コールバックからの再入・例外送出は禁止。C++ の Player は RAII で破棄し、エラーは呼出側で PlayerError に変換する。C ABI には例外を通さない。
- サイズ付き入出力はゼロ初期化し、先頭の struct_size にその型の sizeof を設定する。指定した型より短い領域は拒否する。defaults で limits と options の片方または両方に既定値を受け取る。未指定の probe の limits、open の options は NULL 可。
- 入力バイト列・UTF-8 の NUL 終端文字列は呼出し中だけ保持する。probe と open は必要な入力をコピーする。出力文字列は借用で、次のハンドル操作までに必要分をコピーする。出力 PCM は呼出側所有。通知のイベント・メモリ・WAV バイト列は同期呼出し中だけ有効。user は登録解除または破棄まで呼出側で維持する。
- VGM_OK 以外では次の操作前に last_error で status、message、has_source・has_chip・has_opcode に対応する位置と識別子を読む。warning_count と warning で曲と再生の警告を順に取得する。create、defaults、照会関数の引数不正は戻り値で判定する。

## Player の操作

| 目的 | Player の対応 |
|---|---|
| 登録と選択 | add_standard、信頼した絶対パスだけを load、core_count と core で対応組を列挙。choose は chip と instance、全インスタンスなら VGM_PLAYER_ALL_INSTANCES。明示指定失敗時は代替しない |
| 入力 | probe で VGM または VGZ を1曲保持。info、chip、warning は音源登録なしでも使用可。C++ は互換モードが既定。厳密な解析は `player.probe(bytes, VGM_PLAYER_STRICT)`。C はモードを明示する |
| vgm_player_options | defaults または C++ の options() で 48 kHz、帯域制限 SRC、等倍を取得。YM2413 / VRC7 は内蔵音色で再生可能。差し替え時は登録・選択後に required_bank を照会。OPNA は opna_rhythm に8192バイト、CRC 指定時は check_crc も1。initial_gain は open 前に設定 |
| 生成 | open 後に position、track、control、pull、seek、seek_seconds。C の容量と実長はステレオフレーム数、C++ span は交互配置 float の要素数。正常時の実長0は終了。tap にはマスターと同じ容量以上の別領域を渡す |
| ループ | AUTO は曲の設定、REPEAT の repeats は追加回数。UNBOUNDED で上限なしなら has_total が0、total_frames は UINT64_MAX。limit_ticks は 44100 Hz 単位、0は上限なし |
| モニター | observe に NULL を渡して解除。write と memory が共に NULL ならシークのリセット。replay と stream を区別。voice_count と voice で声を列挙し、voice_state と voice_control は対応コアのみ。mute と solo は 0 / 1 |
| write_wav | 現在位置から有限長の残りを S16 または F32 で同期出力。sink が VGM_OK 以外を返したら VGM_SINK_ERROR で中断 |

無期限再生でも DAC stream の書込み上限はセッション累計で既定 2^30 回。毎秒88,200書込みなら約3時間23分で超過する。複数 stream とチャンネル選択も合算する。長時間使う場合は probe に渡す vgm_player_limits の stream_writes を調整する。

probe 後に各チップの添字で Player::volume(i) を呼ぶと、コアを開かずにファイル音量と組込み SSG 補正を確認できる。[音量のリファレンス](player-reference.md) を参照。この機能には Player ABI 1.1 が必要。既存の 1.0 利用者には従来の関数表を返す。

## Voice 対応表（任意拡張 1.0）

現行の全48 ID はホストの音源別制御と PCM 取得の対象。次の25コアで声を列挙して状態を取得でき、うち4コアでは制御もできる。その他の標準コアは Voice 非対応。外部コアは VGM_EXT_VOICE の照会結果に従う。SDK の [拡張契約](plugin-sdk.md) も参照。

上記の音源別 PCM 取得とは別に、C140 系・MultiPCM・RF5C68/164 では [PCM 声の位置・速度・素材](player-reference.md) を観測できる。速度は発音周波数ではない。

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
| mame.huc6280 | ID 0〜5 | LEVEL は声別音量下位5ビット。PAN は主音量と声別バランスを含む有効な左右経路。ACTIVE は出力有効かつ経路あり | 読み取り専用 |
| mame.scc | SCC・SCC+ の波形 0〜4 | KEY_ON はキー指定、LEVEL は音量下位4ビット。周期値が9以上で周波数が有効、さらにキー有効かつ音量非ゼロで ACTIVE | 読み取り専用 |
| emu2149 | AY8910・YM2149・AY8914 の A〜C は ID 0〜2 | ゲート・パン・基準 Hz、LEVEL は音量レジスタ下位5ビット（AY8914 は6ビット） | 読み取り専用 |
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
- voice_state(key, id) の time はコアの時刻。次のコア生成分から変更するため、先読み済みの PCM とデバイスキューには以前の音が残る。NES では共有フィルターの履歴も残る。消音中も内部計算は続行する。seek では現設定で最初から演奏を再実行する。過去の操作履歴は再生しない。
- 状態の valid_fields が示す値だけを使う。基準 Hz はクロックと周期レジスタ由来で、ビブラート等を含む実測音程とは異なる。`level` の意味は上のコア別対応表を参照。例えば NES ではパルス・ノイズの音量、DMC の DAC 値、FDS のゲインを表す。NES は声別ピークを提供しない。非線形混合があるため単独音の和との一致を保証しない。

## 音色の指定

音色は open のオプションで指定する。任意旋律には melody_mode = 1、YM2413 の打楽器の差し替えには opll_rhythm を設定する。[版と引数の検査](player-reference.md) と [実例](player-guide.md) を参照。コアの license はコードを示す。外部音色の許諾条件は別途管理する。

## Voice Peak

標準51コア中49コアで利用可能（一部は下記の経路に限定）。tetorica.nes は非線形混合後の信号を分離できず、tetorica.pwm は左右の DAC を独立した発音チャンネルとみなさないため対象外。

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
