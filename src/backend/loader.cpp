// SPDX-License-Identifier: MIT
#include <vgm/registry.hpp>
#if defined(VGM_ENABLE_PLUGINS)
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#endif
namespace vgm {
Status Registry::load(const std::filesystem::path& path) {
#if defined(VGM_ENABLE_PLUGINS)
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!path.is_absolute() || !fs::is_regular_file(path, ec))
        return Diagnostic{ErrorCode::invalid_input, "expected trusted absolute plugin file", {}, {}};
    auto file = fs::canonical(path, ec);
    if (ec)
        return Diagnostic{ErrorCode::invalid_input, "cannot canonicalize plugin path", {}, {}};
    const auto normalized = path.lexically_normal();
    bool matches = file == normalized;
#ifdef _WIN32
    // canonical() restores on-disk spelling. Don't accept a link that differs only in case.
    if (!matches && CompareStringOrdinal(file.c_str(), -1, normalized.c_str(), -1, TRUE) == CSTR_EQUAL &&
        fs::equivalent(file, normalized, ec)) {
        matches = true;
        for (auto part = normalized; part.has_relative_path(); part = part.parent_path()) {
            const auto attributes = GetFileAttributesW(part.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                matches = false;
                break;
            }
        }
    }
#endif
    if (!matches)
        return Diagnostic{ErrorCode::invalid_input, "plugin path must be free of symbolic links", {}, {}};
    for (const auto& loaded : paths_)
        if (fs::equivalent(loaded, file, ec))
            return Diagnostic{ErrorCode::invalid_input, "plugin already loaded", {}, {}};
#ifdef _WIN32
    auto handle = LoadLibraryExW(file.c_str(), nullptr,
                                 LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!handle)
        return Diagnostic{
            ErrorCode::core_failure, "LoadLibraryExW failed: " + std::to_string(GetLastError()), {}, {}};
    std::shared_ptr<void> owner(handle, [](void* h) { FreeLibrary(static_cast<HMODULE>(h)); });
    auto entry = reinterpret_cast<vgm_get_plugin_api_fn>(GetProcAddress(handle, "vgm_get_plugin_api"));
#else
    auto* handle = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        const auto* message = dlerror();
        return Diagnostic{ErrorCode::core_failure, message ? message : "dlopen failed", {}, {}};
    }
    std::shared_ptr<void> owner(handle, dlclose);
    auto entry = reinterpret_cast<vgm_get_plugin_api_fn>(dlsym(handle, "vgm_get_plugin_api"));
#endif
    if (!entry)
        return Diagnostic{ErrorCode::unsupported, "missing vgm_get_plugin_api", {}, {}};
    if (auto err = add(entry, std::move(owner)))
        return err;
    paths_.push_back(file);
    return {};
#else
    (void)path;
    return Diagnostic{ErrorCode::unsupported, "plugin loading disabled", {}, {}};
#endif
}
} // namespace vgm
