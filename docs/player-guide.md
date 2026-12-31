# Player をアプリに組み込む

[English](player-guide.en.md)

[クイックスタート](quickstart.md) の作業ディレクトリと demo.vgm を使う。実装は runtime/share/libvgmplay/examples/guide/main.cpp。C11 の入口と破棄の例は隣の player/play.c にある。こちらは先頭800フレームを比較するための小曲専用の例。曲全体には guide を使う。

## ファイルを読み、WAV を保存する

```sh
./guide-shared/guide wav demo.vgm tail.wav --seek 24000
./guide-static/guide wav demo.vgm twice.wav --loops 1
```

最初の例は48 kHz で先頭0.5秒を飛ばし、残り24000フレームを保存する。次は追加1周で96000フレーム。--seek の単位は出力フレーム。--loops を省くとヘッダーのループ設定に従う。入力は拡張子に関係なく VGM または gzip 圧縮の VGZ を渡せる。

1. limits().input までのバイト列を読み probe する。情報表示だけならここで info()、chip(i)、warning(i) が使える。
2. add_standard() で組込み音源を登録する。たとえば標準 YM2413 の instance 0 に ymfm を明示するときは `player.choose({VGM_CHIP_YM2413, 0}, "ymfm.opll")` を音色照会より先に呼ぶ。失敗時に自動で他のコアへ移らない。
3. options() に設定を加えて open する。追加周回数を指定するときは loop_mode を VGM_PLAYER_REPEAT にして repeats を設定する。終端の fade_seconds は総尺の内側。無期限再生はループ点のある曲で VGM_PLAYER_UNBOUNDED を選び pull を繰り返す。WAV 保存には limit_ticks を指定して有限にする。
4. seek 後、write_wav が同期的に渡すバイトをそのまま順に書く。例はヘッダー付き float32 WAV。整数16ビットにする場合は VGM_PLAYER_S16 に変える。既存出力は上書きしない。途中で失敗した出力は使用せず、ディスク容量などを確認する。

## デバイス、ポーズとシーク

```sh
./runtime/bin/vgmplay play demo.vgm --loops 59 --volume 0.25
```

約1分間、p で停止・再開、f で5秒先、b で5秒前、r で先頭、q で終了を試す。Unix 系は Enter で確定する。装置の出力遅延があるため生成位置と聞こえる位置は異なる。

同梱の playback.hpp はアプリ側のキューと操作ループ。device.cpp は CLI が実際に使う miniaudio 接続の参考コードで、guide のビルドには不要。runtime には miniaudio.h を含めていないので、device.cpp をプロジェクトのビルド対象から外す。自分のアプリでは DemoDevice の次の3操作を使用中のデバイス API に接続する。

| 操作 | 実装する処理 |
|---|---|
| start(queue, rate) | 生成側で先にキューを満たしてから開始する。起動時の generation を保存。再生中の再呼出しは何もしない |
| poll() | 生成側で操作を取り出す。未入力は0。音声スレッドを待たせない |
| stop() | デバイスを停止し、コールバックが終了するまで待つ。破棄・エラー経路でも同じ順序を守る |

コールバックには stereo float32 の出力先を渡し、`queue.read({output, 2 * size_t(frames)}, generation)` を呼ぶ。ここで Player、プラグイン、ファイル、動的確保を扱わない。キュー不足分はゼロになる。Player の操作は1本の生成スレッドに集め、GUI には値のコピーだけを送る。

ポーズはデバイスだけを停止し、未消費 PCM を残す。シークは停止してから消費位置を基準に移動し、古いキューを破棄して新しい generation で再開する。PSF1・MiniPSF は同じ再生内の保存点を再利用できる。初めて遠くへ移動する場合や通知を登録している場合は、再生成に時間がかかる。

```sh
./guide-shared/guide transport demo.vgm
```

transport は同じ操作ループに機器を模した読み出しを接続し、停止、再開、巻戻しを自動操作する。最初のブロックと巻戻し直後が一致し、消費位置48000、欠落0が期待値。音は出ない。実際の遅延や負荷の測定には上の play を使う。

## トラックと声を観測する

`./guide-shared/guide names` は標準登録をチップ ID（10進）、variant（10進）、表示名、コア ID の順に列挙する。表示名の実装は chip_names.hpp、全48 ID の対応表は [API リファレンス](player-reference.md) を参照。

```sh
./guide-shared/guide monitor demo.vgm --seek 24000
```

monitor は先頭の採用トラックを選び、最大512フレームずつ生成する。全トラックを扱うときは position().track_count 件の track(i).key を使う。chip(i) は元の曲の要求で、互換モードでスキップした分も含み得る。

- `voice peak 0 bus 0` は声 ID 0 のネイティブ出力バス0のピーク。`monitor` は [Voice Peak](player-reference.md#voice-peak-10) を Voice とは独立に照会し、各 pull 後に全声を読み取ってから一度だけ clear する。表示値は生成した全区間の有効な値の最大で、無効なバスを無音とみなさない。トラック操作前の先読みを含む値なので、トラック消音中も変化し得る。`track peak` は消音やゲインを反映したステレオ tap の最大値。
- マスターとは別に各トラック用に左右2要素 × 要求フレーム数の float 領域を用意する。pull が返したフレーム分だけ読む。VGM_PLAYER_BEFORE はユーザー制御前、VGM_PLAYER_AFTER は制御後。マスターのゲインやフェードは含まない。
- 例では先頭トラックを0.5倍にして、第1ブロック後にミュートし、第3ブロック後に解除する。約5 ms の補間がある。音量・ミュート・ソロは全48 ID でホスト側が処理する。
- [Voice 対応範囲](player-api.md) を確認する。列挙添字と voice_id は異なることがある。例は最初の pull 後、STATE を持つ声について有効な正の基準 Hz とコア時刻を表示する。Player 1.1 の pitch に同じ状態を渡して音名、MIDI 番号、セント偏差を表示する。demo.vgm の最初の音は C4（MIDI 60）。MIDI 範囲外でも再生は続く。
- 基準 Hz は発音中の証明にはならない。鍵盤表示では ACTIVE と KEY_ON をそれぞれ有効な場合だけ参照する。キーオフ後もリリースが続く場合がある。制御例は MUTE 対応の最初の非消音の声を第5ブロック後にミュートし、第7ブロック後に解除する。観測専用の声には制御を要求しない。Voice 非対応でもトラック PCM は取得できる。
- observe は同期通知。リセット通知で集計を破棄し、レジスタの番地と値を値コピーする。stream は DAC stream、replay はシーク再実行の印。通常再生だけを数えるなら replay を除く。イベント数は全トラック、ピークは選択トラックの値。通知中に再入せず、シーク後の表示には先読みと消費位置の差を考慮する。

## GUI で再生を制御する

GUI からは操作要求を送り、生成スレッドが Player を所有する。表示には同じ再生世代の位置・イベント・測定値のコピーを使う。借用文字列を渡す場合は次の Player 操作より前に文字列の内容をコピーする。

### 音量スライダー

master_gain は open 時の倍率。再生中の全体音量はアプリ側で pull 後、キューに渡す前の左右 PCM に掛ける。例はスライダーを 0〜1 とし、変更が届いたときだけ目標と残りフレーム数を更新する。current と target は初期値 1.0f、remaining は初期値 0 の uint32_t。いずれも生成スレッドでブロックをまたいで保持する。

```cpp
// pcm は左右交互、frames は pull が実際に返したフレーム数
if (changed) {
    target = slider;
    remaining = rate / 200; // 約5 ms
}
for (uint64_t i = 0; i < frames; ++i) {
    if (remaining) {
        current += (target - current) / static_cast<float>(remaining);
        --remaining;
    }
    pcm[2 * i] *= current;
    pcm[2 * i + 1] *= current;
}
```

キューにある音には変更が遅れて届く。即応性が必要ならデバイスの音量機能も選べる。個別の control はトラック間のバランス用に残す。Player の peak や tap はこの後段の調整を含まないので、最終出力メーターは調整後に計測する。

### 聞こえる位置と表示の時刻

同じ世代の連続出力を前提に、すべての量を Player の出力フレーム単位にする。G は position().frame、Q は生成済みでデバイス未受領のフレーム数、D は受領後から発音までの推定遅延。機器側の遅延が秒なら rate を掛ける。Q が含まれる遅延値を二重に差し引かない。

1. 開始位置 S は初回0、シーク直後は移動先。G から Q、次に D を引き、各段階で S を下限とする。符号なし整数なら各引き算で `x -= std::min(x - S, delay)` とする（x ≥ S、同じ整数型）。同梱の Queue では played が G − Q に相当する。機器遅延が不明なら D を0とし、受領位置の概算と表示する。欠落を補う無音では played は進まない。
2. 例えば rate が48000、G が48000、Q が2400、D が480なら聴取位置は45120フレーム、0.94秒、累積41454 tick。イベントと voice_state の time は `(double(time.tick) + double(time.frac) / 4294967296.0) / 44100.0` 秒。ループで戻る file_tick は累積時刻との比較に使わない。
3. observe の通知中に必要な値・時刻・順序をコピーし、時刻順に保留する。同時刻は通知順。SRC の先読み分も聴取位置まで来たら表示する。Voice は対応する valid_fields だけを時刻付きで保存する。tap は pull 直前の frame を先頭として返却フレーム数で区切る。ブロック全体のピークを示す場合は末尾まで待つ。
4. ポーズ中は表示を凍結する。has_total が0なら経過時間だけを示し、総尺を使う割合・残り時間は表示しない。有限でも total_frames が0なら割り算しない。ended は生成終了なので未消費 PCM が残り得る。

### シークバー

seek は同期実行で途中キャンセルできない。ドラッグ中は仮の時刻だけ表示し、離したときに最新の位置を生成スレッドへ渡す。処理中に届いた要求は最後の1件にまとめる。

1. デバイスを止めてコールバック終了を待つ。旧世代の未消費 PCM と表示待ち項目を捨て、遅れて届く旧世代の通知も無視する。
2. 新しい世代で seek を呼ぶ。write と memory が共に NULL の通知で表示状態を初期化する。replay の過去分は状態の復元に使い、発音アニメーションをまとめて点灯しない。目標より先の先読み分は保留する。
3. 成功後に別の要求があれば再開前に処理する。最新位置からキューを満たし、ポーズ中でなければ再開する。失敗時は診断をコピーして GUI へ伝え、古い音は再生しない。

## 外部データを渡す

YM2413 と VRC7 は音色を指定せず再生できる。guide の `--instruments DIR` は既知旋律を別途用意した場合だけ使う。指定すると required_bank() で対象を確認し、機種に合う120バイトだけを読み込む。MIT 音色の差し替えは後述の任意指定を使う。

```sh
./guide-shared/guide wav ym2413.vgz ym2413.wav
./guide-shared/guide wav vrc7.vgz vrc7.wav
./guide-shared/guide wav opna.vgm opna.wav --rhythm rhythm.rom
```

| 照会または対象 | 読み込むデータ | 設定先 |
|---|---|---|
| VGM_PLAYER_YM2413 | ym2413-melody.bin の120バイト | opll_melody |
| YM2413 のリズム差し替え | 任意の24バイト | opll_rhythm |
| VGM_PLAYER_VRC7 | vrc7-melody.bin の120バイト | vrc7_melody |
| YM2608 のリズム | 利用者が用意する8192バイト | opna_rhythm |

バッファは open が戻るまで保持する。明示指定の既知旋律はサイズと固定 CRC を確認するため、別機種の素材は代用できない。OPNA は required_bank の対象外。リズムを使わない曲では不要。照合する場合は check_crc を1、opna_crc32 に期待する CRC32 を指定する。YM2608 のない曲に渡すと失敗する。

[OPL4 波形 ROM](yamaha.md) もアプリ側で読み込む。Player 1.4 以降では C++ の `p.open(options, rom)` に 2 MiB のバイト列を渡す。C は `api->open_with_opl4_rom(p, &options, rom, NULL)` を使う。呼出し後は入力を解放でき、seek 時も再指定は不要。

アプリの設定画面でリズム ROM のパスを指定できる場合、次のように曲の要求を確認する。probe 後、open 前に実行する。rhythm は設定したパス、read_file は同梱 main.cpp の読込み関数、options は player.options() で作成した設定。rom の寿命は open まで確保する。

```cpp
bool has_opna = false;
const auto count = player.info().chip_count;
for (uint64_t i = 0; i < count; ++i)
    if (player.chip(i).key.chip == VGM_CHIP_YM2608)
        has_opna = true;

std::vector<uint8_t> rom;
if (has_opna && !rhythm.empty()) {
    rom = read_file(rhythm, 8192);
    options.opna_rhythm = {rom.data(), rom.size()};
}
player.open(options);
```

YM2608 があってもリズムを使うかはこの列挙だけでは決まらない。素材なしで開始し発音時に不足した場合は、利用者にパスを指定してもらい、Player を作り直して読み直す。

許諾を確認した16ビット整数 PCM WAV から作る場合は、バスドラム、スネア、トップ、ハイハット、タム、リムの順に並べる。作成した ROM の利用条件は素材に従う。

```sh
./runtime/bin/vgm-rhythm-rom rhythm.rom bd.wav sd.wav top.wav hh.wav tom.wav rim.wav
```

## 音が出ない、音程が違うとき

| 症状 | 確認する順序 |
|---|---|
| 起動できない | [配置](distribution.md) と OS・CPU・ランタイムを確認。CLI は vgmplay-static でも切り分けられる |
| info は通るが open に失敗 | chip の variant・required_caps を cores --json と比較。明示した core、音色・ROM、クロック、出力レートの順に確認 |
| 途中で止まる | last_error の offset・tick・opcode・key を記録。ROM 欠落は実際の読出し時、OPNA リズムは発音時にも判明する |
| 無音、一部の音だけ鳴る | warning、採用 track_count、mute・solo・gain、前後 tap、マスターの peak を確認。PCM があれば再生機器・キュー・チャンネル配置を確認 |
| 音程や速度が違う | position().rate とデバイスの受取レートを一致させる。44100 は tick の単位。特定音源だけなら clock_hz、variant と [既知の制限](open-issues.md) を確認 |
| 歪む | peak が1を超えたら master_gain や CLI の --volume を下げて比較。float 出力は自動正規化されない |
| 未対応の診断 | 既定の互換モードと `--strict` で比較する。警告と実際の採用トラックを確認する。互換モードでも未知長の命令や不正な構造を読み飛ばす保証はない |

[API リファレンス](player-reference.md) ・ [音源一覧](core-matrix.csv) ・ [CLI 詳細](render.md)

## 自作の旋律表を使う

次のコマンドは runtime の親から実行する。内蔵音色と同じ結果を得られるので、手元の表に置き換える前に確認できる。旋律だけを変更する場合は `--opll-melody` または `--vrc7-melody` に120バイトの表を渡す。

```sh
./runtime/bin/vgmplay render ym2413.vgz -o ym.wav --opll-bank runtime/share/libvgmplay/instruments/original/ym2413.bin
./runtime/bin/vgmplay render vrc7.vgz -o vrc.wav --vrc7-melody runtime/share/libvgmplay/instruments/original/vrc7-melody.bin
```

未指定部分は内蔵表を使う。次の bank は対象機種用の std::array<uint8_t, 120>。drums は空または24バイトの std::vector<uint8_t>。リズムだけの変更では旋律欄と melody_mode は既定のままにする。CLI では `--opll-rhythm drums.bin` を使う。任意表の内容はアプリ側で確認する。

```cpp
auto options = player.options();
const auto kind = player.required_bank();
if (kind == VGM_PLAYER_YM2413 || kind == VGM_PLAYER_VRC7) {
    if (kind == VGM_PLAYER_YM2413)
        vgm::set_opll_melody(options, bank);
    else
        vgm::set_vrc7_melody(options, bank);
    if (kind == VGM_PLAYER_YM2413 && !drums.empty())
        options.opll_rhythm = {drums.data(), drums.size()};
}
player.open(options);
```

[音色指定の条件](player-reference.md) を満たす場合だけ利用できる。ヘルパーは音色をコピーしない。open が戻るまで bank を保持する。固定 CRC 検査が必要な場合はヘルパーを使わず、既定モードで旋律欄に設定する。

## YM2413 / VRC7 音色ファイルの仕様

ヘッダー、CRC 欄、余白のないバイナリ。位置と長さはバイト単位で先頭は0。1音色は8バイト、各バイトの最下位が bit 0。複数バイトの整数はない。音色0は楽曲のレジスタ 0x00〜0x07 で設定するため含めない。

| 機種と内容 | 長さ | 各音色の位置 |
|---|---:|---|
| YM2413 または VRC7 の旋律 | 120 | 番号1〜15の順。番号 n の先頭は 8 × (n − 1)。最後は112〜119 |
| YM2413 のリズム | 24 | 0〜7 は BD、8〜15 は HH/SD、16〜23 は TOM/CYM |
| YM2413 一体形式（--opll-bank） | 144 | 旋律0〜119、BD 120〜127、HH/SD 128〜135、TOM/CYM 136〜143 |

一体形式は CLI の --opll-bank FILE または Player の opll_bank で指定する。旋律・リズムの個別指定とは併用できない。VRC7 は6声で旋律15音色だけを使う。未知の旋律表から機種を自動判定できない。YM2413 はレジスタ 0x0E の bit 5 を立てた時点で第7〜9声がバスドラム、ハイハットとスネア、タムとシンバルに切り替わる。リズム表を省略すると内蔵表を使う。

### 1音色のビット配置

M はモジュレーター、C はキャリア。HH/SD と TOM/CYM では M 側が HH または TOM、C 側が SD または CYM に対応する。打楽器の位相・ノイズ生成は旋律と異なる。

| 相対位置 | 上位ビットからの割当て |
|---:|---|
| 0 / 1 | M / C の bit 7 振幅変調、6 位相変調、5 EG（1で持続型）、4 キースケールレート、3〜0 周波数倍率コード |
| 2 | 7〜6 M のキースケールレベル、5〜0 M の総減衰量 |
| 3 | 7〜6 C のキースケールレベル、5 予約、4 C の波形、3 M の波形、2〜0 フィードバック |
| 4 / 5 | M / C の 7〜4 アタックレート、3〜0 ディケイレート |
| 6 / 7 | M / C の 7〜4 サステインレベル、3〜0 リリースレート |

作成時は予約ビットを0にする。両標準コアはここを参照しない。読込み時はビットを変更せず、標準旋律の CRC 照合では予約ビットも含める。キャリア音量は楽曲側で指定する。

合成試験の例は16進で `01 01 00 00 F0 F0 0F 0F`。両オペレーターの倍率コードを1、アタックとリリースを15、他を0とした。バイナリで15回繰り返すと任意旋律、3回でリズムの長さになる。全枠が同じ試験データで、旋律の指定には melody_mode = 1 を使う。
