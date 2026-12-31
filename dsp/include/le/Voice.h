#pragma once
// The Little Elephant voice: everything between MIDI and the output.
//
//   oversampled:  TZFM oscillator → PRE → wavefolder (+feedback) → DC block
//                 → drive → Ripples
//                 × master × amplitude envelope (computed per host sample, ramped across the steps)
//   decimate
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
  double trimDb = 0.0;        // per-voice level trim, set with a SEED voice (−12..+12 dB)
};

class Voice {
public:
  void prepare(double hostRate, int oversampling, uint32_t seed = 1) {
    hostRate_ = hostRate;
    os_ = Decimator::validFactor(oversampling);
    // The string's delay line and the filter are sized for up to 768 kHz inside:
    // 16× at 44.1/48 kHz, 8× at 88.2/96 kHz, 4× at 176.4/192 kHz.
    while (os_ > 1 && hostRate * os_ > kMaxInnerRate) os_ /= 2;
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
    driveSm_.prepare(hostRate, 0.005);
    gainSm_.prepare(hostRate, 0.005);
    duckStep_ = 1.0 / (0.0015 * hostRate);                              // 1.5 ms down, 1.5 ms up
    fadeSamples_ = static_cast<int>(std::ceil(0.002 * hostRate)) - 1;   // the envelope's 2 ms retrigger fade
    reset();
  }
  void reset() {
    osc_.reset(); folder_.reset(); ripples_.reset(); dec_.reset(); lfo_.reset();
    ampEnv_.reset(); filtEnv_.reset(); pitchEnv_.reset();
    gate_ = false; note_ = 40.0; velKeyMul_ = 1.0; fmBoost_ = 0.0;
    snap_ = true; duck_ = 1.0; strikeIn_ = -1; prevGain_ = 0.0;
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
    // If the previous note is still sounding, the envelope first fades it out over
    // 2 ms. Everything that would jump (oscillator phase reset, the string's pluck,
    // the filter and pitch envelopes) waits for the end of that fade, so the jump
    // happens at silence and all of it starts together with the new attack.
    const bool stillSounding = ampEnv_.level() > 1e-4;
    ampEnv_.trigger(env, 0.1 + 0.9 * v);
    strikePitchSemis_ = clamp(p_.pitchEnvSemis + lastLfo_.pitchEnvSemis, -24.0, 24.0);
    if (stillSounding) strikeIn_ = fadeSamples_;
    else { strikeIn_ = -1; strike(); }
  }
  // Legato change of pitch while held (last-note priority handled by the caller).
  void setNote(int note) { note_ = note; }
  void noteOff() { gate_ = false; ampEnv_.release(); }
  bool silent() const { return !ampEnv_.active(); }

  void process(float* out, int n) {
    // Switches (carrier, ring, filter mode) are not flipped under a sounding note:
    // the output dips to silence for 1.5 ms, the switch happens there, and it comes back.
    if (snap_) {
      actCarrier_ = p_.carrier; actRing_ = p_.ring; actMode_ = p_.filterMode;
      driveSm_.snap(p_.drive); gainSm_.snap(outGain()); snap_ = false;
    }
    driveSm_.setTarget(p_.drive);
    gainSm_.setTarget(outGain());

    OscParams op;
    op.fmBoost = fmBoost_; op.sync = p_.sync; op.ring = actRing_;
    op.glideSeconds = p_.glideMs * 0.001;
    op.carrier = actCarrier_; op.ssDetune = p_.ssDetune; op.ssMix = p_.ssMix; op.ks = p_.ks;
    const double carHz = midiToHz(note_ + bend_);
    op.carrierHz = carHz;
    double oct = p_.modOctave;
    if (p_.modMode == ModMode::Sync) oct = std::round(oct);
    op.modHz = (p_.modMode == ModMode::Root) ? midiToHz(p_.modRootNote) : carHz * std::exp2(oct);
    cutoffSm_.setTarget(p_.cutoffHz);
    if (p_.carrier == CarrierMode::Pluck && p_.ks.dust > 0.0 && !osc_.stringActive()) osc_.startDust(carHz);

    float c[Decimator::kMaxFactor];
    const double invOs = 1.0 / os_;
    for (int i = 0; i < n; ++i) {
      if (strikeIn_ >= 0 && strikeIn_-- == 0) { strike(); op.fmBoost = fmBoost_; }
      if (actCarrier_ != p_.carrier || actRing_ != p_.ring || actMode_ != p_.filterMode) {
        duck_ = ampEnv_.active() ? duck_ - duckStep_ : 0.0;
        if (duck_ <= 0.0) {
          duck_ = 0.0;
          actCarrier_ = p_.carrier; actRing_ = p_.ring; actMode_ = p_.filterMode;
          op.carrier = actCarrier_; op.ring = actRing_;
        }
      } else if (duck_ < 1.0) duck_ = std::min(1.0, duck_ + duckStep_);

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
      const double drive = driveSm_.next();
      const double gain = gainSm_.next() * amp * duck_;
      const double foldAdd = (clamp(p_.fold.fold + o.fold, 0.0, 5.0) - p_.fold.fold) / 8.0;
      const double fbAdd   = (clamp(p_.fold.feedback * 100.0 + o.foldFb, 0.0, 30.0) - p_.fold.feedback * 100.0) / 100.0;

      for (int k = 0; k < os_; ++k) {
        const double x = osc_.process();
        const double f = folder_.process(x, p_.fold, foldAdd, fbAdd);
        const double d = driveStage(f, drive);
        // Level (envelope, OUT, the switch dip) is applied here, before the decimator,
        // ramped across the oversampled steps. The decimator delays the audio by about
        // 0.7 ms; applied after it, the envelope ran that much ahead of the sound, so a
        // phase reset timed for the envelope's zero was heard after the level had come back.
        const double g = prevGain_ + (gain - prevGain_) * (k + 1) * invOs;
        c[k] = static_cast<float>(ripples_.process(d, cutoff, p_.resonance, actMode_) * g);
      }
      prevGain_ = gain;
      out[i] = dec_.process(c);
    }
  }

  double latencySamples() const { return dec_.latencySamples() + 2.0 / os_; }
  int oversampling() const { return os_; }

  // Taps for tests
  TzfmOscillator& oscillator() { return osc_; }
  Ripples& filter() { return ripples_; }
  AmpEnvelope& ampEnvelope() { return ampEnv_; }

  static constexpr double kMaxInnerRate = 768000.0 * 1.0001;

private:
  double outGain() const { return p_.master * 0.4 * std::pow(10.0, clamp(p_.trimDb, -12.0, 12.0) / 20.0); }
  void strike() {
    filtEnv_.trigger(p_.filterEnvSemis, p_.filterEnvDecMs);
    pitchEnv_.trigger(strikePitchSemis_, p_.pitchEnvDecMs);
    if (p_.retrig) osc_.retrigger();
    if (p_.carrier == CarrierMode::Pluck) osc_.pluck(midiToHz(note_ + bend_), lastLfo_.ksPos);
  }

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
  Smoother cutoffSm_, driveSm_, gainSm_;
  CarrierMode actCarrier_ = CarrierMode::Morph;
  bool actRing_ = false;
  Ripples::Mode actMode_ = Ripples::Mode::LP4;
  bool snap_ = true;
  double duck_ = 1.0, duckStep_ = 0.0, strikePitchSemis_ = 0.0, prevGain_ = 0.0;
  int fadeSamples_ = 88, strikeIn_ = -1;
  LfoPair lfo_;
  LfoOffsets lastLfo_;
  bool gate_ = false;
  double note_ = 40.0, bend_ = 0.0, velKeyMul_ = 1.0, fmBoost_ = 0.0;
};

} // namespace le
