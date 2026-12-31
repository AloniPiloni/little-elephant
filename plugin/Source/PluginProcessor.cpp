#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <le/Common.h>
#include <chrono>

using namespace le::param;

LittleElephantProcessor::LittleElephantProcessor()
  : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
    apvts(*this, nullptr, "STATE", layout()) {
  voice_ = std::make_unique<le::Voice>();
}

bool LittleElephantProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
  const auto& out = layouts.getMainOutputChannelSet();
  return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
}

void LittleElephantProcessor::applyOversamplingChoice() {
  const int choice = static_cast<int>(p(kOversample)->load());
  const int os = 1 << juce::jlimit(0, 4, choice);   // 1x 2x 4x 8x 16x
  if (os != currentOs_) {
    currentOs_ = os;
    const auto seed = static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    voice_->prepare(sampleRate_, os, seed | 1u);
    setLatencySamples(static_cast<int>(std::lround(voice_->latencySamples())));
  }
}

void LittleElephantProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
  sampleRate_ = sampleRate;
  currentOs_ = -1;
  applyOversamplingChoice();
  scratch_.assign(static_cast<size_t>(std::max(samplesPerBlock, 16)), 0.0f);
}

le::VoiceParams LittleElephantProcessor::readParams(double bpm) {
  le::VoiceParams v;
  v.fmIndex = p(kFmIndex)->load(); v.xmod = p(kXmod)->load(); v.timbre = p(kTimbre)->load(); v.morph = p(kMorph)->load();
  v.sync = static_cast<le::SyncMode>(static_cast<int>(p(kSyncMode)->load()));
  v.ring = p(kRing)->load() > 0.5f;
  v.glideMs = p(kGlide)->load();
  v.modMode = static_cast<le::ModMode>(static_cast<int>(p(kModMode)->load()));
  v.modOctave = p(kModOctave)->load();
  v.modRootNote = static_cast<int>(p(kModRoot)->load());
  v.retrig = p(kRetrig)->load() > 0.5f;
  v.carrier = static_cast<le::CarrierMode>(static_cast<int>(p(kCarrier)->load()));
  v.ssDetune = p(kSsDetune)->load(); v.ssMix = p(kSsMix)->load();
  v.ks.bright = p(kKsBright)->load() * 0.01; v.ks.damp = p(kKsDecay)->load() * 0.01; v.ks.excite = p(kKsExcite)->load() * 0.01;
  v.ks.stretch = p(kKsStretch)->load() * 0.01; v.ks.pos = p(kKsPos)->load() * 0.01; v.ks.dust = p(kKsDust)->load() * 0.01;
  v.fold.pre = p(kPre)->load() * 0.01; v.fold.fold = p(kFold)->load(); v.fold.symm = p(kFoldSymm)->load() * 0.01;
  v.fold.feedback = p(kFoldFb)->load() * 0.01; v.fold.delayMs = p(kFoldFbMs)->load();
  v.drive = p(kDrive)->load() * 0.01;
  v.cutoffHz = 20.0 * std::pow(1000.0, p(kCutoff)->load() / 100.0);
  v.resonance = p(kReso)->load() * 0.01;
  v.filterMode = static_cast<le::Ripples::Mode>(static_cast<int>(p(kFilterMode)->load()));
  v.filterEnvSemis = p(kFiltEnvAmt)->load(); v.filterEnvDecMs = p(kFiltEnvDec)->load();
  v.env.mode = static_cast<le::EnvMode>(static_cast<int>(p(kEnvMode)->load()));
  v.env.timeMs = p(kEnvTime)->load(); v.env.curve = p(kEnvCurve)->load() * 0.01;
  v.env.bounceGrav = p(kBounceGrav)->load() * 0.01; v.env.bounceCoeff = p(kBounceCoeff)->load() * 0.01;
  v.env.attackMs = p(kAdsrAttack)->load(); v.env.sustain = p(kAdsrSustain)->load() * 0.01; v.env.releaseMs = p(kAdsrRelease)->load();
  v.pitchEnvSemis = p(kPitchEnvAmt)->load(); v.pitchEnvDecMs = p(kPitchEnvDec)->load();
  v.velFm = p(kVelFm)->load() * 0.01; v.velCut = p(kVelCut)->load() * 0.01; v.keyCut = p(kKeyCut)->load() * 0.01;
  v.master = p(kMaster)->load() * 0.01;
  v.trimDb = p(kVoiceTrim)->load();
  v.lfoPhaseOffset = p(kLfoPhase)->load() / 360.0;
  for (int i = 0; i < 2; ++i) {
    le::LfoSettings& s = i == 0 ? v.lfo1 : v.lfo2;
    s.shape = static_cast<le::LfoShape>(static_cast<int>(p(kLfoShape[i])->load()));
    s.unipolar = p(kLfoPolar[i])->load() > 0.5f;
    if (p(kLfoSync[i])->load() > 0.5f) {
      const int div = juce::jlimit(0, 10, static_cast<int>(p(kLfoDiv[i])->load()));
      s.rateHz = (bpm / 60.0) * kDivisionMult[div];
    } else {
      s.rateHz = 0.02 * std::pow(1000.0, p(kLfoRate[i])->load() / 100.0);
    }
    double* depths[14] = {&s.depthFm, &s.depthFold, &s.depthFoldFb, &s.depthMorph, &s.depthTimbre, &s.depthCutoff, &s.depthPitch,
                          &s.depthModPitch, &s.depthXmod, &s.depthLfoRate, &s.depthStrikeDec, &s.depthKsStretch, &s.depthKsPos, &s.depthPitchEnv};
    for (int d = 0; d < 14; ++d) *depths[d] = p(kLfoDepth[i][d])->load();
  }
  return v;
}

void LittleElephantProcessor::renderSegment(float* out, int n) {
  voice_->process(out, n);
}

void LittleElephantProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) {
  le::ScopedNoDenormals noDenormals;
  applyOversamplingChoice();

  if (auto* ph = getPlayHead()) {
    if (auto pos = ph->getPosition()) if (auto bpm = pos->getBpm()) if (*bpm > 1.0) bpm_ = *bpm;
  }
  voice_->setParams(readParams(bpm_));

  const int numSamples = buffer.getNumSamples();
  if (static_cast<int>(scratch_.size()) < numSamples) scratch_.resize(static_cast<size_t>(numSamples));
  float* out = scratch_.data();
  const float bendRange = p(kBendRange)->load();

  int pos = 0;
  for (const auto meta : midi) {
    const auto msg = meta.getMessage();
    const int at = juce::jlimit(0, numSamples, meta.samplePosition);
    if (at > pos) { renderSegment(out + pos, at - pos); pos = at; }
    if (msg.isNoteOn()) {
      keys_.press(msg.getNoteNumber());
      voice_->noteOn(msg.getNoteNumber(), msg.getVelocity() / 127.0);
      noteHz_.store(static_cast<float>(le::midiToHz(msg.getNoteNumber())));
    } else if (msg.isNoteOff()) {
      const int back = keys_.release(msg.getNoteNumber());
      if (back >= 0) { voice_->setNote(back); noteHz_.store(static_cast<float>(le::midiToHz(back))); }   // legato back to the last held key
      else voice_->noteOff();
    } else if (msg.isAllNotesOff() || msg.isAllSoundOff()) {
      keys_.clear(); voice_->noteOff();
    } else if (msg.isPitchWheel()) {
      voice_->setBend((msg.getPitchWheelValue() - 8192) / 8192.0 * bendRange);
    }
  }
  if (pos < numSamples) renderSegment(out + pos, numSamples - pos);

  for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
    buffer.copyFrom(ch, 0, out, numSamples);

  // Feeds for the editor: scope ring, peak, RMS (300 ms), LFO values. No locks, no allocation.
  int w = scopeWrite_.load(std::memory_order_relaxed);
  float pk = 0.0f;
  const double rmsCoeff = 1.0 - std::exp(-1.0 / (0.3 * sampleRate_));
  for (int i = 0; i < numSamples; ++i) {
    const float x = out[i];
    scope_[static_cast<size_t>(w)] = x; w = (w + 1) & (kScopeSize - 1);
    pk = std::max(pk, std::fabs(x));
    rmsState_ += (static_cast<double>(x) * x - rmsState_) * rmsCoeff;
  }
  scopeWrite_.store(w, std::memory_order_release);
  float prev = peak_.load();
  while (pk > prev && !peak_.compare_exchange_weak(prev, pk)) {}
  rms_.store(static_cast<float>(std::sqrt(std::max(0.0, rmsState_))));
  const auto& lv = voice_->lfos().values();
  lfo_[0].store(static_cast<float>(lv[0])); lfo_[1].store(static_cast<float>(lv[1]));
}

void LittleElephantProcessor::readScope(float* dest, int n) const {
  n = juce::jlimit(0, kScopeSize, n);
  const int w = scopeWrite_.load(std::memory_order_acquire);
  for (int i = 0; i < n; ++i) dest[i] = scope_[static_cast<size_t>((w - n + i) & (kScopeSize - 1))];
}

void LittleElephantProcessor::setPresetLabel(const juce::String& label, const juce::String& voice) {
  apvts.state.setProperty("presetLabel", label, nullptr);
  apvts.state.setProperty("presetVoice", voice, nullptr);
}

juce::AudioProcessorEditor* LittleElephantProcessor::createEditor() {
  return new LittleElephantEditor(*this);
}

void LittleElephantProcessor::getStateInformation(juce::MemoryBlock& destData) {
  if (auto xml = apvts.copyState().createXml()) copyXmlToBinary(*xml, destData);
}

void LittleElephantProcessor::setStateInformation(const void* data, int sizeInBytes) {
  if (auto xml = getXmlFromBinary(data, sizeInBytes))
    if (xml->hasTagName(apvts.state.getType())) apvts.replaceState(juce::ValueTree::fromXml(*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new LittleElephantProcessor(); }
