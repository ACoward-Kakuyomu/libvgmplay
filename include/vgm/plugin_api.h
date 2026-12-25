/* SPDX-License-Identifier: MIT */
#ifndef VGM_PLUGIN_API_H
#define VGM_PLUGIN_API_H

#include <stdint.h>
#include <stddef.h>

#if defined(_WIN32)
#  define VGM_CALL __cdecl
#  if defined(VGM_PLUGIN_EXPORTS)
#    define VGM_API __declspec(dllexport)
#  else
#    define VGM_API
#  endif
#elif defined(__GNUC__) || defined(__clang__)
#  define VGM_CALL
#  define VGM_API __attribute__((visibility("default")))
#else
#  define VGM_CALL
#  define VGM_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Plugin ABI 1.0. Releases with the same ABI major preserve backward compatibility. Extensions are versioned independently. */
#define VGM_ABI_MAJOR UINT32_C(1)
#define VGM_ABI_MINOR UINT32_C(0)
#define VGM_MAX_CHANNELS UINT32_C(16)

typedef int32_t vgm_status;
typedef struct vgm_instance vgm_instance;

enum {
    VGM_OK = 0, VGM_INVALID_ARGUMENT = 1, VGM_UNSUPPORTED = 2,
    VGM_OVERFLOW = 3, VGM_OUT_OF_MEMORY = 4, VGM_CORE_ERROR = 5,
    VGM_SINK_ERROR = 6, VGM_FAILED_INSTANCE = 7
};

enum {
    VGM_CHIP_SN76489 = 0x00, VGM_CHIP_YM2413, VGM_CHIP_YM2612, VGM_CHIP_YM2151,
    VGM_CHIP_SEGA_PCM, VGM_CHIP_RF5C68, VGM_CHIP_YM2203, VGM_CHIP_YM2608,
    VGM_CHIP_YM2610, VGM_CHIP_YM3812, VGM_CHIP_YM3526, VGM_CHIP_Y8950,
    VGM_CHIP_YMF262, VGM_CHIP_YMF278B, VGM_CHIP_YMF271, VGM_CHIP_YMZ280B,
    VGM_CHIP_RF5C164, VGM_CHIP_PWM, VGM_CHIP_AY8910, VGM_CHIP_GAME_BOY,
    VGM_CHIP_NES_APU, VGM_CHIP_MULTI_PCM, VGM_CHIP_UPD7759, VGM_CHIP_OKIM6258,
    VGM_CHIP_OKIM6295, VGM_CHIP_SCC, VGM_CHIP_K054539, VGM_CHIP_HUC6280,
    VGM_CHIP_C140, VGM_CHIP_K053260, VGM_CHIP_POKEY, VGM_CHIP_QSOUND,
    VGM_CHIP_SCSP, VGM_CHIP_WONDERSWAN, VGM_CHIP_VSU, VGM_CHIP_SAA1099,
    VGM_CHIP_ES5503, VGM_CHIP_ES5505, VGM_CHIP_X1_010, VGM_CHIP_C352, VGM_CHIP_GA20 = 0x28,
    VGM_CHIP_MIKEY = 0x29, VGM_CHIP_K007232, VGM_CHIP_K005289, VGM_CHIP_MSM5205,
    VGM_CHIP_MSM5232, VGM_CHIP_BSMT2000, VGM_CHIP_ICS2115 = 0x2f
};

enum {
    VGM_VARIANT_STANDARD = 0,
    VGM_VARIANT_SN76496 = 1, VGM_VARIANT_T6W28 = 2,
    VGM_VARIANT_VRC7 = 1, VGM_VARIANT_YM3438 = 1, VGM_VARIANT_YM2610B = 1,
    VGM_VARIANT_YM2149 = 1, VGM_VARIANT_NES_FDS = 1, VGM_VARIANT_SCC_PLUS = 1,
    VGM_VARIANT_C140_SYSTEM2 = 0, VGM_VARIANT_C140_SYSTEM21 = 1,
    VGM_VARIANT_ASIC219 = 2, VGM_VARIANT_ES5506 = 1, VGM_VARIANT_UPD7759_SLAVE = 1,
    VGM_VARIANT_AY8912 = 0x101, VGM_VARIANT_AY8913 = 0x102, VGM_VARIANT_AY8930 = 0x103,
    VGM_VARIANT_AY8914 = 0x104,
    VGM_VARIANT_YM3439 = 0x111, VGM_VARIANT_YMZ284 = 0x112, VGM_VARIANT_YMZ294 = 0x113
};

enum {
    VGM_WRITE_REG = 1, VGM_WRITE_PORT, VGM_WRITE_MMIO,
    VGM_WRITE_STEREO, VGM_WRITE_BANK, VGM_WRITE_CLOCK
};
enum { VGM_REGION_ROM = 1, VGM_REGION_RAM, VGM_REGION_WAVETABLE };
enum { VGM_CONFIG_VGM_VERSION = 1, VGM_CONFIG_CHIP_FLAGS, VGM_CONFIG_NATIVE_RATE_HINT_HZ };
enum { VGM_OPTION_REQUIRED = 1 };
enum {
    VGM_OUTPUT_UNUSED = 0, VGM_OUTPUT_MONO, VGM_OUTPUT_LEFT, VGM_OUTPUT_RIGHT,
    VGM_OUTPUT_FM, VGM_OUTPUT_SSG, VGM_OUTPUT_ADPCM_A, VGM_OUTPUT_ADPCM_B, VGM_OUTPUT_AUX
};

#define VGM_CAP_REG8          (UINT64_C(1) << 0)
#define VGM_CAP_REG16         (UINT64_C(1) << 1)
#define VGM_CAP_PORT          (UINT64_C(1) << 2)
#define VGM_CAP_PACKED        (UINT64_C(1) << 3)
#define VGM_CAP_MMIO          (UINT64_C(1) << 4)
#define VGM_CAP_ROM           (UINT64_C(1) << 5)
#define VGM_CAP_RAM           (UINT64_C(1) << 6)
#define VGM_CAP_WAVETABLE     (UINT64_C(1) << 7)
#define VGM_CAP_BANK          (UINT64_C(1) << 8)
#define VGM_CAP_RUNTIME_CLOCK (UINT64_C(1) << 9)
#define VGM_CAP_STEREO_MASK   (UINT64_C(1) << 10)
#define VGM_CAP_STEREO        (UINT64_C(1) << 11)
#define VGM_CAP_MULTI_OUTPUT  (UINT64_C(1) << 12)
#define VGM_CAP_TIMING_SAMPLE (UINT64_C(1) << 13)
#define VGM_CAP_TIMING_CYCLE  (UINT64_C(1) << 14)
#define VGM_CAP_V1_0_MASK     ((UINT64_C(1) << 15) - 1)

/* v1 time and array element layouts are fixed for the ABI major. */
typedef struct vgm_time_v1 {
    uint64_t tick;
    uint32_t frac;
    uint32_t reserved;
} vgm_time_v1;

/* Optional voice extension, ABI 1.0. IDs are instance-local, independent of PCM buses. */
#define VGM_EXT_VOICE UINT32_C(1)
#define VGM_VOICE_INFO_MUTE UINT32_C(1)
#define VGM_VOICE_INFO_STATE UINT32_C(2)
enum {
    VGM_VOICE_TONE = 1, VGM_VOICE_NOISE, VGM_VOICE_FM, VGM_VOICE_RHYTHM,
    VGM_VOICE_PULSE, VGM_VOICE_TRIANGLE, VGM_VOICE_DMC, VGM_VOICE_WAVE, VGM_VOICE_PCM
};
enum {
    VGM_VOICE_ACTIVE = 1, VGM_VOICE_KEY_ON = 2, VGM_VOICE_FREQUENCY = 4,
    VGM_VOICE_PAN = 8, VGM_VOICE_INSTRUMENT = 16, VGM_VOICE_POSITION = 32,
    VGM_VOICE_LEVEL = 64
};
typedef struct vgm_voice_info_v1 {
    uint32_t struct_size, voice_id, kind, group, capabilities;
    const char *name;
} vgm_voice_info_v1;
typedef struct vgm_voice_state_v1 {
    uint32_t struct_size, valid_fields;
    vgm_time_v1 time;
    uint32_t kind, active, key_on, instrument;
    double frequency_hz;
    uint64_t sample_position;
    uint32_t pan_mask, level;
} vgm_voice_state_v1;
/* Optional Voice Peak 1.0. Independent of VGM_VOICE_LEVEL. */
#define VGM_EXT_VOICE_PEAK UINT32_C(5)
enum { VGM_PEAK_DIRECT = 0, VGM_PEAK_DRY_ONLY = 1 };
enum { VGM_PEAK_DISABLED = 0, VGM_PEAK_EMPTY = 1, VGM_PEAK_VALID = 2, VGM_PEAK_UNAVAILABLE = 3 };
enum { VGM_PEAK_SKIPPED_FIRST = 1 };
typedef struct vgm_peak_info_v1 {
    uint32_t struct_size, voice_id, path, bus_mask;
    uint32_t channel_roles[VGM_MAX_CHANNELS];
    const char *name; /* Borrowed until instance destruction. */
} vgm_peak_info_v1;
typedef struct vgm_voice_peak_v1 {
    uint32_t struct_size, state, flags, valid_mask;
    uint64_t begin, end; /* Native frames [begin,end), including lookahead. */
    float peak[VGM_MAX_CHANNELS];
} vgm_voice_peak_v1;
/* Disabled initially. Reset preserves enable, clears the interval. Reads never clear. */
typedef struct vgm_peak_api_v1 {
    uint32_t struct_size, major, minor, reserved;
    vgm_status (VGM_CALL *count)(vgm_instance *, uint32_t *count);
    vgm_status (VGM_CALL *info)(vgm_instance *, uint32_t index, vgm_peak_info_v1 *);
    vgm_status (VGM_CALL *enable)(vgm_instance *, uint32_t enabled);
    vgm_status (VGM_CALL *read)(vgm_instance *, uint32_t voice_id, vgm_voice_peak_v1 *);
    vgm_status (VGM_CALL *clear)(vgm_instance *);
} vgm_peak_api_v1;
/* Optional PCM observation. Positions and lengths are decoded samples. */
#define VGM_EXT_PCM_VOICE UINT32_C(4)
enum {
    VGM_PCM_SIGNED_8 = 1, VGM_PCM_C140_COMPRESSED, VGM_PCM_ASIC219_MULAW, VGM_PCM_MULTIPCM_12,
    VGM_PCM_RF_SIGN_MAGNITUDE
};
enum { VGM_PCM_SPEED = 1, VGM_PCM_START = 2, VGM_PCM_END = 4, VGM_PCM_LOOP = 8,
       VGM_PCM_RANGE = 16, VGM_PCM_COMPLETE = 32 };
typedef struct vgm_pcm_voice_state_v1 {
    uint32_t struct_size, valid_fields, voice_id, format;
    vgm_voice_state_v1 voice;
    uint64_t trigger, material;
    double speed;
    uint64_t start, end, loop, origin, length;
} vgm_pcm_voice_state_v1;
typedef struct vgm_pcm_voice_api_v1 {
    uint32_t struct_size, major, minor, reserved;
    vgm_status (VGM_CALL *state)(vgm_instance *, uint32_t voice_id, vgm_pcm_voice_state_v1 *);
    /* offset is relative to origin. The caller supplies count writable samples. */
    vgm_status (VGM_CALL *copy)(vgm_instance *, uint32_t voice_id, uint64_t offset,
                                uint64_t count, int16_t *out);
} vgm_pcm_voice_api_v1;

/* Optional raw OPLL melody, once after create/reset and before playback. */
#define VGM_EXT_OPLL_MELODY UINT32_C(2)
typedef struct vgm_opll_melody_api_v1 {
    uint32_t struct_size, major, minor, reserved;
    vgm_status (VGM_CALL *load)(vgm_instance *, const uint8_t *bytes, uint32_t byte_count);
} vgm_opll_melody_api_v1;

/* YM2413 only. Load 24 bytes once after create/reset, before the melody. */
#define VGM_EXT_OPLL_RHYTHM UINT32_C(3)
typedef vgm_opll_melody_api_v1 vgm_opll_rhythm_api_v1;

typedef struct vgm_voice_api_v1 {
    uint32_t struct_size, major, minor, reserved;
    uint32_t (VGM_CALL *count)(vgm_instance *);
    vgm_status (VGM_CALL *info)(vgm_instance *, uint32_t index, vgm_voice_info_v1 *);
    vgm_status (VGM_CALL *get_mute)(vgm_instance *, uint32_t voice_id, uint32_t *);
    vgm_status (VGM_CALL *set_mute)(vgm_instance *, uint32_t voice_id, uint32_t muted);
    vgm_status (VGM_CALL *state)(vgm_instance *, uint32_t voice_id, vgm_voice_state_v1 *);
} vgm_voice_api_v1;

typedef struct vgm_write_v1 {
    uint32_t struct_size;
    uint32_t kind;
    uint32_t port;
    uint32_t address;
    uint32_t value;
    uint32_t width_bits;
    uint32_t flags;
    uint32_t reserved;
} vgm_write_v1;

typedef struct vgm_memory_v1 {
    uint32_t struct_size;
    uint32_t region_kind;
    uint32_t region_id;
    uint32_t flags;
    uint64_t image_size;
    uint64_t address;
    uint64_t byte_count;
    const uint8_t *bytes;
} vgm_memory_v1;

typedef struct vgm_config_option_v1 {
    uint32_t struct_size;
    uint32_t key;
    uint32_t flags;
    uint32_t reserved;
    uint64_t value;
} vgm_config_option_v1;

typedef struct vgm_chip_config_v1 {
    uint32_t struct_size;
    uint32_t chip_id;
    uint32_t variant;
    uint32_t instance_index;
    uint64_t clock_hz;
    uint64_t required_caps;
    const vgm_config_option_v1 *options;
    uint32_t option_count;
    uint32_t reserved;
} vgm_chip_config_v1;

typedef struct vgm_chip_support_v1 {
    uint32_t chip_id;
    uint32_t variant;
    uint64_t capabilities;
} vgm_chip_support_v1;

typedef struct vgm_core_descriptor_v1 {
    uint32_t struct_size;
    uint32_t support_count;
    const char *core_id;
    const char *display_name;
    const char *version;
    const char *upstream_revision;
    const char *license_spdx;
    const vgm_chip_support_v1 *support;
} vgm_core_descriptor_v1;

typedef struct vgm_pcm_format_v1 {
    uint32_t struct_size;
    uint32_t channels;
    uint64_t rate_num;
    uint64_t rate_den;
    uint32_t channel_roles[VGM_MAX_CHANNELS];
} vgm_pcm_format_v1;

typedef vgm_status (VGM_CALL *vgm_emit_pcm_v1)(
    void *user, uint64_t first_frame, const float *interleaved, uint32_t frames);

typedef struct vgm_host_api_v1 {
    uint32_t struct_size;
    uint32_t abi_major;
    uint32_t abi_minor;
    uint32_t reserved;
} vgm_host_api_v1;

typedef struct vgm_plugin_api_v1 {
    uint32_t struct_size;
    uint32_t abi_major;
    uint32_t abi_minor;
    uint32_t reserved;
    uint32_t (VGM_CALL *core_count)(void);
    vgm_status (VGM_CALL *describe)(uint32_t index, vgm_core_descriptor_v1 *out);
    vgm_status (VGM_CALL *create)(uint32_t index, const vgm_chip_config_v1 *config, vgm_instance **out);
    void (VGM_CALL *destroy)(vgm_instance *instance);
    vgm_status (VGM_CALL *reset)(vgm_instance *instance);
    vgm_status (VGM_CALL *get_pcm_format)(vgm_instance *instance, vgm_pcm_format_v1 *out);
    vgm_status (VGM_CALL *advance_to)(vgm_instance *instance, const vgm_time_v1 *time,
                                   vgm_emit_pcm_v1 emit, void *user);
    vgm_status (VGM_CALL *write)(vgm_instance *instance, const vgm_write_v1 *operation);
    vgm_status (VGM_CALL *write_memory)(vgm_instance *instance, const vgm_memory_v1 *operation);
    /* Optional. Borrowed table, valid until instance destruction. */
    vgm_status (VGM_CALL *query_extension)(vgm_instance *instance, uint32_t extension_id,
                                          uint32_t requested_major, uint32_t host_minor,
                                          const void **out_api);
} vgm_plugin_api_v1;


typedef const vgm_plugin_api_v1 *(VGM_CALL *vgm_get_plugin_api_fn)(
    uint32_t requested_major, uint32_t host_minor, const vgm_host_api_v1 *host);

VGM_API const vgm_plugin_api_v1 *VGM_CALL vgm_get_plugin_api(
    uint32_t requested_major, uint32_t host_minor, const vgm_host_api_v1 *host);

#ifdef __cplusplus
}
#endif
#endif
