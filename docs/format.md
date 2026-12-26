# ファイル形式・時刻・info 契約

[English](format.en.md)

根拠は[S1](https://vgmrips.net/wiki/VGM_Specification)、
[S2](https://github.com/vgmrips/vgmplay-legacy/blob/master/VGMPlay/vgmspec171.txt) の1.71まで。
1.72 は一部対応。Mikey、K007232、K005289、MSM5205、MSM5232、BSMT2000（PCM）、ICS2115 の基本再生に対応。各音源の制限は [既知の課題](open-issues.md) を参照。Plugin SDK 1.0 で ID 定数を追加。

## 入力と境界

[Player](player-reference.md) の probe が成功すると展開済みデータは Player が保持する。
呼出元の入力寿命は probe の終了まで。すべての相対値はLEで、基準はそのフィールドの先頭。
以下の位置と命令番号は16進数。

| 位置 | 解釈 |
|---|---|
| 04 | 宣言EOF。実サイズを境界とし不一致は警告 |
| 14 | GD3。非ゼロなら命令領域の上限。Gd3署名、1.00、偶数長、UTF-16LEの11項目と各終端を検証 |
| 1C | loop。非ゼロなら命令先頭と一致し、終端までに1 tick以上必要 |
| 34 | 1.50からdata相対位置。以前は絶対40。最小ヘッダ64バイト |
| BC | 1.70からExtra Header。サイズと各表への相対位置、件数、重なりを検証。第二クロックと、instance・paired・相対指定を含む音量を保持 |

互換モードでは、第2音源の宣言がなく、両表が同じ位置を指す場合に限り、空でない有効な音量表を優先する。全項目が宣言済み音源の instance 0 を対象とし、予約ビットがゼロであることを確認し、第2クロック表の参照を警告付きで無視する。strict ではこの重なりを拒否する。

1.00/1.01は共有FM、1.10から個別FM。clock IDの最終位置は1.50まで30、
1.51/1.60は74、1.61/1.70はB4、1.71はE0、1.72はFC。dataやExtraと重なる通常フィールドは
該当バイトをゼロとして読む。bit30をdualに使わないIDは05、10、11、1F。
bit31はチップごとに区別する。
クロック未宣言の命令は probe で警告し、要求は0 Hzで残す。再生時にコアが要求を満たすか判定する。

vgm_player_limits の既定値は圧縮前後それぞれ256 MiB、GD3本文1 MiB、バンク・イメージ・RAM合計256 MiB、
1,600万命令、同時刻100万命令。DAC ストリームの書き込み上限 `stream_writes` はセッション累計で 2^30 回。可変データ予算は2 GiB。命令領域が4 MiB以上なら格納件数を事前計数する。入力、展開先、拡張時の新旧領域、
命令索引、要求、診断、文字列などを計上する。プロセス全体のRSS上限ではない。
画像は種別とinstanceごとに最大サイズを計上。バンク範囲と転送先の状態は実行時に確認する。

compatibility では GD3 の11項目後のゼロだけの UTF-16LE 余白と、RF5C164 の B1 アドレス 09〜FF を警告付きで無視する。strict は余白を拒否し、B1 は従来どおりコアに渡す。

## 命令幅

総バイト数にはopcodeを含む。版ごとに256枠を初期化し、以下を順次有効化する。
予約域と実命令が重なるときはその版の実命令が優先される。

| 版 | opcodeと総バイト数 |
|---|---|
| 1.00/1.01 | 00・62・63・66が1、4F・50が2、51〜54・61が3 |
| 1.10 | 70〜7Fが1 |
| 1.50 | 67が7＋宣言長、80〜8Fが1、E0が5 |
| 1.51 | 30・3Fが2、55〜5F・A0〜B2が3、C0〜C2・D0〜D1が4 |
| 1.60 | 68が12、90〜95が順に5、5、6、11、2、5 |
| 1.61 | B3〜BBが3、C3〜C4・D2〜D4が4 |
| 1.70 | 命令追加なし |
| 1.71 | 31が2、BC〜BFが3、C5〜C8・D5〜D6が4、E1が5 |
| 1.72 | 32が2、40〜44が3、C9が4 |

予約域30〜3Fが2、40〜4Eが1.60まで2、1.61から3、C0〜DFが4、E0〜FFが5。
strictは予約を拒否し、互換モードでは警告付きで飛ばす。
定義のない長さは両モードで停止。00だけは両モードで警告付きNOP。
67のデータ開始と長さはブロック内の補助ヘッダを除いた範囲。命令索引順が登録順となる。
1.72 では 94〜96 の部分 ROM、C3 の PROM 書込み、D7 の MSM5205 フラグを保持する。F0 の bit 31 は MSM6585、bit 30 は dual とし、両ビットを周波数から除く。08・48 は 90 で宛先を指定する DAC stream 用。68 の 08・88 は strict で拒否し、互換時のみ警告して飛ばす。info は実装先行の ID 2A〜2F に implementation extension（JSON では implementation_extension）を表示する。再生可否はコア選択時に判定する。

DAC stream の 0x93 長さモード0は当該周回の残りだけを移動し、方向・位相・元のループ範囲を保持する。0xFFFFFFFF では移動しない。0x90 の宛先として SegaPCM、SCSP、X1-010、C352、K005289、BSMT2000 は専用の書込み形式が必要なため未対応。通常の直接命令には影響しない。

## 時刻

Player の既定は自動ループ。反復しても通知の元位置と順序は変化しない。累積 tick T に対するフレーム数は floor(T × rate / 44100)。境界前まで生成してから書き込む。同時刻は 通常命令をファイル順、続いて stream ID 昇順で処理する。

## CLI

`vgmplay info <file> [--json] [--strict]`。既定は互換モード。UTF-8で標準出力。
JSON成功時のフィールドは以下の通り。

| キー | 型と意味 |
|---|---|
| version、playable | 版文字列とfalse。コアをロードしない |
| ticks、declared_ticks、loop_ticks、declared_loop_ticks | 計測と宣言の整数tick。秒換算の分母は44100 |
| gd3 | title、game、system、authorと各_ja、date、creator、notes。欠落時は空文字列 |
| chips | id、name、instance、variant、clock_hz、capsの配列。識別子とcapabilityビットはSDK準拠、variantはチップ別 |
| raw_volume_modifier、volume_modifier、master_gain | 音源がある場合に全体音量の生値、変換済み指数、倍率を表示 |
| chips[].volume | main・ssg は線形倍率、main_mode・ssg_mode は default、absolute、relative、absolute+relative。effective_main、has_ssg と、has_ssg が真の場合のみ builtin_ssg（組込み基準）、ssg_before_compat（補正前の倍率）、ssg_adjusted（互換補正で変化したか）、ssg_only_adjusted（主音量ゼロ時の SSG 単独補正か）、effective_ssg（最終参考倍率）を表示。[計算式](player-reference.md) |
| unsupported | 解析成功時は空配列。実際の再生可否はコアの選択やデータ供給にも依存する |
| warnings | offsetとmessage |

終了コードは0が解析成功、1が引数、2が不正形式・上限、3が未対応、4がI/O。
引数エラーはstderrにusage。その他の失敗は通常stderr、JSONではstdoutに
errorとoffset、該当時にopcode。数値は10進。I/Oエラーのoffsetは0。

## 診断と読み飛ばしの範囲

クロック欄が非ゼロでもフラグを除いて 0 Hz になる場合、strict は拒否し、互換モードは警告して音源要求を残す。再生できるかはコア選択時に判定する。

次の扱いは両モード共通。

- 未知のデータブロック・転送種別（0x67、0x68）は構造と長さを確認して警告付きで飛ばす。上記のバンク 08 の曖昧な転送は別扱い。
- DAC stream ID 0xFF は 0x94 で全停止を表す。他のストリーム命令では長さを確認して無視する。
- GD3 の宣言領域より後の余剰バイトは警告する。領域内の余白とは区別する。
- VGM 1.50 で 0x28 からの4バイトが `22 00 10 05` のときだけ、PSSJ-3 のフラグ 0x05 を採用する。

## OKIM6258 の DAC stream

互換モードの組込みコアは、8 MHz で port 0 のレジスタ 01 に単一の DAC stream から供給する場合、下位ニブルの復号時にデータ不足を短時間だけ待つ。分周 512・768・1024 に対して 0x92 と再生開始時の供給周波数がそれぞれ 7813・5208・3906 Hz の場合に限る。直接データ書込みとの混在、クロック書込み、発音中の分周書込み、同一 ID の別宛先への再設定では適用しない。

内部 176400 Hz で PLAY 後の初回待機上限はそれぞれ 69・102・138 フレーム、途中は 0・34・46 フレーム。適用時に警告する。期限後はラッチ値を再読する。意図的な供給停止や事前書込みの扱いを従来どおりにするには strict を指定する。
