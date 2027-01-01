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
VRC7（VGM では YM2413 のクロック bit 31）は `emu2413` の6声を使う。未指定時は内蔵音色を使い、旧配置は探索しない。VGM/VGZ では通常名で指定した対象外の旋律ファイルは開かない。入力に明示したファイルは出力先にできない。

`play` と `render` では YM2413 に `--opll-melody`、VRC7 に `--vrc7-melody` を使う。相対パスの基準は作業ディレクトリ。参照表・同梱の MIT 音色・編集済みの表を同じ方法で指定できる。120バイトの長さを確認し、既知の反対機種の参照表を拒否する。従来の固定 CRC32 一致は要求しないため、任意表の破損一般は検出できない。読み込みや検査に失敗すると停止する。

音色ファイルのサイズ不正や処理上限超過は終了コード 2、ファイルを開けない場合、読取り中の I/O エラー、コアによる機種違いの拒否は 4 を返す。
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
上限は十進秒から整数 tick に切り捨てる（0.35 秒は 15,435 tick）。1 tick 未満は指定できない。総フレーム数は総 tick × 出力 Hz / 44100 の床。複数の `--format` を指定した場合は最後の指定を使う。
Windows ではファイルパスを UTF-16 のまま扱い、`--resource` の仮想名は UTF-8 に変換して照合する。
`--volume` は非負の線形倍率で、`0.65` は振幅65%、`0` は消音、`1` は等倍（既定）、`1.5` は1.5倍。C++ では `vgm_player_options::master_gain` に指定する。マスター出力とピークに適用し、チップ別タップには適用しない。自動音量調整は行わない。

`--fade` 秒は最寄りのフレーム数に丸め、曲長を上限に末尾区間で1から0へ
線形に下げる。1フレームなら0。ループでコア、時刻、位相をリセットしない。
CLI の play ではこの pull をレンダリング側だけで実行する。

## シーク

`seek(frame)` は絶対出力フレーム、`seek_seconds(s)` は秒×Hz の床で指定する。末尾は有効。負の秒、非有限、範囲外は位置を変えず拒否する。先頭から指定位置まで再実行する。PSF1・MiniPSF では同じ再生中に4秒ごとに保存した状態があれば、指定位置以前の最寄りの点から再実行する。シーク中の実行エラーで復元できなければプレーヤーを破棄する。再生位置 position() に対応する整数 tick は position().play_tick、ループを折り返したファイル位置は position().file_tick。自然終端ではファイル末尾を返す。

## デバイス再生

miniaudio は CLI だけで使用する。`-DVGM_ENABLE_AUDIO=OFF` でデバイス出力を無効化できる。WASAPI、CoreAudio、ALSA の各バックエンドを OS 別に使い、オープン失敗時に無音デバイスへ切り替えない。

`play` は `-o` と `--format` を除く `render` の全オプションを受け付ける。音量・コア・プラグインや外部音色・リズムも指定できる。p で一時停止・再開、b / f で前後5秒、r で先頭、q で停止。Unix 系端末では Enter で確定する。再生レートは起動ごとに設定し、出力を指定 Hz の stereo f32 として開く。機器レートとの差は miniaudio の変換に任せる。

CLI のメインスレッドを再生中の専用 render worker とし、単一の producer として 512 frame 以下ずつ 8192 frame の SPSC に供給する。再生位置は callback が受領済みの frame 数。機器内の遅延分は含み、実際の発音時刻の測定ではない。callback はキューを消費し不足分をゼロで埋める。不足した callback の回数を記録し、終端後は数えない。EOS 後は既定の2 period に余裕を加え3 callback 分の無音を渡して閉じる。機器のすべての遅延を保証するものではない。

操作時は stop/uninit で callback の終了を待つ。一時停止は未消費分を保持し、シーク・停止時は位置を復元して世代を進める。再開時はデバイスを再初期化する。ハードウェアの抜き差しで停止したときはエラーを報告する。

## T6W28 と互換モード

標準の T6W28 は chip() とイベント通知では SN76489:0 と :1 の2系統、track() と音量・mute・solo・tap では SN76489:0 の1トラックになる。明示選択は `--core sn76489=mame.t6w28` を使う。片側だけの指定と :1 の独立音量は受理しない。通常の dual PSG は独立した2音源のまま。

info / play / render は互換モードが既定。厳密な処理には `--strict` を指定する。全要求音源が除外された場合、Player の open は VGM_UNSUPPORTED を返す。play / render は警告を表示し、WAV 作成やデバイス開始前に終了コード3を返す。

## 自作の旋律表

`vgmplay play song.vgz --opll-melody my-ym2413.bin` または `vgmplay render song.vgz -o song.wav --vrc7-melody my-vrc7.bin` を使う。各指定は1回まで。旧名 `--custom-opll-melody` と `--custom-vrc7-melody` も使えるが、他の旋律指定と併用できず、対象外の機種では拒否される。

## YM2413 のリズム

`--opll-rhythm drums.bin` は任意。BD、HH/SD、TOM/CYM の順で24バイトを渡す。未指定の部分は内蔵表を使う。`--opll-bank ym2413.bin` は144バイトで旋律とリズムを一括置換し、個別指定と併用できない。[Player の供給例](player-guide.md)

## 実行型入力専用の指定

KSS は `vgmplay info input.kss --json` で既定曲と音源別倍率（psg_gain、候補の場合は scc_candidate=true と scc_gain、宣言時は fmpac_gain。候補は使用実績を示さない）を調べ、`vgmplay render input.kss --song 2 --duration 30 --fade 2 -o out.wav` で API の曲番号1を変換できる。CLI は API の番号に1を加える。先頭番号が0でない KSSX では default_song を確認する。VGM・VGZ・S98 では曲番号、本編時間、仮想資源の指定は使えない。

- info は既定曲、曲数（不明なら JSON の null）、時間の由来と不足資源を返す。info、play、render は `--resource 仮想名 ファイル` を資源ごとに受け付ける。自動探索はしない。
- KSS 単体の play と render の `--song 1` は API の曲番号0。例として `--duration 1 --fade 0.5` は本編1秒とフェード0.5秒。秒は小数3桁まで。省略した項目は選択行、曲のタグ、次に既定の180秒と5秒を使う。
- `--loops infinite` と時間・フェード指定は排他。render では正の `--limit` が必須。play は上限なしで継続できる。先頭から600秒を超える位置への送り・戻しは警告して再生を続ける。

## プレイリスト

set.m3u8 に `input.kss::KSS,2,Stage,1:30,10-,5,2` と書く例です。曲番号2は単体入力の --song 3 に相当します。下記の変換例では FMPAC を使う曲と独自旋律120バイトを用意します。内蔵音色でよければ音色指定を省きます。

```sh
vgmplay info input.kss --songs --json
vgmplay info set.m3u8 --json
vgmplay render set.m3u8 --song 1 --opll-melody my120.bin -o out.wav
vgmplay play set.m3u8 --song 1
```

- info は参照先を開きません。内部一覧の index と外部一覧の playlist_index は0始まり。count の null は総数不明。number が原表記、song_id が選択値です。外部一覧の --song はコメントと空行を除いた1始まりの位置で、選択した1行だけを再生します。参照先は一覧の親配下の相対ファイルに限定し、URL・再帰一覧は使えません。
- NSF の VRC7 には `--vrc7-melody`、KSS の FMPAC には `--opll-melody` を使います。KSS・HES・NSF・SPC・PSF1 では一覧経由でも選択先の音源に合わない旋律指定を拒否します。
- `vgmplay info input.nsf` は宣言した拡張音源、合成先と基準倍率を表示します。`--json` の nsf_mix.expansion_gain は宣言した音源だけを名前で列挙します。[倍率の基準](player-api.md) は機種ごとに異なります。
- `vgmplay info input.nsf --songs --json` は曲数と0始まりの初期曲 ID を示します。`vgmplay render input.nsf --song 1 --duration 30 --fade 2 -o out.wav` は ID 0 を選択します。
- `vgmplay info input.hes --songs --json` は HESM v0 の初期曲を0始まりの initial で示します。通常の info の default は1始まりです。`vgmplay render input.hes --song 1 --duration 30 --fade 2 -o out.wav` は曲番号0を変換します。`vgmplay play set.m3u --song 1` では一覧の最初の有効行を再生します。
- M3U8 は UTF-8、M3U は Shift_JIS 系（UTF-8 BOM 付きなら UTF-8）。LF・CRLF に対応。# 行は EXTINF を含め無視します。順にファイル名::形式、番号、題名、本編、ループ、フェード、回数。形式省略時は拡張子を使います。ファイル名のカンマと引用構文は非対応。題名では `\,` と `\\` が使えます。後続欄は省略でき、空欄はカンマで区切ります。番号省略時は初期曲。10進は KSS でそのまま、HES・NSF・SPC・PSF で1を引きます。16進はそのままで、SPC・PSF の単曲は `$00` です。
- 時間は秒、分:秒、時:分:秒で小数は最大3桁。ループは長さ、- で本編全体、T- で導入 T を除いた残り。後二者には本編が必要です。ループと回数は表示専用。入力4 MiB、65536行、1行64 KiB、復号総量16 MiB、各文字列4096 UTF-8 バイトまで。不正行があると一覧全体を拒否します。

## MDX / FMP / ZMD

MDX・FMP・ZMD は info --json の duration_source が measured なら譜面から求めた本編時間を使います。有限パートの終了と各ループパートの2周を待ち、通常は5秒のフェードを追加します。MDX の曲中フェード完了時は追加0秒です。--duration と --fade で個別に上書きできます。計測できない場合は診断付きで180秒＋5秒に戻ります。

## PC-98 FMP / PVI

互換モードでは YM2608 用のサイズ付き PVI1 も同じ --resource 指定で登録できます。曲内定義とバンクの外部索引の両方に対応します。

info に YM2608 と PPZ8 が表示されたら、必要な名前ごとに1回ずつ指定します。仮想名が A.PVI、B.PVI の場合は `vgmplay play song.ozi --resource A.PVI opna.pvi --resource B.PVI ppz.pvi` です。

まず info の resources で必要な仮想名を確認します。次は仮想名が B.PVI の例です。リズム ROM は PVI バンク とは別に用意し、リズムを使用する場合に指定します。

```sh
vgmplay info song.ovi --json
vgmplay play song.ovi --resource B.PVI bank.pvi --opna-rhythm rhythm.bin
vgmplay render song.ovi --resource B.PVI bank.pvi --opna-rhythm rhythm.bin -o song.wav
```

## Z-MUSIC / ZMD

info で版・音源・必要な波形名を確認します。次は宣言名が BANK.ZPD の例です。大文字・小文字を含めて表示どおりの名前と、実際のファイルパスを順に指定します。波形指定のない FM 曲や埋込み波形の場合は --resource を省略します。

```sh
vgmplay info input.zmd --json
vgmplay play input.zmd --resource BANK.ZPD samples.zpd
vgmplay render input.zmd --resource BANK.ZPD samples.zpd -o output.wav
```

## MDX / PDX

FM パートが音色を選ぶ前に音符が現れると、既定では警告を出し、その音符の長さだけ休みます。`--strict` では再生を停止します。

PCM8 は譜面で音量指定がない場合、最大8声を等倍で加算します。FM との合計がフルスケールを超える場合は `vgmplay play song.mdx --resource B B.pdx --volume 0.4` のように全体の音量を下げてください。

譜面のフェードアウト（E7 01）は再生時間を変更しません。例えば曲の開始から4分間を、プレーヤー側で末尾を減衰させずに確認するには `--duration 240 --fade 0` を指定します。

MDX ファイルを直接指定します。CLI の曲番号は1です。次は info が B を要求する場合の例です。info が表示した名前と実際のパスを分けて渡します。PCM 音符がなく info に PDX が表示されない場合は、曲に PDX 名が記載されていても --resource を省略します。

```sh
vgmplay info song.mdx --json
vgmplay render song.mdx --resource B B.pdx -o song.wav
```

## 単体 SPC v0.30

`vgmplay info song.spc --json` で機器と時間、`--songs` を追加して曲情報を確認します。`vgmplay play song.spc` で再生し、`vgmplay render song.spc --duration 30 --fade 2 -o out.wav` で本編30秒とフェード2秒を書き出せます。曲番号は1だけです。時間は項目ごとに明示値、一覧、xid6、ID666、既定値（180秒と5秒）の順です。

SPC700 の32周期ごとに左右1組を生成します。未保存のタイマー位相やエコー履歴は近似し、DSP 内部の標本内動作までは再現しません。RSN・外部転送は対象外で、IPL ROM が必要な読出しはエラーになります。

## PSF1 / MiniPSF

単体ファイルは `vgmplay play song.psf` で再生します。MiniPSF は各ライブラリを仮想名、ローカルファイルの順で明示します。一覧で .minipsf を使う場合は `::PSF` を明記します。

```sh
vgmplay info song.minipsf --json
vgmplay render song.minipsf --resource lib/base.psflib base.psflib -o song.wav
```
