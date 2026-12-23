/* SPDX-License-Identifier: MIT */
#ifndef VGM_PLAYER_H
#define VGM_PLAYER_H
#include <vgm/plugin_api.h>

#if defined(_WIN32) && defined(VGM_PLAYER_EXPORTS)
# define VGM_PLAYER_API __declspec(dllexport)
#elif defined(__GNUC__) && !defined(_WIN32)
# define VGM_PLAYER_API __attribute__((visibility("default")))
#else
# define VGM_PLAYER_API
#endif

#ifdef __cplusplus
extern "C" {
#endif
#define VGM_PLAYER_MAJOR UINT32_C(1)
/* Player C ABI 1.0. Releases with the same ABI major preserve backward compatibility. */
#define VGM_PLAYER_MINOR UINT32_C(0)
#define VGM_PLAYER_ALL_INSTANCES UINT32_MAX
typedef struct vgm_player vgm_player;
typedef struct vgm_player_key { uint32_t chip, instance; } vgm_player_key;
typedef struct vgm_player_bytes { const uint8_t *data; uint64_t size; } vgm_player_bytes;

enum { VGM_PLAYER_STRICT, VGM_PLAYER_COMPAT };
enum { VGM_PLAYER_AUTO, VGM_PLAYER_REPEAT, VGM_PLAYER_UNBOUNDED };
enum { VGM_PLAYER_SINC, VGM_PLAYER_LINEAR };
enum { VGM_PLAYER_S16, VGM_PLAYER_F32 };
enum { VGM_PLAYER_NO_BANK, VGM_PLAYER_YM2413, VGM_PLAYER_VRC7 };
enum { VGM_PLAYER_BEFORE, VGM_PLAYER_AFTER };
enum { VGM_PLAYER_GAIN, VGM_PLAYER_MUTE, VGM_PLAYER_SOLO };
enum { VGM_PLAYER_DEFAULT, VGM_PLAYER_CLI_INSTANCE, VGM_PLAYER_CONFIG_INSTANCE,
       VGM_PLAYER_CLI_CHIP, VGM_PLAYER_CONFIG_CHIP };

typedef struct vgm_player_limits {
    uint32_t struct_size;
    uint64_t input, decoded, gd3, banks, memory, commands, same_tick, stream_writes;
} vgm_player_limits;

typedef struct vgm_player_options {
    uint32_t struct_size, rate, loop_mode, quality;
    uint64_t repeats, limit_ticks; /* zero limit disables the time cap */
    double fade_seconds, master_gain;
    vgm_player_bytes opll_melody, vrc7_melody, opna_rhythm, opll_rhythm;
    vgm_player_bytes opll_bank; /* YM2413: 120 custom melody + 24 rhythm bytes, exclusive */
    uint32_t melody_mode; /* 0: built-in if empty, otherwise reference CRC, 1: custom 120-byte melody */
    uint32_t check_crc, opna_crc32;
} vgm_player_options;

typedef struct vgm_player_info {
    uint32_t struct_size, version, declared_ticks, declared_loop;
    uint64_t ticks, loop_ticks, chip_count;
    const char *gd3[11]; /* UTF-8, VGM field order */
} vgm_player_info;
typedef struct vgm_player_chip {
    uint32_t struct_size, variant;
    vgm_player_key key;
    uint64_t clock_hz, required_caps;
} vgm_player_chip;
typedef struct vgm_player_core {
    uint32_t struct_size, chip, variant, external;
    uint64_t capabilities;
    const char *id, *version, *revision, *license;
} vgm_player_core;
typedef struct vgm_player_track {
    uint32_t struct_size, selection, channels;
    vgm_player_key key;
    vgm_player_core core;
    uint64_t clock_hz, required_caps, rate_num, rate_den;
    double gain;
    uint32_t mute, solo;
} vgm_player_track;
typedef struct vgm_player_position {
    uint32_t struct_size, rate, fading, ended;
    uint64_t frame, play_tick, file_tick, completed_loops, total_frames, track_count;
    double peak;
    uint32_t has_total;
} vgm_player_position;
typedef struct vgm_player_diagnostic {
    uint32_t struct_size;
    vgm_status status;
    const char *message;
    uint32_t has_source, has_chip, has_opcode, opcode;
    uint64_t offset, tick, order;
    vgm_player_key key;
} vgm_player_diagnostic;
typedef struct vgm_player_voice {
    uint32_t struct_size, id, kind, group, capabilities, mute, solo;
    const char *name;
} vgm_player_voice;
typedef struct vgm_player_tap {
    vgm_player_key key;
    uint32_t point;
    float *samples;
    uint64_t capacity_frames;
} vgm_player_tap;
typedef struct vgm_player_event {
    uint32_t struct_size, replay, stream, variant;
    uint64_t file_tick, offset, source_tick, order;
    vgm_time_v1 time;
    vgm_player_key key;
    const vgm_write_v1 *write;
    const vgm_memory_v1 *memory; /* both NULL at seek reset */
} vgm_player_event;

/* Synchronous, non-reentrant. Callback data expires on return. Never throw. */
typedef void (VGM_CALL *vgm_player_observer)(void *, const vgm_player_event *);
typedef vgm_status (VGM_CALL *vgm_player_sink)(void *, const uint8_t *, uint64_t);

/* One owner thread per handle. Initialize struct_size on every versioned input/output.
   All strings are UTF-8 and borrowed. Only destroy releases a player.
   Use one handle per playback. Probe copies input and open copies sound banks. */
typedef struct vgm_player_api_v1 {
    uint32_t struct_size, major, minor;
    vgm_status (VGM_CALL *create)(vgm_player **out);
    void (VGM_CALL *destroy)(vgm_player *);
    vgm_status (VGM_CALL *defaults)(vgm_player_limits *, vgm_player_options *);
    vgm_status (VGM_CALL *add_standard)(vgm_player *);
    vgm_status (VGM_CALL *load)(vgm_player *, const char *trusted_absolute_path);
    uint64_t (VGM_CALL *core_count)(const vgm_player *);
    vgm_status (VGM_CALL *core)(vgm_player *, uint64_t index, vgm_player_core *);
    vgm_status (VGM_CALL *probe)(vgm_player *, vgm_player_bytes, uint32_t mode, const vgm_player_limits *);
    vgm_status (VGM_CALL *info)(vgm_player *, vgm_player_info *);
    vgm_status (VGM_CALL *chip)(vgm_player *, uint64_t index, vgm_player_chip *);
    vgm_status (VGM_CALL *choose)(vgm_player *, vgm_player_key, const char *id, uint32_t from_config);
    vgm_status (VGM_CALL *initial_gain)(vgm_player *, vgm_player_key, double);
    /* Identifies the applicable override, not a requirement to supply external data. */
    vgm_status (VGM_CALL *required_bank)(vgm_player *, uint32_t *bank);
    vgm_status (VGM_CALL *open)(vgm_player *, const vgm_player_options *);
    vgm_status (VGM_CALL *position)(vgm_player *, vgm_player_position *);
    vgm_status (VGM_CALL *pull)(vgm_player *, float *stereo, uint64_t capacity_frames, uint64_t *frames,
                                const vgm_player_tap *, uint32_t tap_count);
    vgm_status (VGM_CALL *seek)(vgm_player *, uint64_t frame);
    vgm_status (VGM_CALL *seek_seconds)(vgm_player *, double);
    vgm_status (VGM_CALL *track)(vgm_player *, uint64_t index, vgm_player_track *);
    vgm_status (VGM_CALL *control)(vgm_player *, vgm_player_key, uint32_t field, double value);
    vgm_status (VGM_CALL *observe)(vgm_player *, vgm_player_observer, void *user);
    vgm_status (VGM_CALL *voice_count)(vgm_player *, vgm_player_key, uint32_t *);
    vgm_status (VGM_CALL *voice)(vgm_player *, vgm_player_key, uint32_t index, vgm_player_voice *);
    vgm_status (VGM_CALL *voice_state)(vgm_player *, vgm_player_key, uint32_t id, vgm_voice_state_v1 *);
    vgm_status (VGM_CALL *voice_control)(vgm_player *, vgm_player_key, uint32_t id, uint32_t field, uint32_t value);
    vgm_status (VGM_CALL *write_wav)(vgm_player *, uint32_t format, vgm_player_sink, void *user);
    uint64_t (VGM_CALL *warning_count)(const vgm_player *);
    vgm_status (VGM_CALL *warning)(const vgm_player *, uint64_t index, vgm_player_diagnostic *);
    vgm_status (VGM_CALL *last_error)(const vgm_player *, vgm_player_diagnostic *);
} vgm_player_api_v1;

typedef const vgm_player_api_v1 *(VGM_CALL *vgm_get_player_api_fn)(uint32_t major, uint32_t minor);
VGM_PLAYER_API const vgm_player_api_v1 *VGM_CALL vgm_get_player_api(uint32_t major, uint32_t minor);
#ifdef __cplusplus
}
#endif
#endif
