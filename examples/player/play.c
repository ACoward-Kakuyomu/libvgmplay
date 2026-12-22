/* SPDX-License-Identifier: MIT
   Small-score example. Write the first 800 stereo frames as host float32. */
#include <vgm/player.h>
#include <stdio.h>
#include <string.h>

static FILE *open_file(const char *path, const char *mode) {
#ifdef _MSC_VER
    FILE *fp = NULL;
    return fopen_s(&fp, path, mode) == 0 ? fp : NULL;
#else
    return fopen(path, mode);
#endif
}

int main(int argc, char **argv) {
    const vgm_player_api_v1 *api = vgm_get_player_api(1, VGM_PLAYER_MINOR);
    if (argc != 3 || !api || api->struct_size < sizeof(*api) || api->minor != VGM_PLAYER_MINOR || api->major != 1)
        return 1;
    FILE *input = open_file(argv[1], "rb");
    if (!input)
        return 1;
    uint8_t data[65536];
    size_t size = fread(data, 1, sizeof data, input);
    int ok = feof(input) && !ferror(input);
    fclose(input);
    vgm_player *player = NULL;
    if (!ok || api->create(&player) != VGM_OK)
        return 1;
    vgm_player_bytes bytes = {data, size};
    float samples[1600], suffix[1400];
    uint64_t frames = 0;
    ok = api->add_standard(player) == VGM_OK &&
         api->probe(player, bytes, VGM_PLAYER_COMPAT, NULL) == VGM_OK &&
         api->open(player, NULL) == VGM_OK &&
         api->pull(player, samples, 800, &frames, NULL, 0) == VGM_OK && frames == 800 &&
         api->seek(player, 100) == VGM_OK &&
         api->pull(player, suffix, 700, &frames, NULL, 0) == VGM_OK && frames == 700 &&
         memcmp(samples + 200, suffix, sizeof suffix) == 0;
    if (!ok) {
        vgm_player_diagnostic error = {0};
        error.struct_size = sizeof error;
        if (api->last_error(player, &error) == VGM_OK)
            fprintf(stderr, "Player status %d %s\n", (int)error.status, error.message);
    }
    api->destroy(player);
    if (!ok)
        return 1;
    FILE *output = open_file(argv[2], "wb");
    if (!output)
        return 1;
    ok = fwrite(samples, sizeof samples, 1, output) == 1;
    return fclose(output) || !ok;
}
