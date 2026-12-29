// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) pSXAuthor, R. Belmont
// Copyright (c) 2026 kyorohiro (standalone adaptation and C interface)
// Reduced Tetorica cd57151d84d443e9e507c9ac0c63e47c723baeeb spu.h for
// the envelope rates only. See third_party/tetorica/cores/mame-ps1-spu/LICENSE.
#pragma once
namespace vgm::psx {
struct spu_device {
    float linear_rate[108]{}, pos_exp_rate[100]{}, neg_exp_rate[108]{}, decay_rate[16]{};
    float linear_release_rate[27]{}, exp_release_rate[27]{};
    static constexpr float freq_multiplier = 1.f;
    float ms_to_rate(float ms) const { return 1.f / (ms * 44.1f); }
    float s_to_rate(float s) const { return ms_to_rate(s * 1000.f); }
    void generate_linear_rate_table();
    void generate_pos_exp_rate_table();
    void generate_neg_exp_rate_table();
    void generate_decay_rate_table();
    void generate_linear_release_rate_table();
    void generate_exp_release_rate_table();
    float get_linear_rate(int);
    float get_pos_exp_rate(int);
    float get_neg_exp_rate(int);
    float get_decay_rate(int);
    float get_sustain_level(int);
    float get_linear_release_rate(int);
    float get_exp_release_rate(int);
};
}
