#ifndef DISTRHO_PLUGIN_INFO_H_INCLUDED
#define DISTRHO_PLUGIN_INFO_H_INCLUDED

#define DISTRHO_PLUGIN_BRAND "lanmower"
#define DISTRHO_PLUGIN_BRAND_ID Lnmw

#ifdef CLEANMUSIC_STUDIO
#define DISTRHO_PLUGIN_UNIQUE_ID ClMs
#define DISTRHO_PLUGIN_NAME "CleanMusic Studio"
#define DISTRHO_PLUGIN_URI "https://github.com/AnEntrypoint/cleanmusic#studio"
#define DISTRHO_PLUGIN_CLAP_ID "io.github.anentrypoint.cleanmusic.studio"
#else
#define DISTRHO_PLUGIN_UNIQUE_ID ClMu
#define DISTRHO_PLUGIN_NAME "CleanMusic"
#define DISTRHO_PLUGIN_URI "https://github.com/AnEntrypoint/cleanmusic"
#define DISTRHO_PLUGIN_CLAP_ID "io.github.anentrypoint.cleanmusic"
#endif

#define DISTRHO_PLUGIN_NUM_INPUTS 2
#define DISTRHO_PLUGIN_NUM_OUTPUTS 2
#define DISTRHO_PLUGIN_HAS_UI 0
#define DISTRHO_PLUGIN_IS_RT_SAFE 1
#define DISTRHO_PLUGIN_WANT_LATENCY 1
#define DISTRHO_PLUGIN_WANT_PROGRAMS 0
#define DISTRHO_PLUGIN_WANT_STATE 1
#define DISTRHO_PLUGIN_WANT_FULL_STATE 1

#define DISTRHO_PLUGIN_LV2_CATEGORY "lv2:FilterPlugin"
#define DISTRHO_PLUGIN_VST3_CATEGORIES "Fx|Restoration|Stereo"
#define DISTRHO_PLUGIN_CLAP_FEATURES "audio-effect", "restoration", "stereo"

#endif
