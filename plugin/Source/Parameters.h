#pragma once
// Parameter IDs are permanent once a Live set has been saved with them:
// new ones may be appended, existing ones never renamed or reordered.
// Ranges and units mirror the Electron Elephant so its presets translate.

#include <juce_audio_processors/juce_audio_processors.h>

namespace le::param {

// ── step 2 (never reorder) ──
inline constexpr const char* kModMode     = "mod_mode";      // FREE / SYNC / ROOT
inline constexpr const char* kModOctave   = "mod_octave";    // -2..4 (FREE continuous, SYNC stepped)
inline constexpr const char* kModRoot     = "mod_root";      // MIDI note, ROOT mode
inline constexpr const char* kFmIndex     = "fm_index";      // 0..15
inline constexpr const char* kXmod        = "xmod";          // 0..1
inline constexpr const char* kTimbre      = "timbre";        // 0..5
inline constexpr const char* kMorph       = "morph";         // 0..3
inline constexpr const char* kSyncMode    = "sync_mode";     // OFF / HARD / SOFT
inline constexpr const char* kRing        = "ring";
inline constexpr const char* kGlide       = "glide";         // ms
inline constexpr const char* kBendRange   = "bend_range";    // semitones
inline constexpr const char* kMaster      = "master";        // 0..100 %, like the Elephant's OUT
inline constexpr const char* kOversample  = "oversample";    // 1x / 2x / 4x / 8x / 16x
inline constexpr const char* kVoiceTrim   = "voice_trim";    // dB, set by the SEED voice buttons
// ── step 4 ──
inline constexpr const char* kCarrier     = "carrier";       // MORPH / SSAW / PLUCK
inline constexpr const char* kRetrig      = "retrig";
inline constexpr const char* kSsDetune    = "ss_detune";     // 0..1
inline constexpr const char* kSsMix       = "ss_mix";        // 0..1
inline constexpr const char* kKsBright    = "ks_bright";     // %
inline constexpr const char* kKsDecay     = "ks_decay";      // % (DECAY / damp)
inline constexpr const char* kKsExcite    = "ks_excite";     // %
inline constexpr const char* kKsStretch   = "ks_stretch";    // %
inline constexpr const char* kKsPos       = "ks_pos";        // %
inline constexpr const char* kKsDust      = "ks_dust";       // %
inline constexpr const char* kPre         = "pre";           // %
inline constexpr const char* kFold        = "fold";          // 0..5
inline constexpr const char* kFoldSymm    = "fold_symm";     // -100..100
inline constexpr const char* kFoldFb      = "fold_fb";       // 0..30 %
inline constexpr const char* kFoldFbMs    = "fold_fb_ms";    // 0.01..10 ms (2.9 = the Electron)
inline constexpr const char* kDrive       = "drive";         // % (25 = the Electron's tanh)
inline constexpr const char* kCutoff      = "cutoff";        // 0..100 → 20 Hz..20 kHz log
inline constexpr const char* kReso        = "reso";          // %
inline constexpr const char* kFilterMode  = "filter_mode";   // LP4 / LP2 / BP2
inline constexpr const char* kFiltEnvAmt  = "filt_env_amt";  // st
inline constexpr const char* kFiltEnvDec  = "filt_env_dec";  // ms
inline constexpr const char* kEnvMode     = "env_mode";      // DECAY / BOUNCE / ADSR
inline constexpr const char* kEnvTime     = "env_time";      // ms (strike decay)
inline constexpr const char* kEnvCurve    = "env_curve";     // -100..100
inline constexpr const char* kBounceGrav  = "bounce_grav";   // %
inline constexpr const char* kBounceCoeff = "bounce_coeff";  // %
inline constexpr const char* kAdsrAttack  = "adsr_attack";   // ms
inline constexpr const char* kAdsrSustain = "adsr_sustain";  // %
inline constexpr const char* kAdsrRelease = "adsr_release";  // ms
inline constexpr const char* kPitchEnvAmt = "pitch_env_amt"; // st
inline constexpr const char* kPitchEnvDec = "pitch_env_dec"; // ms
inline constexpr const char* kVelFm       = "vel_fm";        // %
inline constexpr const char* kVelCut      = "vel_cut";       // %
inline constexpr const char* kKeyCut      = "key_cut";       // %
inline constexpr const char* kLfoPhase    = "lfo_phase";     // degrees, LFO 2 offset
// per LFO: prefix lfo1_ / lfo2_
inline const char* const kLfoShape[2]   = {"lfo1_shape",   "lfo2_shape"};
inline const char* const kLfoPolar[2]   = {"lfo1_uni",     "lfo2_uni"};
inline const char* const kLfoSync[2]    = {"lfo1_sync",    "lfo2_sync"};      // FREE / SYNC
inline const char* const kLfoRate[2]    = {"lfo1_rate",    "lfo2_rate"};      // 0..100 → 0.02..20 Hz
inline const char* const kLfoDiv[2]     = {"lfo1_div",     "lfo2_div"};       // division index
inline const char* const kLfoDepth[2][14] = {
  {"lfo1_fm", "lfo1_fold", "lfo1_fold_fb", "lfo1_morph", "lfo1_timbre", "lfo1_cutoff", "lfo1_pitch",
   "lfo1_mod_pitch", "lfo1_xmod", "lfo1_rate_mod", "lfo1_strike_dec", "lfo1_ks_stretch", "lfo1_ks_pos", "lfo1_pitch_env"},
  {"lfo2_fm", "lfo2_fold", "lfo2_fold_fb", "lfo2_morph", "lfo2_timbre", "lfo2_cutoff", "lfo2_pitch",
   "lfo2_mod_pitch", "lfo2_xmod", "lfo2_rate_mod", "lfo2_strike_dec", "lfo2_ks_stretch", "lfo2_ks_pos", "lfo2_pitch_env"}};

inline const juce::StringArray kDivisionNames{"32 bar", "16 bar", "8 bar", "4 bar", "2 bar", "1 bar", "1/2", "1/4", "1/8", "1/16", "1/32"};
inline constexpr double kDivisionMult[11] = {1.0 / 128, 1.0 / 64, 1.0 / 32, 1.0 / 16, 1.0 / 8, 1.0 / 4, 1.0 / 2, 1, 2, 4, 8};

inline juce::AudioProcessorValueTreeState::ParameterLayout layout() {
  using namespace juce;
  using P = AudioParameterFloat;
  using R = NormalisableRange<float>;
  AudioProcessorValueTreeState::ParameterLayout l;
  auto f = [&](const char* id, const char* name, float lo, float hi, float step, float def, const char* unit = "") {
    l.add(std::make_unique<P>(ParameterID{id, 1}, name, R(lo, hi, step), def, AudioParameterFloatAttributes().withLabel(unit)));
  };
  auto c = [&](const char* id, const char* name, StringArray names, int def) {
    l.add(std::make_unique<AudioParameterChoice>(ParameterID{id, 1}, name, names, def));
  };
  auto b = [&](const char* id, const char* name, bool def) {
    l.add(std::make_unique<AudioParameterBool>(ParameterID{id, 1}, name, def));
  };

  // step 2
  c(kModMode, "Modulator Mode", {"FREE", "SYNC", "ROOT"}, 1);
  f(kModOctave, "Modulator Octave", -2.0f, 4.0f, 0.01f, -1.0f);
  l.add(std::make_unique<AudioParameterInt>(ParameterID{kModRoot, 1}, "Modulator Root", 0, 127, 28));
  f(kFmIndex, "MOD > CAR", 0.0f, 15.0f, 0.001f, 0.0f);
  f(kXmod, "CAR > MOD", 0.0f, 1.0f, 0.001f, 0.0f);
  f(kTimbre, "Timbre", 0.0f, 5.0f, 0.001f, 0.0f);
  f(kMorph, "Morph", 0.0f, 3.0f, 0.001f, 0.0f);
  c(kSyncMode, "Sync", {"OFF", "HARD", "SOFT"}, 0);
  b(kRing, "Ring", false);
  f(kGlide, "Glide", 0.0f, 200.0f, 1.0f, 0.0f, "ms");
  f(kBendRange, "Bend Range", 0.0f, 24.0f, 1.0f, 2.0f, "st");
  f(kMaster, "Out", 0.0f, 100.0f, 1.0f, 80.0f, "%");
  c(kOversample, "Oversampling", {"1x", "2x", "4x", "8x", "16x"}, 2);
  // step 4
  c(kCarrier, "Carrier", {"MORPH", "SSAW", "PLUCK"}, 0);
  b(kRetrig, "Retrig", false);
  f(kSsDetune, "SSAW Detune", 0.0f, 1.0f, 0.01f, 0.3f);
  f(kSsMix, "SSAW Mix", 0.0f, 1.0f, 0.01f, 0.5f);
  f(kKsBright, "String Bright", 0.0f, 100.0f, 1.0f, 50.0f, "%");
  f(kKsDecay, "String Decay", 0.0f, 100.0f, 1.0f, 75.0f, "%");
  f(kKsExcite, "String Excite", 0.0f, 100.0f, 1.0f, 50.0f, "%");
  f(kKsStretch, "String Stretch", 0.0f, 100.0f, 1.0f, 0.0f, "%");
  f(kKsPos, "String Position", 0.0f, 100.0f, 1.0f, 25.0f, "%");
  f(kKsDust, "String Dust", 0.0f, 100.0f, 1.0f, 0.0f, "%");
  f(kPre, "Pre", 0.0f, 100.0f, 1.0f, 0.0f, "%");
  f(kFold, "Fold", 0.0f, 5.0f, 0.01f, 0.0f);
  f(kFoldSymm, "Fold Symm", -100.0f, 100.0f, 1.0f, 0.0f);
  f(kFoldFb, "Fold Feedback", 0.0f, 30.0f, 0.1f, 0.0f, "%");
  f(kFoldFbMs, "Fold FB Delay", 0.01f, 10.0f, 0.01f, 2.9f, "ms");
  f(kDrive, "Drive", 0.0f, 100.0f, 1.0f, 25.0f, "%");
  f(kCutoff, "Cutoff", 0.0f, 100.0f, 0.1f, 100.0f);
  f(kReso, "Resonance", 0.0f, 100.0f, 0.1f, 0.0f, "%");
  c(kFilterMode, "Filter Mode", {"LP4", "LP2", "BP2"}, 0);
  f(kFiltEnvAmt, "Filter Env Amt", -48.0f, 48.0f, 0.5f, 0.0f, "st");
  f(kFiltEnvDec, "Filter Env Decay", 10.0f, 2000.0f, 10.0f, 300.0f, "ms");
  c(kEnvMode, "Env Mode", {"DECAY", "BOUNCE", "ADSR"}, 0);
  f(kEnvTime, "Env Time", 50.0f, 1000.0f, 10.0f, 400.0f, "ms");
  f(kEnvCurve, "Env Curve", -100.0f, 100.0f, 1.0f, 0.0f);
  f(kBounceGrav, "Bounce Gravity", 1.0f, 100.0f, 1.0f, 40.0f, "%");
  f(kBounceCoeff, "Bounce", 0.0f, 98.0f, 1.0f, 70.0f, "%");
  f(kAdsrAttack, "Attack", 2.0f, 4000.0f, 1.0f, 2.0f, "ms");
  f(kAdsrSustain, "Sustain", 0.0f, 100.0f, 1.0f, 60.0f, "%");
  f(kAdsrRelease, "Release", 10.0f, 5000.0f, 10.0f, 400.0f, "ms");
  f(kPitchEnvAmt, "Pitch Env Amt", -24.0f, 24.0f, 0.5f, 0.0f, "st");
  f(kPitchEnvDec, "Pitch Env Decay", 5.0f, 500.0f, 5.0f, 60.0f, "ms");
  f(kVelFm, "Vel > FM", 0.0f, 100.0f, 1.0f, 0.0f, "%");
  f(kVelCut, "Vel > Cutoff", 0.0f, 100.0f, 1.0f, 0.0f, "%");
  f(kKeyCut, "Key > Cutoff", 0.0f, 100.0f, 1.0f, 0.0f, "%");
  f(kLfoPhase, "LFO 2 Phase", 0.0f, 360.0f, 1.0f, 0.0f, "deg");
  static const char* depthNames[14] = {"FM", "Fold", "Fold FB", "Morph", "Timbre", "Cutoff", "Pitch",
                                       "Mod Pitch", "X-Mod", "LFO Rate", "Strike Dec", "Stretch", "Position", "Pitch Env"};
  static const float depthMax[14] = {100, 100, 100, 100, 100, 100, 24, 24, 100, 100, 100, 100, 100, 100};
  for (int i = 0; i < 2; ++i) {
    const String pre = "LFO " + String(i + 1) + " ";
    c(kLfoShape[i], (pre + "Shape").toRawUTF8(), {"SINE", "TRI", "SQR", "SAW UP", "SAW DN", "PINK", "RND", "WOGGLE"}, 0);
    b(kLfoPolar[i], (pre + "Unipolar").toRawUTF8(), false);
    c(kLfoSync[i], (pre + "Rate Mode").toRawUTF8(), {"FREE", "SYNC"}, 1);
    f(kLfoRate[i], (pre + "Rate").toRawUTF8(), 0.0f, 100.0f, 0.1f, i == 0 ? 18.1f : 50.0f);
    c(kLfoDiv[i], (pre + "Division").toRawUTF8(), kDivisionNames, i == 0 ? 7 : 5);
    for (int d = 0; d < 14; ++d)
      f(kLfoDepth[i][d], (pre + "> " + depthNames[d]).toRawUTF8(), 0.0f, depthMax[d], d >= 6 && d <= 7 ? 0.01f : 0.1f, 0.0f);
  }
  // added Dec 2026 (new IDs go at the end)
  f(kVoiceTrim, "Voice Trim", -12.0f, 12.0f, 0.1f, 0.0f, "dB");
  return l;
}

} // namespace le::param
