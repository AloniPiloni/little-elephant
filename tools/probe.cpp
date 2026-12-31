// le_probe — measurement probes for the parity harness. Prints one JSON
// object per line.
//
//   le_probe filter --sr 44100 --os 4 --cutoff 1000 --res 0.5 --mode lp4 --fin 1000 [--amp 0.2]
//       → {"gain_db": …}   gain at fin through drive(0.25)+Ripples, DFT at fin
//   le_probe fold --pre 0 --fold 3.56 --symm 0 --x 0.37
//       → {"y": …}         the static PRE→fold curve value (no feedback)
//   le_probe env --mode decay|bounce|adsr --time 400 --curve 0 ... --sec 2
//       → {"levels": [ … ]} amplitude envelope sampled every 1 ms
//   le_probe voice --sr 44100 --os 4 --note 52 --vel 100 --sec 2 [--release-at 1.5] [--out file.wav]
//             --carrier morph|ssaw|pluck --morph 2 --fm 6 --xmod 0 --timbre 2.6 --sync off|hard|soft --ring 0
//             --mod-mode free|sync|root --mod-oct -1 --mod-root 28 --glide 0
//             --pre 0 --fold 3.56 --symm 0 --fb 20.8 --fb-ms 2.9 --drive 25
//             --cutoff 60 (0..100 knob) --res 50 --filter lp4|lp2|bp2 --fenv 0 --fenv-dec 250
//             --env decay|bounce|adsr --time 260 --curve 0 --grav 40 --coeff 70 --attack 2 --sustain 60 --release 400
//             --penv 0 --penv-dec 60 --vel-fm 0 --vel-cut 0 --key-cut 0 --master 80
//             --detune 0.3 --mix 0.5 --ks-bright 50 --ks-decay 75 --ks-excite 50 --ks-stretch 0 --ks-pos 25 --ks-dust 0
//       → {"rms_db": …, "peak_db": …, "rms_db_1s": …}   whole render / first second

#include <le/Ripples.h>
#include <le/Wavefolder.h>
#include <le/Envelopes.h>
#include <le/Voice.h>
#include <memory>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <map>
#include <vector>
#include <cmath>

int main(int argc, char** argv) {
  if (argc < 2) { std::fprintf(stderr, "usage: le_probe <filter|fold|env> [--k v ...]\n"); return 1; }
  const std::string what = argv[1];
  std::map<std::string, std::string> a;
  for (int i = 2; i + 1 < argc; i += 2) a[argv[i]] = argv[i + 1];
  auto num = [&](const char* k, double d) { auto it = a.find(k); return it == a.end() ? d : std::atof(it->second.c_str()); };
  auto str = [&](const char* k, const char* d) { auto it = a.find(k); return it == a.end() ? std::string(d) : it->second; };

  if (what == "filter") {
    const double sr = num("--sr", 44100), os = num("--os", 4), fs = sr * os;
    const double fc = num("--cutoff", 1000), res = num("--res", 0), fin = num("--fin", 1000), amp = num("--amp", 0.2);
    const double drive = num("--drive", 0.25);
    const std::string m = str("--mode", "lp4");
    const le::Ripples::Mode mode = m == "lp2" ? le::Ripples::Mode::LP2 : m == "bp2" ? le::Ripples::Mode::BP2 : le::Ripples::Mode::LP4;
    le::Ripples f; f.prepare(fs);
    const int n = static_cast<int>(fs * 0.5);
    double re = 0, im = 0; int cnt = 0;
    for (int i = 0; i < n; ++i) {
      const double x = amp * std::sin(le::kTwoPi * fin * i / fs);
      const double y = f.process(drive >= 0 ? le::driveStage(x, drive) : x, fc, res, mode);
      if (i > n / 2) { re += y * std::cos(le::kTwoPi * fin * i / fs); im += y * std::sin(le::kTwoPi * fin * i / fs); ++cnt; }
    }
    std::printf("{\"gain_db\": %.4f}\n", 20.0 * std::log10(2.0 * std::sqrt(re * re + im * im) / cnt / amp));
    return 0;
  }
  if (what == "fold") {
    const double pre = num("--pre", 0), fold = num("--fold", 0), symm = num("--symm", 0), x = num("--x", 0);
    const double u = le::preShape(x, pre) * (fold + 1.0) / 8.0;
    std::printf("{\"y\": %.9f}\n", le::foldShape(u, symm));
    return 0;
  }
  if (what == "env") {
    le::AmpEnvParams p;
    const std::string m = str("--mode", "decay");
    p.mode = m == "bounce" ? le::EnvMode::Bounce : m == "adsr" ? le::EnvMode::Adsr : le::EnvMode::Decay;
    p.timeMs = num("--time", 400); p.curve = num("--curve", 0); p.bounceGrav = num("--grav", 0.4); p.bounceCoeff = num("--coeff", 0.7);
    p.attackMs = num("--attack", 2); p.sustain = num("--sustain", 0.6); p.releaseMs = num("--release", 400);
    const double sr = num("--sr", 44100), sec = num("--sec", 2), relAt = num("--release-at", -1);
    le::AmpEnvelope e; e.prepare(sr); e.trigger(p, 1.0);
    std::printf("{\"levels\": [");
    const int n = static_cast<int>(sec * sr), step = static_cast<int>(sr / 1000);
    for (int i = 0; i < n; ++i) {
      if (relAt >= 0 && i == static_cast<int>(relAt * sr)) e.release();
      const double l = e.next();
      if (i % step == 0) std::printf("%s%.6f", i ? "," : "", l);
    }
    std::printf("]}\n");
    return 0;
  }
  if (what == "voice") {
    const double sr = num("--sr", 44100); const int os = static_cast<int>(num("--os", 4));
    le::VoiceParams v;
    const std::string car = str("--carrier", "morph");
    v.carrier = car == "ssaw" ? le::CarrierMode::SuperSaw : car == "pluck" ? le::CarrierMode::Pluck : le::CarrierMode::Morph;
    v.morph = num("--morph", 2); v.fmIndex = num("--fm", 0); v.xmod = num("--xmod", 0); v.timbre = num("--timbre", 0);
    const std::string sy = str("--sync", "off"); v.sync = sy == "hard" ? le::SyncMode::Hard : sy == "soft" ? le::SyncMode::Soft : le::SyncMode::Off;
    v.ring = num("--ring", 0) > 0.5;
    const std::string mm = str("--mod-mode", "sync"); v.modMode = mm == "free" ? le::ModMode::Free : mm == "root" ? le::ModMode::Root : le::ModMode::Sync;
    v.modOctave = num("--mod-oct", -1); v.modRootNote = static_cast<int>(num("--mod-root", 28)); v.glideMs = num("--glide", 0);
    v.fold.pre = num("--pre", 0) * 0.01; v.fold.fold = num("--fold", 0); v.fold.symm = num("--symm", 0) * 0.01;
    v.fold.feedback = num("--fb", 0) * 0.01; v.fold.delayMs = num("--fb-ms", 2.9); v.drive = num("--drive", 25) * 0.01;
    v.cutoffHz = 20.0 * std::pow(1000.0, num("--cutoff", 100) / 100.0); v.resonance = num("--res", 0) * 0.01;
    const std::string fm = str("--filter", "lp4"); v.filterMode = fm == "lp2" ? le::Ripples::Mode::LP2 : fm == "bp2" ? le::Ripples::Mode::BP2 : le::Ripples::Mode::LP4;
    v.filterEnvSemis = num("--fenv", 0); v.filterEnvDecMs = num("--fenv-dec", 300);
    const std::string em = str("--env", "decay"); v.env.mode = em == "bounce" ? le::EnvMode::Bounce : em == "adsr" ? le::EnvMode::Adsr : le::EnvMode::Decay;
    v.env.timeMs = num("--time", 400); v.env.curve = num("--curve", 0) * 0.01; v.env.bounceGrav = num("--grav", 40) * 0.01; v.env.bounceCoeff = num("--coeff", 70) * 0.01;
    v.env.attackMs = num("--attack", 2); v.env.sustain = num("--sustain", 60) * 0.01; v.env.releaseMs = num("--release", 400);
    v.pitchEnvSemis = num("--penv", 0); v.pitchEnvDecMs = num("--penv-dec", 60);
    v.velFm = num("--vel-fm", 0) * 0.01; v.velCut = num("--vel-cut", 0) * 0.01; v.keyCut = num("--key-cut", 0) * 0.01;
    v.master = num("--master", 80) * 0.01;
    v.ssDetune = num("--detune", 0.3); v.ssMix = num("--mix", 0.5);
    v.ks.bright = num("--ks-bright", 50) * 0.01; v.ks.damp = num("--ks-decay", 75) * 0.01; v.ks.excite = num("--ks-excite", 50) * 0.01;
    v.ks.stretch = num("--ks-stretch", 0) * 0.01; v.ks.pos = num("--ks-pos", 25) * 0.01; v.ks.dust = num("--ks-dust", 0) * 0.01;
    auto voice = std::make_unique<le::Voice>(); voice->prepare(sr, os, 7); voice->setParams(v);
    const int note = static_cast<int>(num("--note", 52)); const double vel = num("--vel", 100) / 127.0;
    const double sec = num("--sec", 2), relAt = num("--release-at", -1);
    const int n = static_cast<int>(sec * sr); std::vector<float> x(static_cast<size_t>(n));
    voice->noteOn(note, vel);
    for (int i = 0; i < n; i += 128) {
      if (relAt >= 0 && i >= static_cast<int>(relAt * sr) && i < static_cast<int>(relAt * sr) + 128) voice->noteOff();
      voice->process(x.data() + i, std::min(128, n - i));
    }
    double e = 0, e1 = 0, pk = 0; const int n1 = std::min(n, static_cast<int>(sr));
    for (int i = 0; i < n; ++i) { e += x[static_cast<size_t>(i)] * x[static_cast<size_t>(i)]; if (i < n1) e1 += x[static_cast<size_t>(i)] * x[static_cast<size_t>(i)]; pk = std::max(pk, (double) std::fabs(x[static_cast<size_t>(i)])); }
    const std::string outPath = str("--out", "");
    if (!outPath.empty()) {
      FILE* f = std::fopen(outPath.c_str(), "wb");
      if (f) { std::fwrite(x.data(), 4, x.size(), f); std::fclose(f); }
    }
    std::printf("{\"rms_db\": %.3f, \"peak_db\": %.3f, \"rms_db_1s\": %.3f}\n",
                20 * std::log10(std::sqrt(e / n) + 1e-12), 20 * std::log10(pk + 1e-12), 20 * std::log10(std::sqrt(e1 / n1) + 1e-12));
    return 0;
  }
  std::fprintf(stderr, "unknown probe %s\n", what.c_str());
  return 1;
}
