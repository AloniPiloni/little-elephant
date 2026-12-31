// le_render — offline render of the oscillator to a 32-bit float WAV, so a
// setting can be dropped into Live and looked at on Pro-Q, or compared
// against the Electron Elephant.
//
//   le_render --out osc.wav [--sr 44100] [--os 4] [--sec 4]
//             [--car 82.41] [--mod 41.2] [--index 6] [--xmod 0]
//             [--timbre 2.6] [--morph 2] [--sync off|hard|soft] [--ring 0|1]
//             [--gain 0.5] [--mod-out mod.wav]
//             [--glide-step-at <sec> --glide-to <hz> --glide-ms <ms>]   (GLIDE step test)
//             [--carrier morph|ssaw|pluck] [--detune 0.3] [--mix 0.5] [--ss-phases a,b,c,d,e,f,g]
//             [--ks-bright 0.5] [--ks-damp 0.75] [--ks-excite 0.5] [--ks-stretch 0] [--ks-pos 0.25] [--ks-dust 0]

#include <le/TzfmEngine.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>
#include <cstdint>
#include <memory>
#include <array>

static void writeWav(const char* path, const std::vector<float>& x, int sr) {
  FILE* f = std::fopen(path, "wb");
  if (!f) { std::perror(path); std::exit(1); }
  auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
  auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
  const uint32_t dataBytes = static_cast<uint32_t>(x.size() * 4);
  std::fwrite("RIFF", 1, 4, f); u32(36 + dataBytes); std::fwrite("WAVE", 1, 4, f);
  std::fwrite("fmt ", 1, 4, f); u32(16); u16(3); u16(1); u32(sr); u32(sr * 4); u16(4); u16(32);
  std::fwrite("data", 1, 4, f); u32(dataBytes);
  std::fwrite(x.data(), 4, x.size(), f);
  std::fclose(f);
}

int main(int argc, char** argv) {
  std::string out = "osc.wav", sync = "off", modOutPath, ssPhases;
  double stepAt = -1.0, stepTo = 880.0, glideMs = 0.0;
  int sr = 44100, os = 4, ring = 0; double sec = 4.0, gain = 0.5;
  le::OscParams p; p.carrierHz = 82.41; p.modHz = 41.2; p.fmIndex = 6.0; p.timbre = 2.6; p.morph = 2.0;
  for (int i = 1; i + 1 < argc; i += 2) {
    const std::string k = argv[i]; const char* v = argv[i + 1];
    if      (k == "--out")    out = v;
    else if (k == "--sr")     sr = std::atoi(v);
    else if (k == "--os")     os = std::atoi(v);
    else if (k == "--sec")    sec = std::atof(v);
    else if (k == "--car")    p.carrierHz = std::atof(v);
    else if (k == "--mod")    p.modHz = std::atof(v);
    else if (k == "--index")  p.fmIndex = std::atof(v);
    else if (k == "--xmod")   p.xmod = std::atof(v);
    else if (k == "--timbre") p.timbre = std::atof(v);
    else if (k == "--morph")  p.morph = std::atof(v);
    else if (k == "--sync")   sync = v;
    else if (k == "--ring")   ring = std::atoi(v);
    else if (k == "--gain")   gain = std::atof(v);
    else if (k == "--mod-out") modOutPath = v;
    else if (k == "--glide-step-at") stepAt = std::atof(v);
    else if (k == "--glide-to") stepTo = std::atof(v);
    else if (k == "--glide-ms") glideMs = std::atof(v);
    else if (k == "--carrier") p.carrier = std::string(v) == "ssaw" ? le::CarrierMode::SuperSaw : std::string(v) == "pluck" ? le::CarrierMode::Pluck : le::CarrierMode::Morph;
    else if (k == "--detune") p.ssDetune = std::atof(v);
    else if (k == "--ss-phases") ssPhases = v;
    else if (k == "--mix") p.ssMix = std::atof(v);
    else if (k == "--ks-bright") p.ks.bright = std::atof(v);
    else if (k == "--ks-damp") p.ks.damp = std::atof(v);
    else if (k == "--ks-excite") p.ks.excite = std::atof(v);
    else if (k == "--ks-stretch") p.ks.stretch = std::atof(v);
    else if (k == "--ks-pos") p.ks.pos = std::atof(v);
    else if (k == "--ks-dust") p.ks.dust = std::atof(v);
    else { std::fprintf(stderr, "unknown option %s\n", k.c_str()); return 1; }
  }
  p.sync = sync == "hard" ? le::SyncMode::Hard : sync == "soft" ? le::SyncMode::Soft : le::SyncMode::Off;
  p.ring = ring != 0;
  p.glideSeconds = glideMs * 0.001;

  le::ScopedNoDenormals nd;
  auto eng = std::make_unique<le::TzfmEngine>();   // the string buffers make it ~1 MB
  le::TzfmEngine& e = *eng;
  e.prepare(sr, os); e.setParams(p);
  if (p.carrier == le::CarrierMode::Pluck) e.oscillator().pluck(p.carrierHz);
  if (!ssPhases.empty()) {   // seven comma-separated start phases, for parity runs
    std::array<double, 7> ph{}; size_t pos = 0;
    for (int j = 0; j < 7 && pos < ssPhases.size(); ++j) { ph[static_cast<size_t>(j)] = std::atof(ssPhases.c_str() + pos); pos = ssPhases.find(',', pos); if (pos == std::string::npos) break; ++pos; }
    e.oscillator().superSaw().setPhases(ph);
  }
  std::vector<float> x(static_cast<size_t>(sec * sr)), m(x.size());
  for (size_t i = 0; i < x.size(); i += 128) {
    if (stepAt >= 0.0 && static_cast<double>(i) / sr >= stepAt) p.carrierHz = stepTo;
    e.setParams(p);
    e.process(x.data() + i, m.data() + i, static_cast<int>(std::min<size_t>(128, x.size() - i)));
  }
  for (float& v : x) v *= static_cast<float>(gain);
  writeWav(out.c_str(), x, sr);
  if (!modOutPath.empty()) writeWav(modOutPath.c_str(), m, sr);
  std::printf("wrote %s: %d Hz, %dx oversampled, %.1f s, latency %.2f samples\n",
              out.c_str(), sr, e.oversampling(), sec, e.latencySamples());
  return 0;
}
