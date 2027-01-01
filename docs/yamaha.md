# Yamaha 系の組み込みコア

[English](yamaha.en.md)

[固定版 ymfm](https://github.com/aaronsgiles/ymfm/tree/7c14828549bcfc0fde5347aa32518eb25386d68b/src)
の各チップを instance ごとに生成する。ヘッダ位置、命令、データブロックは
[VGM 1.71](https://github.com/vgmrips/vgmplay-legacy/blob/master/VGMPlay/vgmspec171.txt) による。
表の数値はクロック除数以外16進。第2 instance は 54〜5F に 50 を加える。D0 はポートの bit 7 を使う。

| チップ・コア | clock 位置 | 命令 | 除数 | 出力順 |
|---|---|---|---:|---|
| YM2151 ymfm.opm | 30 | 54 | 64 | L R |
| YM2203 ymfm.opn | 44 | 55 | 12 | FM SSG-A B C |
| YM2608 ymfm.opna | 48 | 56 57 | 24 | 合成 L R、SSG |
| YM2610 ymfm.opnb / B ymfm.opnb-b | 4C | 58 59 | 144 | 合成 L R、SSG |
| YM3812 ymfm.opl2 | 50 | 5A | 72 | mono |
| YM3526 ymfm.opl | 54 | 5B | 72 | mono |
| Y8950 ymfm.y8950 | 58 | 5C | 72 | mono |
| YMF262 ymfm.opl3 | 5C | 5E 5F | 288 | A B C D |
| YMF278B ymfm.opl4 | 60 | D0 | 768 | DO0 FM、DO1 PCM、DO2 合成の各 L R |

単一ポートは REG、複数ポートは PORT で受ける。ポート p に対しアドレスを 2p、データを
2p+1 に順番に渡す。1サンプルにつき generate を1回呼び各バスを 32768 で割る。
mono、FM、SSG は両側に加算する。OPL3 は A+C と B+D、OPL4 は対応する左右を加算する。
ymfm.opn と ymfm.opna はコア版 1.1.0 以降、1.0.0 と同じ振幅で SSG を出力する。1.0.1 での固定減衰は廃止した。
`--strict` ではファイル指定をそのまま使う。既定の互換モードでは組込み YM2203・YM2608 の SSG を主音量に対して調整する。VGM の GD3 日英 system または S98 V3 の system に PC-98 系の表記があれば25%、PC-88 系を含む他機種は50%。PC-98 表記を優先し、機種未記載・不明（S98 V1 を含む）と FMP は25%。曲名・クロックは判定に使わない。これは再生用の倍率であり、実機の振幅比を保証しない。SSG のゼロ指定は維持する。主音量がゼロなら SSG 単独時の従来の音量を保つため、ファイルの SSG 倍率に YM2203 は0.25、YM2608 は0.5を掛ける。倍率の変更は再生時に警告する。外部コア、FM・ADPCM・リズムと YM2610/B はこの補正の対象外。
自動正規化はしない。OPN 系は OPN_FIDELITY_MED で prescaler の変更を内部に閉じる。
YM2610 は clock bit 31 により 4 FM チャンネルと B の6チャンネルを区別する。
タイマ・busy は入力クロック単位で保持して各出力境界で進める。VGM の write は busy を待たない。
実機のアナログ経路、サイクル精度、動的クロックは保証しない。
YM2608 の SSG フラグ（0x7B）は 0〜3 を受け付け、Legacy Output と Single Output の指定によらず SSG は1出力。
YM2203（0x7A）は 0 と Legacy Output の 1 に限定し、3声を独立出力する。31 ステレオマスクは広告しない。

## MDX の YM2151

組込み ymfm.opm 1.2.1 以降は MDX の演奏時だけ、レジスタ 0x08 でキーを離したオペレーターの状態をチャンネル別に即時反映する。同時刻に複数声を押し直しても再発音し、タイで保持する声はそのまま続く。追加の待ち時間はなく、PDX の供給時刻は変わらない。VGM/VGZ と S98 の YM2151 は従来のキー処理を維持する。外部コアの動作は各実装に依存する。

## S98 の YM2608

V1 の暗黙音源と V3 の YM2608 は両モードで初期化時にレジスタ 0x29 に 0x9F を設定し、FM 6声を有効にする。曲中の設定を優先する。シークでは初期化して再演奏し、ループでは設定を引き継ぐ。初期設定はファイル由来のイベントには含めない。

組込み ymfm.opna 1.2.1 以降では、同じ時刻のキーオフと再キーオンでも再発音するよう、オペレーターごとにキーの解除を反映する。待ち時間や PCM の挿入はない。外部コアの再発音動作は各実装に依存する。VGM/VGZ の初期設定とキー処理は従来どおり。

互換モードでは、1 ms 単位の S98 で音色切替中の一時的な音量上昇を抑える。対象は同じ FM 声で全キーオフ後に4演算子の SL/RR を 0xFF に設定し、待ち前に全 TL が揃い、1 ms 後の全キーオンまでに音色一式を書き込む場合。待ち後の最終 TL がより大きい（減衰が強い）演算子だけ、待ち前の最後の TL にその値を使う。ループ境界をまたぐ補正は行わない。

補正時は機器ごとに1回警告し、レジスタ観測には補正後の値を元の時刻で返す。意図した短い音量変化も変わり得る。元の TL を使うには `--strict` を指定する。

## メモリと再生

OPNA の ROM 0 は 81（DELTA-T）、
ROM 1 は外部リズム。YM2610 は 82 と 83 を ROM 0 と 1 に、Y8950 は 88 を ROM 0 に割り当てる。
YM2608 のポート1の 08 と Y8950 の 0F では、事前転送なしでも ADPCM-B の外部録音モードで RAM に書き込める。
OPL4 は 84 を ROM 0、87 を RAM 0 とし、連続アドレス空間の ROM サイズ以降を RAM に割り当てる。
任意の実機バンク配線を再現するものではない。未書込部分はゼロ、部分更新は後勝ち。
reset 後に外部リズムと外部 OPL4 ROM を再投入し、曲中のブロックを時刻順に再適用する。
Player は外部サンプルの発音・波形ヘッダ要求時にデータがなければ strict で拒否する。
compatibility は該当要求だけを抑制し、各 instance、領域につき最初の命令位置を記録する。

YMF278B の波形 ROM を含まない曲には、利用者が用意した 2 MiB（2097152 バイト）の生データを指定できる。自動探索や同梱は行わない。
`--opl4-crc32` は任意で、ファイル全体の CRC32 を16進8桁で照合する。両モードとも YMF278B がない曲、曲内に 0x84 がある場合、CRC 不一致はエラー。デュアルでは両方に同じ内容を渡す。0x87 の RAM は併用できる。

```sh
vgmplay play song.vgz --opl4-rom /path/to/wave.rom
vgmplay render song.vgz --opl4-rom /path/to/wave.rom --opl4-crc32 12345678 -o song.wav
vgmplay play song.vgz --opna-rhythm /path/to/rhythm.bin
vgmplay render song.vgm -o song.wav --opna-rhythm /path/to/rhythm.bin --opna-crc32 12345678
```

Player 1.4 以降では OPL4 の波形 ROM を C++ の `open(options, rom, expected_crc32)` または C の `open_with_opl4_rom` に渡す。CRC 照合は任意。[Player リファレンス](player-reference.md)を参照。

CRC は利用者自身のファイルの8桁16進値に置き換える。C++ では vgm_player_options の opna_rhythm と
検査時に check_crc=1 と opna_crc32 を指定する。指定画像は 8192 バイトで dual の両方に使う。
実機 ROM は同梱しない。自作の合成ベクトルによる試験で実機の音色一致は主張しない。
