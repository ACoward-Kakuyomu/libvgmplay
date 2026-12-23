# Player API 1.0

[English](player-api.en.md)

[導入](quickstart.md) ・ [関数と型](player-reference.md) ・ [実践例](player-guide.md) ・ [配置と配布条件](distribution.md)

製品 1.0.0 から同じ major の C ABI を後方互換に保つ。対象は同じ OS・CPU・呼出規約での `vgm_get_player_api` と共有型を含む公開契約。C++20 ラッパーはソース互換を基本とする。開発版から移行する場合は正式版のヘッダーとライブラリを揃えて再ビルドする。

## インストール先からの利用

`find_package(libvgmplay 1.0 CONFIG REQUIRED)` は 1.0 以上の 1.x を選択する。1.0.1 に限定する場合は `find_package(libvgmplay 1.0.1 EXACT CONFIG REQUIRED)` を使う。複数の版があるときは `libvgmplay_DIR` を目的の prefix の lib/cmake/libvgmplay に設定し、VERSION.txt と照合する。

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
    p.open(); // 外部データ不要の曲
    float stereo[1024];
    while (auto frames = p.pull(stereo)) {
        // stereo の先頭 frames * 2 サンプルを出力する
    }
}
```

同梱の share/libvgmplay/examples/player は 64 KiB 未満で 800 フレーム以上の曲を対象に、C11 と C++20 で先頭 800 フレームとシーク後の一致を確認する。各実行例の引数は入力ファイルと出力先の raw ファイル。cpp_shared はさらに共有ライブラリの絶対パスを取り、ロード先を照合する。

## C11 の呼出規約と所有権

- `<vgm/player.h>` を使用。公開シンボルは `vgm_get_player_api` だけ。VGM_CALL は Windows で __cdecl。標準の構造体配置で呼ぶ。1, 0 を渡し、異なる版や NULL、短い表を拒否する。テーブルはライブラリ所有でアンロードまで有効。すべてのハンドル破棄後にアンロードする。
- create で曲ごとに作り、途中失敗時も同じテーブルの destroy で解放する。destroy(NULL) は安全。ハンドルは単一スレッドで順に操作する。コールバックからの再入・例外送出は禁止。C++ の Player は RAII で破棄し、エラーは呼出側で PlayerError に変換する。C ABI には例外を通さない。
- サイズ付き入出力はゼロ初期化し、先頭の struct_size にその型の sizeof を設定する。1.0 の型より短い領域は拒否する。defaults で limits と options の片方または両方に既定値を受け取る。未指定の probe の limits、open の options は NULL 可。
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

## Voice 対応表（任意拡張 1.0）

現行の全48 ID はホストの音源別制御と PCM 取得の対象。次の4コアでは個別の声を列挙し、状態を取得して制御できる。その他の標準コアは Voice 非対応。外部コアは VGM_EXT_VOICE の照会結果に従う。SDK の [拡張契約](plugin-sdk.md) も参照。

| コア | voice_id と名称 | 状態で有効な値 | 消音位置 |
|---|---|---|---|
| emu76489 | 0〜2 Tone、3 Noise | 左右経路、減衰値、周期値が2以上の Tone の基準 Hz | ステレオ加算の入力 |
| emu2413 | VRC7 は FM 0〜5 のみ。YM2413 は 0〜8 FM、リズム時は末尾3 ID の役割が変化 | key-on、旋律の基準 Hz・音色番号・減衰値 | 各声計算後のモノラル和 |
| ymfm.opll | emu2413 の YM2413 と共通 | emu2413 と共通 | 消音群も計算し、加算先を分ける |
| tetorica.nes | 0・1 Pulse、2 Triangle、3 Noise、4 DMC、FDS 付きのみ5 Wave | ゲート・長さ等に基づく active、Pulse・Triangle の基準 Hz、Triangle 以外の内部音量値、DMC の読出し番地 | APU は非線形表の前、FDS は加算前 |

YM2413 の ID 6 はバスドラム、7 はハイハットとスネア、8 はタムとシンバルに切り替わる。ID と設定は維持し、動作中の種類は state.kind で判別する。ペアの key-on は少なくとも一方のオンを示す。リズム時のペア内の個別制御はできない。

- voice_count(key) と voice(key, index) で列挙する。各要素の mute / solo は指定値。voice_control(key, id, field, enabled) は同じ音源・instance 内で合成し、複数 solo と mute 優先を許す。solo は全声を消音制御できる場合のみ有効。
- voice_state(key, id) の time はコアの時刻。次のコア生成分から変更するため、先読み済みの PCM とデバイスキューには以前の音が残る。NES では共有フィルターの履歴も残る。消音中も内部計算は続行する。seek では現設定で最初から演奏を再実行する。過去の操作履歴は再生しない。
- 状態の valid_fields が示す値だけを使う。基準 Hz はクロックと周期レジスタ由来で、ビブラート等を含む実測音程とは異なる。level は PSG / FM の減衰値、NES のパルス・ノイズ音量、DMC の DAC 値、FDS のゲイン。実測ピークは提供しない。非線形混合があるため単独音の和との一致を保証しない。

## 音色の指定

音色は open のオプションで指定する。任意旋律には melody_mode = 1、YM2413 の打楽器の差し替えには opll_rhythm を設定する。[版と引数の検査](player-reference.md) と [実例](player-guide.md) を参照。コアの license はコードを示す。外部音色の許諾条件は別途管理する。
