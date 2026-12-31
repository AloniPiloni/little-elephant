#pragma once
// The Little Elephant voice: everything between MIDI and the output.
//
//   oversampled:  TZFM oscillator → PRE → wavefolder (+feedback) → DC block
//                 → drive → Ripples
//   decimate
//   host rate:    × master × amplitude envelope
//
// Modulation that the Electron applied per strike (velocity → FM index,
// velocity/key → cutoff) is applied per strike here too; the three
// envelopes run per host sample. LFOs arrive in step 4d as per-sample
// offsets into the same slots.

#include "TzfmOscillator.h"
#include "Wavefolder.h"
#include "Ripples.h"
#include "Envelopes.h"
#include "Oversampler.h"
#include "Lfo.h"

namespace le {

enum class ModMode : int { Free = 0, Sync = 1, Root = 2 };

struct VoiceParams {
  // Oscillator
  double fmIndex = 0.0, xmod = 0.0, timbre = 0.0, morph = 0.0;
  SyncMode sync = SyncMode::Off;
  bool ring = false;
  double glideMs = 0.0;
  ModMode modMode = ModMode::Sync;
  double modOctave = -1.0;    // FREE: continuous, SYNC: rounded
  int modRootNote = 28;       // ROOT mode: MIDI note
  bool retrig = false;
  CarrierMode carrier = CarrierMode::Morph;
  double ssDetune = 0.3, ssMix = 0.5;
  KsParams ks;
  // LFOs
  LfoSettings lfo1, lfo2;
  double lfoPhaseOffset = 0.0;   // 0..1 (knob 0..360°)
  // Folder
  Wavefolder::Params fold;
  // Filter
  double drive = 0.25;        // 0..1
  double cutoffHz = 20000.0;  // 20..20000 (knob, before envelope/velocity)
  double resonance = 0.0;     // 0..1
  Ripples::Mode filterMode = Ripples::Mode::LP4;
  double filterEnvSemis = 0.0, filterEnvDecMs = 300.0;
  // Amplitude envelope
  AmpEnvParams env;
  // Pitch envelope
  double pitchEnvSemis = 0.0, pitchEnvDecMs = 60.0;
  // Velocity / key follow
  double velFm = 0.0, velCut = 0.0, keyCut = 0.0;
  // Output
  double master = 0.8;        // 0..1 (knob %/100); ×0.4 inside, as the Electron
};

class Voice {
public:
  void prepare(double hostRate, int oversampling, uint32_t seed = 1) {
    hostRate_ = hostRate;
    os_ = (oversampling == 4) ? 4 : (oversampling == 2 ? 2 : 1);
    const double osr = hostRate * os_;
    osc_.prepare(osr, seed);
    lfo_.prepare(hostRate, seed * 31u + 5u);
    folder_.prepare(osr);
    ripples_.prepare(osr);
    dec_.prepare(os_);
    ampEnv_.prepare(hostRate);
    filtEnv_.prepare(hostRate);
    pitchEnv_.prepare(hostRate);
    cutoffSm_.prepare(hostRate, 0.005);
    cutoffSm_.snap(20000.0);
    reset();
  }
  void reset() {
    osc_.reset(); folder_.reset(); ripples_.reset(); dec_.reset(); lfo_.reset();
    ampEnv_.reset(); filtEnv_.reset(); pitchEnv_.reset();
    gate_ = false; note_ = 40.0; velKeyMul_ = 1.0; fmBoost_ = 0.0;
  }

  void setParams(const VoiceParams& p) { p_ = p; lfo_.setSettings(p.lfo1, p.lfo2, p.lfoPhaseOffset); }
  void setBend(double semis) { bend_ = semis; }
  LfoPair& lfos() { return lfo_; }

  // Every MIDI note-on is a strike (the Electron retriggers on each key).
  void noteOn(int note, double velocity01) {
    note_ = note; gate_ = true;
    const double v = clamp(velocity01, 0.0, 1.0);
    fmBoost_ = p_.fmIndex * p_.velFm * (v - 1.0);
    const double velMul = std::exp2(3.0 * p_.velCut * v);
    const double keyMul = std::exp2((note - 60) * p_.keyCut / 12.0);
    velKeyMul_ = velMul * keyMul;
    // LFO offsets that the Electron sampled at strike time
    AmpEnvParams env = p_.env;
    env.timeMs = clamp(env.timeMs + lastLfo_.strikeDecMs, 50.0, 1000.0);
    ampEnv_.trigger(env, 0.1 + 0.9 * v);
    filtEnv_.trigger(p_.filterEnvSemis, p_.filterEnvDecMs);
    pitchEnv_.trigger(clamp(p_.pitchEnvSemis + lastLfo_.pitchEnvSemis, -24.0, 24.0), p_.pitchEnvDecMs);
    if (p_.retrig) osc_.retrigger();
    if (p_.carrier == CarrierMode::Pluck) osc_.pluck(midiToHz(note_ + bend_), lastLfo_.ksPos);
  }
  // Legato change of pitch while held (last-note priority handled by the caller).
  void setNote(int note) { note_ = note; }
  void noteOff() { gate_ = false; ampEnv_.release(); }
  bool silent() const { return !ampEnv_.active(); }

  void process(float* out, int n) {
    OscParams op;
    op.fmBoost = fmBoost_; op.sync = p_.sync; op.ring = p_.ring;
    op.glideSeconds = p_.glideMs * 0.001;
    op.carrier = p_.carrier; op.ssDetune = p_.ssDetune; op.ssMix = p_.ssMix; op.ks = p_.ks;
    const double carHz = midiToHz(note_ + bend_);
    op.carrierHz = carHz;
    double oct = p_.modOctave;
    if (p_.modMode == ModMode::Sync) oct = std::round(oct);
    op.modHz = (p_.modMode == ModMode::Root) ? midiToHz(p_.modRootNote) : carHz * std::exp2(oct);
    cutoffSm_.setTarget(p_.cutoffHz);
    if (p_.carrier == CarrierMode::Pluck && p_.ks.dust > 0.0 && !osc_.stringActive()) osc_.startDust(carHz);

    const double master = p_.master * 0.4;
    float c[4];
    for (int i = 0; i < n; ++i) {
      // ── Host-rate modulation: LFOs and envelopes ──
      const LfoOffsets o = lfo_.next();
      lastLfo_ = o;
      op.fmIndex = clamp(p_.fmIndex + o.fm, 0.0, 15.0);
      op.xmod    = clamp(p_.xmod + o.xmod, 0.0, 1.0);
      op.timbre  = clamp(p_.timbre + o.timbre, 0.0, 5.0);
      op.morph   = clamp(p_.morph + o.morph, 0.0, 3.0);
      osc_.setParams(op);
      osc_.setKsStretchOffset(o.ksStretch);

      const double penv = pitchEnv_.next();
      OscOffsets off;
      off.carSemis = penv + o.pitchSemis;
      double modSemis = (p_.modMode == ModMode::Root) ? 0.0 : penv;
      if (p_.modMode != ModMode::Root && o.modOct != 0.0) {
        const double raw = clamp(p_.modOctave + o.modOct, -2.0, 4.0);
        const double val = (p_.modMode == ModMode::Sync) ? std::round(raw) : raw;
        modSemis += 12.0 * (val - oct);
      }
      off.modSemis = modSemis;
      osc_.setOffsets(off);

      const double cutMul = o.cutoffSemis != 0.0 ? std::exp2(o.cutoffSemis / 12.0) : 1.0;
      const double cutoff = clamp(cutoffSm_.next() * filtEnv_.next() * velKeyMul_ * cutMul, 20.0, 20000.0);
      const double amp = ampEnv_.next();
      const double foldAdd = (clamp(p_.fold.fold + o.fold, 0.0, 5.0) - p_.fold.fold) / 8.0;
      const double fbAdd   = (clamp(p_.fold.feedback * 100.0 + o.foldFb, 0.0, 30.0) - p_.fold.feedback * 100.0) / 100.0;

      for (int k = 0; k < os_; ++k) {
        const double x = osc_.process();
        const double f = folder_.process(x, p_.fold, foldAdd, fbAdd);
        const double d = driveStage(f, p_.drive);
        c[k] = static_cast<float>(ripples_.process(d, cutoff, p_.resonance, p_.filterMode));
      }
      out[i] = dec_.process(c) * static_cast<float>(master * amp);
    }
  }

  double latencySamples() const { return dec_.latencySamples() + 2.0 / os_; }
  int oversampling() const { return os_; }

  // Taps for tests
  TzfmOscillator& oscillator() { return osc_; }
  Ripples& filter() { return ripples_; }
  AmpEnvelope& ampEnvelope() { return ampEnv_; }

private:
  double hostRate_ = 44100.0;
  int os_ = 4;
  VoiceParams p_;
  TzfmOscillator osc_;
  Wavefolder folder_;
  Ripples ripples_;
  Decimator dec_;
  AmpEnvelope ampEnv_;
  FilterEnvelope filtEnv_;
  PitchEnvelope pitchEnv_;
  Smoother cutoffSm_;
  LfoPair lfo_;
  LfoOffsets lastLfo_;
  bool gate_ = false;
  double note_ = 40.0, bend_ = 0.0, velKeyMul_ = 1.0, fmBoost_ = 0.0;
};

} // namespace le
