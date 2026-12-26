# 再生と WAV 出力

[English](render.en.md)

配布版でのアプリ開発は [クイックスタート](quickstart.md)、[Player の実践例](player-guide.md)、[API 一覧](player-reference.md) を参照。以下の CLI は配布版で利用できる。

## 利用例

```sh
vgmplay play song.vgz --volume 0.65 --rate 48000 --loops 2 --fade 5
vgmplay cores --chip sn76489 --json
vgmplay cores --chip ym2413 --json
vgmplay play song.vgz --opll-melody ./ym2413-melody.bin
vgmplay render dual-opll.vgm -o mixed.wav --core ym2413=ymfm.opll --core ym2413:1=emu2413
vgmplay plugin inspect /trusted/absolute/path/vgm_level.so --json
vgmplay render input.vgz -o result.wav --rate 96000 --format f32 --loops 1 --fade 2.5
vgmplay render dual.vgm -o result.wav --plugin /trusted/absolute/path/vgm_level.so --core sn76489:1=example.level
vgmplay render input.vgm -o bounded.wav --loops infinite --limit 60
```

`--plugin` と `plugin inspect` はネイティブコードを実行する。信頼したファイルの
絶対パスのみを明示する。CWD、PATH、入力の隣からは探索しない。動的ロードの検証は
隔離を提供しない。診断用 C11 サンプルの example.level と example.inverted は
レジスタ値を符号付きの一定レベルに変換する。実音源の代用には使わない。

`cores` は `--plugin` を併用できる。明示の `--core chip[:instance]=id` は
インスタンス番号 0/1。CLI 個別、設定個別、CLI チップ、設定チップ、内蔵登録順で選ぶ。
Player API の設定由来の指定には choose の from_config を 1 にする。外部は明示時のみ。明示失敗は中断し、
自動選択時の候補失敗は warnings に残す。重複 ID の登録はモジュール単位で拒否する。
標準 YM2413 は `emu2413` を優先する。上の dual-opll.vgm の例では 0 番を `ymfm.opll`、1 番を `emu2413` で演奏する。音色表は共通だが、出力レベルや波形は異なる。
VRC7（YM2413 のクロック bit 31）は `emu2413` の6声を使う。どちらも独自音色を内蔵し、旧配置は探索しない。`--vrc7-melody <file>` は既知の VRC7 旋律専用。対象外の既知旋律は無視する。任意表・一体表・リズムの機種違いは拒否する。入力に明示したファイルは出力先にできない。

`play` と `render` は `--opll-melody <file>` で両標準コアの旋律ファイルを指定できる。相対パスは作業ディレクトリ基準。CLI は標準 YM2413 の使用時のみ指定ファイルを読み込み、長さ（120バイト）と CRC32 を検査する。読み込みや検査に失敗した場合はエラーで終了し、既定の内蔵音色には戻らない。

`play` と `render` は音色ファイルのサイズ不正や処理上限超過で終了コード 2、ファイルを開けない場合やコアでの CRC32 不一致で 4 を返す。
[SDK 契約と音源別制約](plugin-sdk.md)も参照。

### YMF278B の外部波形 ROM

`play` と `render` では、曲内に 0x84 ブロックがない YMF278B の曲に `--opl4-rom <file>` で 2 MiB の ROM を指定できる。`--opl4-crc32 <hex>` は任意で、同時に指定した ROM 全体を16進8桁で照合する。ROM は同梱しない。[Yamaha 音源のメモリ構成](yamaha.md)も参照。

OPL4 ROM のサイズ・CRC 不一致、対象音源なし、曲内 ROM との競合、ROM 指定を伴わない CRC 指定は終了コード 2。適合コアなし・ROM 転送拒否は 3、ファイルを開けない、サイズを取得できない、読み取れない場合は 4。

## Player での生成

[外部素材と操作例](player-guide.md) に従って open し、pull に左右交互の float バッファを渡す。戻りフレーム数が0なら終了。write_wav は現在位置から末尾まで出力する。CLI は出力先を上書きし、失敗時に不完全なファイルが残り得る。

## 出力条件

既定は 48 kHz、s16、自動ループ（補正なしで追加 0 回）、フェードなし。出力は 8〜192 kHz。
ネイティブレートは約分後の分子・分母が各32ビット以内、1 kHz〜1 MHz、
mono、左右1組、または FM/SSG/ADPCM の分離出力を扱う。mono と分離出力は左右同値。最大256 tick ずつ進め、
時刻に対する出力数とコールバックの連番・容量・有限値を確認する。
44,100 ticks/s に対する余りと SRC の分数位相はチップごとに保持する。
通常は libsamplerate の SRC_SINC_MEDIUM_QUALITY を使う。同一レートでは直接出力し、異なる場合は先読みして時刻0から揃える。終端の端数をゼロで補い、flush 後は指定長で切る。
試験用 VGM_PLAYER_LINEAR の出力位置 n は各入力の n × native_rate / output_rate を線形補間する。
次フレームを先読みし、終端では最後のネイティブ値を使う。無音を追加しない。
既定の互換モードでは自動選択で非対応のチップを警告付きで無音化し、分離できない paired 音量を警告付きで無視する。明示コアの失敗や破損はエラー。チップごとの gain は既定1。チップ・instance 順の倍精度加算後、float32 で返す。
ピークが1を超えても自動正規化しない。s16 は32768倍、四捨五入、飽和。
f32 は IEEE float、fact 付き。RIFF の32ビット長を超える場合は拒否する。

`--loops` を省略すると初回込み1回に Loop Modifier と Loop Base を適用する。明示した `--loops` は補正しない追加反復数。無限指定にはループと正の `--limit` 秒が必要。
上限は整数 tick に切り捨て、総フレーム数は総 tick × 出力 Hz / 44100 の床。
`--volume` は非負の線形倍率で、`0.65` は振幅65%、`0` は消音、`1` は等倍（既定）、`1.5` は1.5倍。C++ では `vgm_player_options::master_gain` に指定する。マスター出力とピークに適用し、チップ別タップには適用しない。自動音量調整は行わない。

`--fade` 秒は最寄りのフレーム数に丸め、曲長を上限に末尾区間で1から0へ
線形に下げる。1フレームなら0。ループでコア、時刻、位相をリセットしない。
CLI の play ではこの pull をレンダリング側だけで実行する。

## シーク

`seek(frame)` は絶対出力フレーム、`seek_seconds(s)` は秒×Hz の床で指定する。末尾は有効。負の秒、非有限、範囲外は位置を変えず拒否する。先頭から状態を復元し指定フレームの直前まで捨てるため、所要時間は位置に比例する。復元失敗時は破棄する。再生位置 position() に対応する整数 tick は position().play_tick、ループを折り返したファイル位置は position().file_tick。自然終端ではファイル末尾を返す。

## デバイス再生

miniaudio は CLI だけで使用する。`-DVGM_ENABLE_AUDIO=OFF` でデバイス出力を無効化できる。WASAPI、CoreAudio、ALSA の各バックエンドを OS 別に使い、オープン失敗時に無音デバイスへ切り替えない。

`play` は `-o` と `--format` を除く `render` の全オプションを受け付ける。音量・コア・プラグインや外部音色・リズムも指定できる。p で一時停止・再開、b / f で前後5秒、r で先頭、q で停止。Unix 系端末では Enter で確定する。再生レートは起動ごとに設定し、出力を指定 Hz の stereo f32 として開く。機器レートとの差は miniaudio の変換に任せる。

CLI のメインスレッドを再生中の専用 render worker とし、単一の producer として 512 frame 以下ずつ 8192 frame の SPSC に供給する。再生位置は callback が受領済みの frame 数。機器内の遅延分は含み、実際の発音時刻の測定ではない。callback はキューを消費し不足分をゼロで埋める。不足した callback の回数を記録し、終端後は数えない。EOS 後は既定の2 period に余裕を加え3 callback 分の無音を渡して閉じる。機器のすべての遅延を保証するものではない。

操作時は stop/uninit で callback の終了を待つ。一時停止は未消費分を保持し、シーク・停止時は位置を復元して世代を進める。再開時はデバイスを再初期化する。ハードウェアの抜き差しで停止したときはエラーを報告する。

## T6W28 と互換モード

標準の T6W28 は chip() とイベント通知では SN76489:0 と :1 の2系統、track() と音量・mute・solo・tap では SN76489:0 の1トラックになる。明示選択は `--core sn76489=mame.t6w28` を使う。片側だけの指定と :1 の独立音量は受理しない。通常の dual PSG は独立した2音源のまま。

info / play / render は互換モードが既定。厳密な処理には `--strict` を指定する。全要求音源が除外された場合、Player の open は VGM_UNSUPPORTED を返す。play / render は警告を表示し、WAV 作成やデバイス開始前に終了コード3を返す。

## 自作の旋律表

`vgmplay play song.vgz --custom-opll-melody my-ym2413.bin` または VRC7 用に `vgmplay render song.vgz -o song.wav --custom-vrc7-melody my-vrc7.bin` を使う。任意指定はどちらか1件だけ、標準の旋律指定と併用不可。非同梱版でも既知の表を手動指定できる。いずれも必要な機種の120バイトを用意する。

## YM2413 のリズム

`--opll-rhythm drums.bin` は任意。BD、HH/SD、TOM/CYM の順で24バイトを渡す。未指定の部分は内蔵表を使う。`--opll-bank ym2413.bin` は旋律とリズムを一括置換し、個別指定と併用できない。[Player の供給例](player-guide.md)
