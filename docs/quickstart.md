# 最初の音を出す

[English](quickstart.en.md)

OS・CPU に合う[ビルド済みパッケージ](https://github.com/ACoward-Kakuyomu/libvgmplay/releases)を展開するか、[ビルド手順](../README.md)に従ってソースからインストールします。以下は `runtime` の親ディレクトリで実行します。サンプルのビルドには CMake 3.24 以上、C++20 コンパイラ、Ninja または Visual Studio が必要です。1秒の SN76489 の音を合成するため、曲の準備は不要です。最初は機器の音量を下げてください。

## 1　配置を確認する

```sh
./runtime/bin/vgmplay --help
```
bin、lib、include、share を同じ runtime の下に保つ。Windows では PowerShell が .exe を補う。DLL が見つからないときは [配置の確認](distribution.md) を参照。

## 2　公開 API を使う例をビルドする（Ninja）

Visual Studio の場合は下の「Visual Studio でビルドする」に進む。

```sh
cmake -S runtime/share/libvgmplay/examples/guide -B guide-shared -G Ninja -DCMAKE_BUILD_TYPE=Release "-Dlibvgmplay_DIR=$PWD/runtime/lib/cmake/libvgmplay" -DGUIDE_LINK=shared
cmake --build guide-shared
./guide-shared/guide tone demo.vgm
./runtime/bin/vgmplay info demo.vgm --json
```

info の ticks は 44100。playable が false でも情報取得は成功している。tone は既存ファイルを上書きしない。再実行時には別名を使う。Windows の Shared 例では CMake が DLL を実行ファイルの隣にコピーする。

## 3　聴く・保存する

```sh
./runtime/bin/vgmplay play demo.vgm --loops 2 --volume 0.25
./guide-shared/guide wav demo.vgm demo.wav --loops 1
```

play では追加2周を含む3秒間に4つの音を3回繰り返す。wav では追加1周を含む2秒間、48 kHz ステレオで 96000 フレームを保存する。音声デバイスのない環境では wav だけを試せる。Player が生成した左右交互の float PCM をデバイスに届けるのはアプリの役割。CLI がその実例になる。

## 4　Static を選ぶ

```sh
cmake -S runtime/share/libvgmplay/examples/guide -B guide-static -G Ninja -DCMAKE_BUILD_TYPE=Release "-Dlibvgmplay_DIR=$PWD/runtime/lib/cmake/libvgmplay" -DGUIDE_LINK=static
cmake --build guide-static
./guide-static/guide monitor demo.vgm
./guide-static/guide transport demo.vgm
```

GUIDE_LINK は例のビルド用変数。自分のアプリでは [CMake の組込み手順](player-api.md) のリンク先を libvgmplay::shared または libvgmplay::static にする。フォルダーを移したら新しいビルド先で再構成する。

- [実践例とトラブルシューティング](player-guide.md)
- [Player 1.7 関数・構造体一覧](player-reference.md)
- [再配布前の確認](distribution.md)

## Visual Studio でビルドする（Windows x64）

手順1の展開後、C++ デスクトップ開発を導入した x64 Developer PowerShell で実行する。CMake の既定ジェネレーターが Visual Studio の場合の例。環境変数 CMAKE_GENERATOR などで別のものを指定している場合は、構成コマンドにインストール済みの版に合う `-G "Visual Studio 17 2022"` または `-G "Visual Studio 18 2026"` を加える。利用可能な名前は `cmake --help` で確認できる。

```powershell
cmake -S runtime/share/libvgmplay/examples/guide -B vs-shared -A x64 "-Dlibvgmplay_DIR=$PWD/runtime/lib/cmake/libvgmplay" -DGUIDE_LINK=shared
cmake --build vs-shared --config Debug
cmake --build vs-shared --config Release
./vs-shared/Debug/guide.exe tone demo.vgm
./vs-shared/Debug/guide.exe wav demo.vgm vs-shared-Debug.wav
./vs-shared/Release/guide.exe wav demo.vgm vs-shared-Release.wav
cmake -S runtime/share/libvgmplay/examples/guide -B vs-static -A x64 "-Dlibvgmplay_DIR=$PWD/runtime/lib/cmake/libvgmplay" -DGUIDE_LINK=static
cmake --build vs-static --config Release
./vs-static/Release/guide.exe wav demo.vgm vs-static-Release.wav
./runtime/bin/vgmplay play demo.vgm --volume 0.25
```

demo.vgm を作成済みなら tone を省略する。各 WAV は1秒・48000フレーム。以降の例の ./guide-shared/guide は ./vs-shared/Debug/guide.exe などに読み替える。

- Ninja の単一構成では構成時に CMAKE_BUILD_TYPE を選ぶ。Visual Studio はビルド時に --config を選び、実行ファイルも構成別に置く。
- Release の DLL は C ABI 経由で Debug アプリからも利用できる。サンプルでは DLL を構成ごとに自動コピーする。DLL 内の解放は Player 側の関数に任せる。
- Static ではアプリと全アーカイブの CRT とイテレータ検査設定を揃える。配布版は Release（/MD）。Debug（/MDd）と混ぜると LNK2038（RuntimeLibrary、_ITERATOR_DEBUG_LEVEL）が発生し得る。MAP_IMPORTED_CONFIG_DEBUG で Release に対応付けてもこの差は解消しない。Debug の Static が必要ならライブラリと依存も同じ Debug 設定でビルドする。
