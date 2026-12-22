// SPDX-License-Identifier: MIT
#include <vgm/player.hpp>
#include <array>
#include <cstring>
#include <fstream>
#include <iostream>

#ifdef CHECK_LIBRARY
#include <filesystem>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

// Verify both the linked image and the explicit entry point.
static bool check_library(const std::filesystem::path& path) {
    if (!path.is_absolute())
        return false;
#ifdef _WIN32
    wchar_t actual[32768];
    auto linked = GetModuleHandleW(L"vgmplay.dll");
    if (!linked || !GetModuleFileNameW(linked, actual, 32768) || !std::filesystem::equivalent(actual, path))
        return false;
    auto lib = LoadLibraryW(path.c_str());
    if (!lib)
        return false;
    auto query = reinterpret_cast<vgm_get_player_api_fn>(GetProcAddress(lib, "vgm_get_player_api"));
#else
    Dl_info info{};
    if (!dladdr(vgm_get_player_api(1, VGM_PLAYER_MINOR), &info) ||
        !std::filesystem::equivalent(info.dli_fname, path))
        return false;
    auto lib = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!lib)
        return false;
    auto query = reinterpret_cast<vgm_get_player_api_fn>(dlsym(lib, "vgm_get_player_api"));
#endif
    auto* api = query ? query(1, VGM_PLAYER_MINOR) : nullptr;
    vgm_player* p{};
    bool ok = api && api == vgm_get_player_api(1, VGM_PLAYER_MINOR) && api->struct_size >= sizeof(*api) && api->minor == VGM_PLAYER_MINOR &&
              !query(2, 0) && api->create(&p) == VGM_OK;
    if (ok)
        api->destroy(p);
#ifdef _WIN32
    FreeLibrary(lib);
#else
    dlclose(lib);
#endif
    return ok;
}
#endif

int main(int argc, char** argv) try {
#ifdef CHECK_LIBRARY
    if (argc != 4 || !check_library(argv[3]))
        return 1;
#else
    if (argc != 3)
        return 1;
#endif
    std::ifstream input(argv[1], std::ios::binary);
    std::array<uint8_t, 65536> data;
    input.read(reinterpret_cast<char*>(data.data()), data.size());
    if (!input.eof() || input.bad())
        return 1;
    vgm::Player player;
    player.add_standard();
    player.probe({data.data(), size_t(input.gcount())});
    player.open();
    float pcm[1600], suffix[1400];
    if (player.pull(pcm) != 800)
        return 1;
    player.seek(100);
    if (player.pull(suffix) != 700 || std::memcmp(pcm + 200, suffix, sizeof suffix))
        return 1;
    std::ofstream output(argv[2], std::ios::binary);
    output.write(reinterpret_cast<const char*>(pcm), sizeof pcm);
    output.close();
    return !output;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
