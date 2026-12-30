# Play your first sound

[日本語](quickstart.md)

Extract the [prebuilt package](https://github.com/ACoward-Kakuyomu/libvgmplay/releases) for your OS and CPU, or follow the [build instructions](../README.en.md) to install from source. Work from the parent directory of `runtime`. Building the example requires CMake 3.24 or later, a C++20 compiler, and Ninja or Visual Studio. The example generates one second of SN76489 audio, so you do not need a music file. Turn down your device volume before starting.

## 1. Check the installation

```sh
./runtime/bin/vgmplay --help
```

Keep `bin`, `lib`, `include` and `share` together under `runtime`. PowerShell supplies the .exe suffix on Windows. For missing DLLs see [deployment](distribution.en.md).

## 2. Build the public API example with Ninja

For Visual Studio, skip to the Windows instructions below.

```sh
cmake -S runtime/share/libvgmplay/examples/guide -B guide-shared -G Ninja -DCMAKE_BUILD_TYPE=Release "-Dlibvgmplay_DIR=$PWD/runtime/lib/cmake/libvgmplay" -DGUIDE_LINK=shared
cmake --build guide-shared
./guide-shared/guide tone demo.vgm
./runtime/bin/vgmplay info demo.vgm --json
```

Expect 44,100 ticks. Information retrieval can succeed even if `playable` is false. The tone generator refuses to overwrite existing files. Pick a new name when repeating this step. CMake copies the DLL beside the shared example on Windows.

## 3. Listen and save

```sh
./runtime/bin/vgmplay play demo.vgm --loops 2 --volume 0.25
./guide-shared/guide wav demo.vgm demo.wav --loops 1
```

Two extra loops play the four notes three times in three seconds. One extra loop writes two seconds of 48 kHz stereo audio, or 96,000 frames. Use WAV export alone on a headless system. The application sends Player's interleaved float PCM to the device. The CLI demonstrates how.

## 4. Try static linking

```sh
cmake -S runtime/share/libvgmplay/examples/guide -B guide-static -G Ninja -DCMAKE_BUILD_TYPE=Release "-Dlibvgmplay_DIR=$PWD/runtime/lib/cmake/libvgmplay" -DGUIDE_LINK=static
cmake --build guide-static
./guide-static/guide monitor demo.vgm
./guide-static/guide transport demo.vgm
```

`GUIDE_LINK` belongs to the example. In your application, link `libvgmplay::shared` or `libvgmplay::static` as described in the [CMake instructions](player-api.en.md). After moving the installation, configure a fresh build directory.

- [Examples and troubleshooting](player-guide.en.md)
- [Player 1.6 functions and structures](player-reference.en.md)
- [Redistribution checklist](distribution.en.md)

## Visual Studio on Windows x64

After step 1, use x64 Developer PowerShell with the Desktop development with C++ workload. These commands assume Visual Studio is the default generator. If `CMAKE_GENERATOR` or another setting selects a different generator, add `-G "Visual Studio 17 2022"` or `-G "Visual Studio 18 2026"` as appropriate. Check `cmake --help` for installed names.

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

Skip `tone` if `demo.vgm` already exists. Each WAV contains one second or 48,000 frames. In later examples, replace `./guide-shared/guide` with the appropriate path, such as `./vs-shared/Debug/guide.exe`.

- Single-configuration Ninja uses `CMAKE_BUILD_TYPE` at configure time. Visual Studio uses `--config` at build time and creates separate output directories.
- A Debug application can use the Release DLL through the C ABI. The example copies it for each configuration. Use Player functions to free memory allocated by the DLL.
- Static linking requires matching CRT and iterator debugging settings across all archives and the application. Mixing the distributed Release build (`/MD`) with Debug (`/MDd`) can cause LNK2038 for RuntimeLibrary or _ITERATOR_DEBUG_LEVEL. Mapping Debug to Release with MAP_IMPORTED_CONFIG_DEBUG cannot fix this. For static Debug builds, rebuild the library and dependencies with matching Debug settings.
