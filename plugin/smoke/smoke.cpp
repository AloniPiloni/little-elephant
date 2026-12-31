// Headless smoke test of the processor: note on -> sound; note off -> silence;
// state save/restore round-trips; latency reported.
#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "ElectronPreset.h"
#include "BinaryData.h"
#include <cstdio>
// --ui <seconds> [voice]: open the real editor, hold a note, pump audio from a thread.
struct UiRun : juce::Thread {
  LittleElephantProcessor& p; std::atomic<bool> first{true};
  explicit UiRun(LittleElephantProcessor& proc) : juce::Thread("pump"), p(proc) {}
  void run() override {
    juce::AudioBuffer<float> buf(2, 512); juce::MidiBuffer midi;
    while (!threadShouldExit()) {
      if (first.exchange(false)) midi.addEvent(juce::MidiMessage::noteOn(1, 45, (juce::uint8) 110), 0);
      buf.clear(); p.processBlock(buf, midi); midi.clear();
      wait(11);   // ~512 samples at 44.1 kHz
    }
  }
};
static int runUi(double seconds, const juce::String& voice) {
  LittleElephantProcessor p; p.prepareToPlay(44100.0, 512);
  const auto seed = juce::JSON::parse(juce::String::fromUTF8(BinaryData::seedvoices_json, BinaryData::seedvoices_jsonSize));
  le::preset::apply(p.apvts, seed["default"], false);
  if (voice.isNotEmpty() && voice != "PILONI") le::preset::apply(p.apvts, seed["voices"][juce::Identifier(voice)], false);
  if (auto* q = p.apvts.getParameter("env_mode")) q->setValueNotifyingHost(q->convertTo0to1(2.0f));       // hold the note
  if (auto* q = p.apvts.getParameter("adsr_sustain")) q->setValueNotifyingHost(q->convertTo0to1(100.0f));
  p.setPresetLabel(voice.isEmpty() ? "PILONI" : voice, voice.isEmpty() ? "PILONI" : voice);
  std::unique_ptr<juce::AudioProcessorEditor> ed(p.createEditor());
  ed->setOpaque(true); ed->setVisible(true); ed->addToDesktop(juce::ComponentPeer::windowHasTitleBar); ed->setTopLeftPosition(20, 20);
  UiRun pump(p); pump.startThread();
  // Once a second, print what the HOST holds, so a screenshot of the page can be checked against it.
  struct Log : juce::Timer { LittleElephantProcessor& q; int t = 0; explicit Log(LittleElephantProcessor& x) : q(x) {}
    void timerCallback() override { auto v = [&](const char* id) { return q.apvts.getRawParameterValue(id)->load(); };
      if (auto* e = q.getActiveEditor()) std::fprintf(stderr, "t=%02d editor %d x %d\n", t + 1, e->getWidth(), e->getHeight());
      std::fprintf(stderr, "t=%02d host: fm_index=%.2f morph=%.2f cutoff=%.1f reso=%.1f carrier=%.0f filter_mode=%.0f ring=%.0f lfo1_fm=%.1f label=%s\n",
                   ++t, v("fm_index"), v("morph"), v("cutoff"), v("reso"), v("carrier"), v("filter_mode"), v("ring"), v("lfo1_fm"), q.presetLabel().toRawUTF8()); } } log(p);
  log.startTimer(1000);
  // "Automation": at 60 % of the run the host itself changes two parameters; the page must follow.
  juce::Timer::callAfterDelay(static_cast<int>(seconds * 600), [&p] {
    if (auto* q = p.apvts.getParameter("reso")) q->setValueNotifyingHost(q->convertTo0to1(77.0f));
    if (auto* q = p.apvts.getParameter("carrier")) q->setValueNotifyingHost(q->convertTo0to1(2.0f));
    std::fprintf(stderr, "HOST CHANGE: reso -> 77, carrier -> PLUCK\n"); });
  juce::Timer::callAfterDelay(static_cast<int>(seconds * 1000), [] { juce::MessageManager::getInstance()->stopDispatchLoop(); });
  juce::MessageManager::getInstance()->runDispatchLoop();
  pump.stopThread(2000); ed.reset();
  return 0;
}

int main(int argc, char** argv) {
  juce::ScopedJuceInitialiser_GUI init;
  if (argc >= 3 && juce::String(argv[1]) == "--ui") return runUi(juce::String(argv[2]).getDoubleValue(), argc >= 4 ? juce::String(argv[3]) : juce::String());
  LittleElephantProcessor p;
  p.prepareToPlay(44100.0, 256);
  std::printf("latency %d samples\n", p.getLatencySamples());
  auto set = [&](const char* id, float v) { if (auto* q = p.apvts.getParameter(id)) q->setValueNotifyingHost(q->convertTo0to1(v)); };
  // PILONI-ish: saw, 1:2, index 6, timbre 2.6, fold 3.56 fb 20.8 %, BP2 at 60 %, res 50 %, ADSR so the note holds
  set("fm_index", 6.02f); set("timbre", 2.6f); set("morph", 2.0f); set("fold", 3.56f); set("fold_fb", 20.8f);
  set("cutoff", 60.0f); set("reso", 50.1f); set("filter_mode", 2.0f); set("env_mode", 2.0f); set("adsr_sustain", 100.0f);
  set("adsr_release", 50.0f);
  juce::AudioBuffer<float> buf(2, 256);
  juce::MidiBuffer midi;
  auto rms = [&] { double s = 0; for (int i = 0; i < 256; ++i) s += buf.getSample(0, i) * buf.getSample(0, i); return std::sqrt(s / 256); };
  midi.addEvent(juce::MidiMessage::noteOn(1, 40, (juce::uint8) 100), 10);
  double peakOn = 0;
  for (int b = 0; b < 40; ++b) { buf.clear(); p.processBlock(buf, midi); midi.clear(); peakOn = std::max(peakOn, rms()); }
  midi.addEvent(juce::MidiMessage::noteOff(1, 40), 0);
  double last = 0;
  for (int b = 0; b < 40; ++b) { buf.clear(); p.processBlock(buf, midi); midi.clear(); last = rms(); }
  std::printf("rms while held %.4f, rms 230 ms after release %.6f, params %d\n", peakOn, last, p.getParameters().size());
  juce::MemoryBlock state; p.getStateInformation(state);
  LittleElephantProcessor q; q.setStateInformation(state.getData(), (int) state.getSize());
  const float fm = q.apvts.getRawParameterValue("fm_index")->load();
  std::printf("state round-trip fm_index = %.2f\n", fm);
  // SEED voices: overlay ACID, check a few of its values landed; then PILONI restores the default patch
  const auto seed = juce::JSON::parse(juce::String::fromUTF8(BinaryData::seedvoices_json, BinaryData::seedvoices_jsonSize));
  auto val = [&](const char* id) { return q.apvts.getRawParameterValue(id)->load(); };
  le::preset::apply(q.apvts, seed["voices"]["ACID"], false);
  const bool acid = std::fabs(val("morph") - 3.0f) < 1e-3 && std::fabs(val("cutoff") - 32.0f) < 1e-3 && std::fabs(val("reso") - 82.0f) < 1e-3 && val("filter_mode") == 0.0f;
  le::preset::apply(q.apvts, seed["default"], false);
  const bool piloni = std::fabs(val("fm_index") - 6.02f) < 1e-3 && std::fabs(val("fold") - 3.56f) < 1e-3 && val("filter_mode") == 2.0f
                   && val("lfo1_shape") == 7.0f && std::fabs(val("lfo1_fm") - 16.1f) < 1e-3 && val("lfo2_div") == 5.0f;
  // every voice renders finite, non-silent audio
  bool voicesOk = true;
  for (const char* name : {"PILONI", "BELL", "WIND", "VOCAL", "BRASS", "ACID", "DRONE", "PLUCK", "WOOD", "ZAP", "SPIRAL", "SSAW"}) {
    LittleElephantProcessor r; r.prepareToPlay(44100.0, 256);
    le::preset::apply(r.apvts, seed["default"], false);
    const auto v = seed["voices"][juce::Identifier(name)];
    if (v.getDynamicObject()) le::preset::apply(r.apvts, v, false);
    juce::MidiBuffer m; m.addEvent(juce::MidiMessage::noteOn(1, 40, (juce::uint8) 100), 0);
    double e = 0; bool finite = true;
    for (int b2 = 0; b2 < 60; ++b2) { buf.clear(); r.processBlock(buf, m); m.clear();
      for (int i = 0; i < 256; ++i) { const float sx = buf.getSample(0, i); finite = finite && std::isfinite(sx); e += sx * sx; } }
    const double rmsDb = 10 * std::log10(e / (60 * 256) + 1e-20);
    std::printf("  voice %-7s rms %6.1f dB%s\n", name, rmsDb, finite ? "" : "  NOT FINITE");
    voicesOk = voicesOk && finite && rmsDb > -70.0;
  }
  std::printf("voice ACID applied: %s, PILONI restored: %s, all voices sound: %s\n", acid ? "yes" : "NO", piloni ? "yes" : "NO", voicesOk ? "yes" : "NO");
  const bool ok = acid && piloni && voicesOk && peakOn > 0.01 && last < 1e-4 && std::fabs(fm - 6.02f) < 1e-3 && p.getLatencySamples() > 60;
  std::printf("%s\n", ok ? "SMOKE OK" : "SMOKE FAIL");
  return ok ? 0 : 1;
}
