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
/* Player C ABI 1.6. 1.5 adds S98, 1.6 adds program negotiation. */
#define VGM_PLAYER_MINOR UINT32_C(7)
#define VGM_PLAYER_FORMAT_VGM UINT32_C(1)
#define VGM_PLAYER_FORMAT_S98 UINT32_C(2)
#define VGM_PLAYER_FORMAT_KSS UINT32_C(3)
#define VGM_PLAYER_FORMAT_HES UINT32_C(4)
#define VGM_PLAYER_FORMAT_NSF UINT32_C(5)
#define VGM_PLAYER_FORMAT_SPC UINT32_C(6)
#define VGM_PLAYER_FORMAT_PSF1 UINT32_C(7)
#define VGM_PLAYER_FORMAT_MDX UINT32_C(8)
#define VGM_PLAYER_FORMAT_FMP UINT32_C(10)
#define VGM_PLAYER_FORMAT_ZMD UINT32_C(11)
/* Player 1.6 handles use these legacy IDs even with a newer library.
   Player 1.7 reserves 0..255 for VGM. Use the IDs matching the creating table. */
#define VGM_PLAYER_1_6_S_DSP UINT32_C(0xf0)
#define VGM_PLAYER_1_6_SPU UINT32_C(0xf1)
#define VGM_PLAYER_1_6_PCM8 UINT32_C(0xf2)
#define VGM_PLAYER_1_6_PPZ8 UINT32_C(0xf3)
/* Player 1.7 MDX PCM8 track only, instance 0. Not a plugin chip ID. */
#define VGM_PLAYER_PCM8 UINT32_C(0x102)
/* Player 1.7 FMP PPZ8 track only, instance 0. Not a plugin chip ID. */
#define VGM_PLAYER_PPZ8 UINT32_C(0x103)
/* Player 1.7 PSF1 track only, instance 0. Not a plugin chip ID. */
#define VGM_PLAYER_SPU UINT32_C(0x101)
/* Player 1.7 SPC track only, instance 0. Not a plugin chip ID. */
#define VGM_PLAYER_S_DSP UINT32_C(0x100)
/* Player-only PCM formats for synchronous tracks. Not plugin format IDs. */
#define VGM_PLAYER_PCM_SPC_BRR UINT32_C(6)
#define VGM_PLAYER_PCM_PSX_ADPCM UINT32_C(7)
typedef struct vgm_player_format_info {
    uint32_t struct_size, format, format_version, reserved;
} vgm_player_format_info;
#define VGM_PLAYER_ALL_INSTANCES UINT32_MAX
typedef struct vgm_player vgm_player;
typedef struct vgm_player_key { uint32_t chip, instance; } vgm_player_key;
typedef struct vgm_player_bytes { const uint8_t *data; uint64_t size; } vgm_player_bytes;

enum { VGM_PLAYER_STRICT, VGM_PLAYER_COMPAT };
enum { VGM_PLAYER_AUTO, VGM_PLAYER_REPEAT, VGM_PLAYER_UNBOUNDED };
enum { VGM_PLAYER_SINC, VGM_PLAYER_LINEAR };
enum { VGM_PLAYER_S16, VGM_PLAYER_F32 };
#define VGM_PLAYER_MELODY_REFERENCE 0u
#define VGM_PLAYER_MELODY_CUSTOM 1u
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

/* Since 1.6. KSS, HES and NSF selectors are driver values. */
enum { VGM_PROGRAM_SONG = 1, VGM_PROGRAM_DURATION = 2, VGM_PROGRAM_FADE = 4 };
enum { VGM_TIME_ABSENT, VGM_TIME_DEFAULT, VGM_TIME_TAG, VGM_TIME_EXPLICIT, VGM_TIME_PLAYLIST,
       VGM_TIME_MEASURED };
typedef struct vgm_player_program_options {
    uint32_t struct_size, fields, song, reserved;
    uint64_t duration_ms, fade_ms;
} vgm_player_program_options;
/* NSF v1 header bit order: VRC6, VRC7, FDS, MMC5, N163, Sunsoft 5B.
   Synchronous expansions share NES APU:0. Gains are device-specific
   calibration factors, zero for absent expansions, not signal levels. */
typedef struct vgm_player_nsf_mix {
    uint32_t struct_size, declared_mask, synchronous_mask, reserved;
    double apu_gain, expansion_gain[6];
} vgm_player_nsf_mix;
typedef struct vgm_player_program_info {
    uint32_t struct_size, first, last, initial, selected, has_count, count, resources, missing;
    uint32_t duration_source, fade_source, unbounded;
    uint64_t duration_ms, fade_ms;
} vgm_player_program_info;
typedef struct vgm_player_resource {
    uint32_t struct_size, supplied;
    const char *name; /* UTF-8, borrowed until player destruction */
} vgm_player_resource;

typedef struct vgm_player_info {
    /* version and declared lengths are VGM-specific, zero for S98. */
    uint32_t struct_size, version, declared_ticks, declared_loop;
    uint64_t ticks, loop_ticks, chip_count;
    const char *gd3[11]; /* UTF-8, VGM field order */
} vgm_player_info;
typedef struct vgm_player_chip {
    uint32_t struct_size, variant;
    vgm_player_key key;
    uint64_t clock_hz, required_caps;
} vgm_player_chip;
/* File gains after probe, independent of open, controls and external cores.
   Mode bits describe the last absolute assignment and subsequent relative factors. */
enum { VGM_VOLUME_DEFAULT = 0, VGM_VOLUME_ABSOLUTE = 1, VGM_VOLUME_RELATIVE = 2 };
typedef struct vgm_player_volume {
    uint32_t struct_size, raw_modifier;
    int32_t modifier;
    uint32_t main_mode, ssg_mode, has_ssg;
    double master, main, ssg;
    double builtin_ssg, effective_main, effective_ssg; /* SSG factors zero if !has_ssg */
} vgm_player_volume;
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

/* Since 1.1. Name is inline ASCII, e.g. "C#". MIDI 60 is C4. */
typedef struct vgm_player_pitch {
    uint32_t struct_size, midi;
    int32_t octave;
    char name[4];
    double cents;
} vgm_player_pitch;

/* Since 1.2. Sample identity includes all fields except struct_size.
   The digest covers complete decoded mono samples in signed 16-bit LE order. */
typedef struct vgm_player_sample_key {
    uint32_t struct_size, schema, format, decoder_version;
    uint64_t sample_count;
    uint8_t sha256[32];
} vgm_player_sample_key;

/* Ticket valid only for the issuing live player, generation and material. */
typedef struct vgm_player_pcm_state {
    uint32_t struct_size, reserved;
    vgm_player_key key;
    vgm_player *owner;
    uint64_t playback;
    vgm_pcm_voice_state_v1 state;
} vgm_player_pcm_state;

typedef vgm_status (VGM_CALL *vgm_player_pcm_read)(const vgm_player_pcm_state *, uint64_t offset,
                                                   uint64_t count, int16_t *out);
typedef void (VGM_CALL *vgm_player_pcm_observer)(void *, const vgm_player_pcm_state *, vgm_player_pcm_read);

enum { VGM_PCM_REFERENCE = 1, VGM_PCM_EXTERNAL_ANALYSIS = 2, VGM_PCM_AUTOCORRELATION = 3 };
/* Value only. Offsets are relative to the decoded material origin. */
typedef struct vgm_player_pcm_definition {
    uint32_t struct_size, source;
    vgm_player_sample_key key;
    uint64_t start, loop;
    uint32_t has_loop, reserved;
    double cycles_per_sample;
    uint32_t has_pitch, analysis_version;
    uint64_t analysis_offset, analysis_count; /* Relative to origin, in decoded samples. */
    /* Intrinsic correlation and optional external confidence are independent.
       For VGM_PCM_EXTERNAL_ANALYSIS set has_confidence=1 and confidence in [0,1]
       before resolve. Leave absent fields zero. */
    uint32_t has_periodicity, has_confidence;
    double periodicity, confidence;
} vgm_player_pcm_definition;

typedef struct vgm_player_pcm_pitch {
    uint32_t struct_size, source, has_note, has_frequency;
    double frequency_hz;
    vgm_player_pitch note; /* Valid only when has_note is set. */
} vgm_player_pcm_pitch;

typedef struct vgm_player_pcm_api_v1 {
    uint32_t struct_size, major, minor, reserved;
    vgm_status (VGM_CALL *identify_copy)(uint32_t format, const int16_t *samples,
                                         uint64_t count, vgm_player_sample_key *out);
    vgm_status (VGM_CALL *state)(vgm_player *, vgm_player_key, uint32_t, vgm_player_pcm_state *);
    vgm_status (VGM_CALL *copy)(vgm_player *, const vgm_player_pcm_state *, uint64_t offset,
                                uint64_t count, int16_t *out, uint64_t capacity, uint64_t *needed);
    vgm_status (VGM_CALL *identify)(vgm_player *, const vgm_player_pcm_state *, vgm_player_sample_key *);
    vgm_status (VGM_CALL *observe)(vgm_player *, vgm_player_pcm_observer, void *);
    vgm_status (VGM_CALL *relative)(const vgm_player_sample_key *current, double speed,
                                    const vgm_player_sample_key *reference, double reference_speed,
                                    double *semitones);
    /* Supply matching key and state snapshots. No registration or sample reads. */
    vgm_status (VGM_CALL *define_reference)(const vgm_player_sample_key *, const vgm_pcm_voice_state_v1 *,
                                            double hz, double samples_per_second, vgm_player_pcm_definition *);
    vgm_status (VGM_CALL *define_cycles)(const vgm_player_sample_key *, const vgm_pcm_voice_state_v1 *,
                                         double cycles_per_sample, vgm_player_pcm_definition *);
    vgm_status (VGM_CALL *resolve)(const vgm_player_sample_key *, const vgm_pcm_voice_state_v1 *,
                                   const vgm_player_pcm_definition *, double a4_hz, vgm_player_pcm_pitch *);
    /* Complete immutable copy, starting at origin. A rejected estimate is OK with has_pitch zero. */
    vgm_status (VGM_CALL *analyze)(const vgm_pcm_voice_state_v1 *, const int16_t *samples,
                                   uint64_t count, vgm_player_pcm_definition *out);
} vgm_player_pcm_api_v1;

typedef struct vgm_player_peak_api_v1 {
    uint32_t struct_size, major, minor, reserved;
    vgm_status (VGM_CALL *count)(vgm_player *, vgm_player_key, uint32_t *count);
    vgm_status (VGM_CALL *info)(vgm_player *, vgm_player_key, uint32_t index, vgm_peak_info_v1 *);
    vgm_status (VGM_CALL *enable)(vgm_player *, vgm_player_key, uint32_t enabled);
    vgm_status (VGM_CALL *read)(vgm_player *, vgm_player_key, uint32_t voice_id, vgm_voice_peak_v1 *);
    vgm_status (VGM_CALL *clear)(vgm_player *, vgm_player_key);
} vgm_player_peak_api_v1;

/* Since Player 1.6. A selectable range need not have a known song count. */
typedef struct vgm_player_catalog {
    uint32_t struct_size, first, last, initial, has_count, count, list_count;
} vgm_player_catalog;
enum {
    VGM_SONG_TITLE = 1, VGM_SONG_ARTIST = 2, VGM_SONG_DURATION = 4, VGM_SONG_FADE = 8,
    VGM_SONG_INTRO = 16, VGM_SONG_LOOP = 32, VGM_SONG_REPEAT = 64, VGM_SONG_TYPE = 128
};
typedef struct vgm_player_song {
    uint32_t struct_size, song_id;
    uint64_t valid_fields;
    vgm_player_bytes title, artist; /* Borrowed UTF-8, not necessarily terminated. */
    uint64_t duration_ms, fade_ms, intro_ms, loop_ms;
    uint32_t repeat_count, raw_type;
    uint32_t title_source, artist_source, duration_source, fade_source;
    uint32_t intro_source, loop_source, repeat_source, type_source;
} vgm_player_song;
typedef struct vgm_playlist vgm_playlist;
enum { VGM_M3U = 1, VGM_M3U8 = 2 };
typedef struct vgm_playlist_entry {
    uint32_t struct_size, has_song;
    vgm_player_bytes file, format, number;
    vgm_player_song song;
} vgm_playlist_entry;
typedef struct vgm_playlist_diagnostic {
    uint32_t struct_size, line; /* 1-based physical line, 0 for input-wide errors */
    uint64_t offset; /* byte offset of line start */
    const char *message; /* static, valid until unload */
} vgm_playlist_diagnostic;
typedef struct vgm_player_song_api_v1 {
    uint32_t struct_size, major, minor;
    vgm_status (VGM_CALL *catalog)(vgm_player *, vgm_player_catalog *);
    vgm_status (VGM_CALL *song_at)(vgm_player *, uint32_t index, vgm_player_song *);
    vgm_status (VGM_CALL *song_info)(vgm_player *, uint32_t song_id, vgm_player_song *);
    vgm_status (VGM_CALL *parse_playlist)(vgm_player_bytes, uint32_t encoding, vgm_playlist **,
                                         vgm_playlist_diagnostic *);
    void (VGM_CALL *destroy_playlist)(vgm_playlist *);
    vgm_status (VGM_CALL *playlist_count)(const vgm_playlist *, uint32_t *);
    vgm_status (VGM_CALL *playlist_entry)(const vgm_playlist *, uint32_t, vgm_playlist_entry *);
    vgm_status (VGM_CALL *resolve)(vgm_player *, const vgm_playlist *, uint32_t index,
                                   const vgm_player_program_options *, vgm_player_song *);
    vgm_status (VGM_CALL *open_entry)(vgm_player *, const vgm_player_options *,
                                      const vgm_player_program_options *, const vgm_playlist *, uint32_t index);
} vgm_player_song_api_v1;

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
    /* Since 1.1. Same index as chip(). */
    vgm_status (VGM_CALL *volume)(vgm_player *, uint64_t index, vgm_player_volume *);
    /* Since 1.1. Requires VGM_VOICE_FREQUENCY. Pass 440.0 for standard tuning. */
    vgm_status (VGM_CALL *pitch)(vgm_player *, const vgm_voice_state_v1 *, double a4_hz, vgm_player_pitch *);
    /* Since 1.2. Independent, borrowed PCM API table. */
    const vgm_player_pcm_api_v1 *(VGM_CALL *pcm)(uint32_t major, uint32_t minor);
    /* Since 1.3. Independent, borrowed Voice Peak API table. */
    const vgm_player_peak_api_v1 *(VGM_CALL *peaks)(uint32_t major, uint32_t minor);
    /* Since 1.4. As open, with a 2 MiB ROM shared by all YMF278B instances.
       Inputs borrowed during this call. NULL expected_crc32 disables verification.
       Requires YMF278B and no embedded 0x84 block. */
    vgm_status (VGM_CALL *open_with_opl4_rom)(vgm_player *, const vgm_player_options *,
                                              vgm_player_bytes rom, const uint32_t *expected_crc32);
    /* Since 1.5. After probe. VGM/VGZ: packed VGM version. S98: numeric revision. */
    vgm_status (VGM_CALL *format_info)(vgm_player *, vgm_player_format_info *);
    /* Since 1.6. Only after a program probe. Names are length-delimited UTF-8 on input. */
    vgm_status (VGM_CALL *program_info)(vgm_player *, vgm_player_program_info *);
    vgm_status (VGM_CALL *resource_name)(vgm_player *, uint32_t, vgm_player_resource *);
    vgm_status (VGM_CALL *add_resource)(vgm_player *, vgm_player_bytes name, vgm_player_bytes data);
    vgm_status (VGM_CALL *open_program)(vgm_player *, const vgm_player_options *,
                                       const vgm_player_program_options *);
    const vgm_player_song_api_v1 *(VGM_CALL *songs)(uint32_t major, uint32_t minor);
    /* Since 1.6. Available after NSF probe, without executing the program. */
    vgm_status (VGM_CALL *nsf_mix)(vgm_player *, vgm_player_nsf_mix *);
} vgm_player_api_v1;

typedef const vgm_player_api_v1 *(VGM_CALL *vgm_get_player_api_fn)(uint32_t major, uint32_t minor);
VGM_PLAYER_API const vgm_player_api_v1 *VGM_CALL vgm_get_player_api(uint32_t major, uint32_t minor);
#ifdef __cplusplus
}
#endif
#endif
