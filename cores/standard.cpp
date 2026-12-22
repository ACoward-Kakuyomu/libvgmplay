// SPDX-License-Identifier: MIT
#include <vgm/registry.hpp>
namespace vgm {
extern const vgm_get_plugin_api_fn t6w28_entry;
extern const vgm_get_plugin_api_fn psg_entry;
extern const vgm_get_plugin_api_fn emu2413_entry;
extern const vgm_get_plugin_api_fn opll_entry;
extern const vgm_get_plugin_api_fn opn2_entry;
extern const vgm_get_plugin_api_fn ay_entry;
extern const vgm_get_plugin_api_fn segapcm_entry;
extern const vgm_get_plugin_api_fn rf5c68_entry;
extern const vgm_get_plugin_api_fn rf5c164_entry;
extern const vgm_get_plugin_api_fn pwm_entry;
extern const vgm_get_plugin_api_fn dmg_entry;
extern const vgm_get_plugin_api_fn okim6258_entry;
extern const vgm_get_plugin_api_fn okim6295_entry;
extern const vgm_get_plugin_api_fn scc_entry;
extern const vgm_get_plugin_api_fn ymz280b_entry;
extern const vgm_get_plugin_api_fn multipcm_entry;
extern const vgm_get_plugin_api_fn upd7759_entry;
extern const vgm_get_plugin_api_fn k054539_entry;
extern const vgm_get_plugin_api_fn huc6280_entry;
extern const vgm_get_plugin_api_fn k053260_entry;
extern const vgm_get_plugin_api_fn pokey_entry;
extern const vgm_get_plugin_api_fn saa1099_entry;
extern const vgm_get_plugin_api_fn x1_010_entry;
extern const vgm_get_plugin_api_fn c352_entry;
extern const vgm_get_plugin_api_fn mikey_entry;
extern const vgm_get_plugin_api_fn k007232_entry;
extern const vgm_get_plugin_api_fn k005289_entry;
extern const vgm_get_plugin_api_fn msm5205_entry;
extern const vgm_get_plugin_api_fn msm5232_entry;
extern const vgm_get_plugin_api_fn ics2115_entry;
extern const vgm_get_plugin_api_fn bsmt2000_entry;
extern const vgm_get_plugin_api_fn ga20_entry;
extern const vgm_get_plugin_api_fn c140_entry;
extern const vgm_get_plugin_api_fn nes_entry;
extern const vgm_get_plugin_api_fn wonderswan_entry;
extern const vgm_get_plugin_api_fn vsu_entry;
extern const vgm_get_plugin_api_fn ymf271_entry;
extern const vgm_get_plugin_api_fn scsp_entry;
extern const vgm_get_plugin_api_fn es5503_entry;
extern const vgm_get_plugin_api_fn es5505_entry;
extern const vgm_get_plugin_api_fn qsound_entry;
Status add_yamaha(Registry&);
Status Registry::add_standard() {
#ifdef VGM_CORE_EMU76489
    if (auto err = add_builtin(psg_entry))
        return err;
#endif
#ifdef VGM_CORE_T6W28
    if (auto err = add_builtin(t6w28_entry))
        return err;
#endif
#ifdef VGM_CORE_EMU2413
    if (auto err = add_builtin(emu2413_entry))
        return err;
#endif
#ifdef VGM_CORE_OPLL
    if (auto err = add_builtin(opll_entry))
        return err;
#endif
#ifdef VGM_CORE_OPN2
    if (auto err = add_builtin(opn2_entry))
        return err;
#endif
#ifdef VGM_CORE_EMU2149
    if (auto err = add_builtin(ay_entry))
        return err;
#endif
#ifdef VGM_CORE_SEGAPCM
    if (auto err = add_builtin(segapcm_entry))
        return err;
#endif
#ifdef VGM_CORE_RF5C68
    if (auto err = add_builtin(rf5c68_entry))
        return err;
#endif
#ifdef VGM_CORE_RF5C164
    if (auto err = add_builtin(rf5c164_entry))
        return err;
#endif
#ifdef VGM_CORE_PWM
    if (auto err = add_builtin(pwm_entry))
        return err;
#endif
#ifdef VGM_CORE_DMG
    if (auto err = add_builtin(dmg_entry))
        return err;
#endif
#ifdef VGM_CORE_OKIM6258
    if (auto err = add_builtin(okim6258_entry))
        return err;
#endif
#ifdef VGM_CORE_OKIM6295
    if (auto err = add_builtin(okim6295_entry))
        return err;
#endif
#ifdef VGM_CORE_SCC
    if (auto err = add_builtin(scc_entry))
        return err;
#endif
#ifdef VGM_CORE_YMZ280B
    if (auto err = add_builtin(ymz280b_entry))
        return err;
#endif
#ifdef VGM_CORE_MULTIPCM
    if (auto err = add_builtin(multipcm_entry))
        return err;
#endif
#ifdef VGM_CORE_UPD7759
    if (auto err = add_builtin(upd7759_entry))
        return err;
#endif
#ifdef VGM_CORE_K054539
    if (auto err = add_builtin(k054539_entry))
        return err;
#endif
#ifdef VGM_CORE_HUC6280
    if (auto err = add_builtin(huc6280_entry))
        return err;
#endif
#ifdef VGM_CORE_K053260
    if (auto err = add_builtin(k053260_entry))
        return err;
#endif
#ifdef VGM_CORE_POKEY
    if (auto err = add_builtin(pokey_entry))
        return err;
#endif
#ifdef VGM_CORE_SAA1099
    if (auto err = add_builtin(saa1099_entry))
        return err;
#endif
#ifdef VGM_CORE_X1_010
    if (auto err = add_builtin(x1_010_entry))
        return err;
#endif
#ifdef VGM_CORE_C352
    if (auto err = add_builtin(c352_entry))
        return err;
#endif
#ifdef VGM_CORE_MIKEY
    if (auto err = add_builtin(mikey_entry))
        return err;
#endif
#ifdef VGM_CORE_K007232
    if (auto err = add_builtin(k007232_entry))
        return err;
#endif
#ifdef VGM_CORE_K005289
    if (auto err = add_builtin(k005289_entry))
        return err;
#endif
#ifdef VGM_CORE_MSM5205
    if (auto err = add_builtin(msm5205_entry))
        return err;
#endif
#ifdef VGM_CORE_MSM5232
    if (auto err = add_builtin(msm5232_entry))
        return err;
#endif
#ifdef VGM_CORE_ICS2115
    if (auto err = add_builtin(ics2115_entry))
        return err;
#endif
#ifdef VGM_CORE_BSMT2000
    if (auto err = add_builtin(bsmt2000_entry))
        return err;
#endif
#ifdef VGM_CORE_GA20
    if (auto err = add_builtin(ga20_entry))
        return err;
#endif
#ifdef VGM_CORE_WONDERSWAN
    if (auto err = add_builtin(wonderswan_entry))
        return err;
#endif
#ifdef VGM_CORE_VSU
    if (auto err = add_builtin(vsu_entry))
        return err;
#endif
#ifdef VGM_CORE_YMF271
    if (auto err = add_builtin(ymf271_entry))
        return err;
#endif
#ifdef VGM_CORE_SCSP
    if (auto err = add_builtin(scsp_entry))
        return err;
#endif
#ifdef VGM_CORE_ES5503
    if (auto err = add_builtin(es5503_entry))
        return err;
#endif
#ifdef VGM_CORE_ES5505
    if (auto err = add_builtin(es5505_entry))
        return err;
#endif
#ifdef VGM_CORE_QSOUND
    if (auto err = add_builtin(qsound_entry))
        return err;
#endif
#ifdef VGM_CORE_NES
    if (auto err = add_builtin(nes_entry))
        return err;
#endif
#ifdef VGM_CORE_C140
    if (auto err = add_builtin(c140_entry))
        return err;
#endif
#ifdef VGM_CORE_YAMAHA
    return add_yamaha(*this);
#else
    return {};
#endif
}
} // namespace vgm
