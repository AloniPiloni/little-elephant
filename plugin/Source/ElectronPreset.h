#pragma once
// Applies an Electron-Elephant preset (the JSON its getFullState() wrote) to
// the plugin's parameters. Only the keys present in the patch are touched,
// which is how the Electron's voice buttons overlay a voice on the current
// sound. Reverb, delay and the Euclidean sequencer fields are ignored (the
// plugin has no reverb or delay; the generator arrives in step 6). LFO "bpm"
// is ignored too: synced LFOs follow Live's tempo.

#include <juce_audio_processors/juce_audio_processors.h>
#include "Parameters.h"

namespace le::preset {

inline void setParam(juce::AudioProcessorValueTreeState& s, const char* id, float value) {
  if (auto* p = s.getParameter(id)) {
    p->beginChangeGesture();
    p->setValueNotifyingHost(p->convertTo0to1(value));
    p->endChangeGesture();
  }
}

// includeMaster: a full preset sets OUT; a voice button leaves it alone.
inline void apply(juce::AudioProcessorValueTreeState& s, const juce::var& patch, bool includeMaster) {
  using namespace le::param;
  auto* o = patch.getDynamicObject();
  if (o == nullptr) return;
  auto has = [&](const char* k) { return o->hasProperty(k) && !o->getProperty(k).isVoid() && !o->getProperty(k).isUndefined(); };
  auto num = [&](const char* k) { return static_cast<float>(static_cast<double>(o->getProperty(k))); };
  auto str = [&](const char* k) { return o->getProperty(k).toString(); };
  auto direct = [&](const char* key, const char* id) { if (has(key)) setParam(s, id, num(key)); };

  if (has("faderMode")) { const auto m = str("faderMode"); setParam(s, kModMode, m == "smooth" ? 0.0f : m == "root" ? 2.0f : 1.0f); }
  direct("octFader", kModOctave);
  if (has("modRootNote") && has("modRootOct")) setParam(s, kModRoot, (num("modRootOct") + 1.0f) * 12.0f + num("modRootNote"));
  direct("modShape", kTimbre); direct("fmIndex", kFmIndex); direct("xmIndex", kXmod);
  direct("foldSlider", kFold); direct("foldFeedback", kFoldFb); direct("foldSymm", kFoldSymm); direct("foldPre", kPre);
  if (has("syncMode")) { const auto m = str("syncMode"); setParam(s, kSyncMode, m == "hard" ? 1.0f : m == "soft" ? 2.0f : 0.0f); }
  direct("velFmDepth", kVelFm); direct("velCutDepth", kVelCut); direct("keyCutDepth", kKeyCut);
  direct("ksBright", kKsBright); direct("ksExcite", kKsExcite); direct("ksStretch", kKsStretch);
  direct("ksPos", kKsPos); direct("ksDust", kKsDust); direct("ksDamp", kKsDecay);
  direct("strikeDecay", kEnvTime); direct("envCurve", kEnvCurve);
  direct("pitchEnvAmt", kPitchEnvAmt); direct("pitchEnvDecay", kPitchEnvDec);
  if (has("envMode")) { const auto m = str("envMode"); setParam(s, kEnvMode, m == "bounce" ? 1.0f : m == "adsr" ? 2.0f : 0.0f); }
  direct("adsrAttack", kAdsrAttack); direct("adsrSustain", kAdsrSustain); direct("adsrRelease", kAdsrRelease);
  direct("bounceGravity", kBounceGrav); direct("bounceCoeff", kBounceCoeff);
  direct("filterEnvAmt", kFiltEnvAmt); direct("filterEnvDec", kFiltEnvDec);
  direct("filterCutoff", kCutoff); direct("filterReso", kReso);
  if (has("filterMode")) { const auto m = str("filterMode"); setParam(s, kFilterMode, m == "lp2" ? 1.0f : m == "bp2" ? 2.0f : 0.0f); }
  if (includeMaster) direct("masterGain", kMaster);
  if (has("carrierWaveform")) {
    const auto w = str("carrierWaveform");
    if (w == "supersaw") setParam(s, kCarrier, 1.0f);
    else if (w == "pluck") setParam(s, kCarrier, 2.0f);
    else {
      setParam(s, kCarrier, 0.0f);
      // The named shape snaps MORPH; an explicit morphSlider in the same patch wins.
      const float snap = w == "sine" ? 0.0f : w == "triangle" ? 1.0f : w == "square" ? 3.0f : 2.0f;
      setParam(s, kMorph, has("morphSlider") ? num("morphSlider") : snap);
    }
  } else direct("morphSlider", kMorph);
  if (has("ringMod")) setParam(s, kRing, static_cast<bool>(o->getProperty("ringMod")) ? 1.0f : 0.0f);
  direct("detuneSlider", kSsDetune); direct("sawMixSlider", kSsMix);
  direct("glideMs", kGlide); direct("lfoPhaseOffset", kLfoPhase);

  if (has("lfoStates")) {
    if (auto* arr = o->getProperty("lfoStates").getArray()) {
      static const char* shapes[8] = {"sine", "triangle", "square", "sawup", "sawdown", "pink", "randstep", "woggle"};
      static const char* depthKeys[14] = {"depthFm", "depthFold", "depthFoldFb", "depthMorph", "depthTimbre", "depthCutoff", "depthPitch",
                                          "depthModPitch", "depthXmod", "depthLfoRate", "depthStrikeDec", "depthKsStretch", "depthKsPos", "depthPitchEnv"};
      for (int i = 0; i < juce::jmin(2, arr->size()); ++i) {
        auto* l = arr->getReference(i).getDynamicObject();
        if (l == nullptr) continue;
        auto lhas = [&](const char* k) { return l->hasProperty(k); };
        auto lnum = [&](const char* k) { return static_cast<float>(static_cast<double>(l->getProperty(k))); };
        if (lhas("shape")) { const auto sh = l->getProperty("shape").toString(); for (int k = 0; k < 8; ++k) if (sh == shapes[k]) setParam(s, kLfoShape[i], static_cast<float>(k)); }
        if (lhas("polarity")) setParam(s, kLfoPolar[i], l->getProperty("polarity").toString() == "uni" ? 1.0f : 0.0f);
        if (lhas("rateMode")) setParam(s, kLfoSync[i], l->getProperty("rateMode").toString() == "sync" ? 1.0f : 0.0f);
        if (lhas("rateSlider")) setParam(s, kLfoRate[i], lnum("rateSlider"));
        if (lhas("division")) { const int d = kDivisionNames.indexOf(l->getProperty("division").toString()); if (d >= 0) setParam(s, kLfoDiv[i], static_cast<float>(d)); }
        for (int d = 0; d < 14; ++d) if (lhas(depthKeys[d])) setParam(s, kLfoDepth[i][d], lnum(depthKeys[d]));
      }
    }
  }
}

} // namespace le::preset
