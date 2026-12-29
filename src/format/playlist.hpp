// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/player.h>
#include <string>
#include <vector>

struct vgm_playlist {
    struct Entry {
        std::string file, format, number, title;
        vgm_player_song song{};
        vgm_playlist_entry view() const;
    };
    std::vector<Entry> entries;
};
namespace vgm {
vgm_status VGM_CALL parse_playlist(vgm_player_bytes, uint32_t, vgm_playlist**, vgm_playlist_diagnostic*);
void VGM_CALL destroy_playlist(vgm_playlist*);
vgm_status VGM_CALL playlist_count(const vgm_playlist*, uint32_t*);
vgm_status VGM_CALL playlist_entry(const vgm_playlist*, uint32_t, vgm_playlist_entry*);
}
