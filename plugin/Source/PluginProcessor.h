#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <le/Voice.h>
#include <memory>
#include "Parameters.h"

class LittleElephantProcessor : public juce::AudioProcessor {
public:
  LittleElephantProcessor();
  ~LittleElephantProcessor() override = default;

  void prepareToPlay(double sampleRate, int samplesPerBlock) override;
  void releaseResources() override {}
  bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
  void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

  juce::AudioProcessorEditor* createEditor() override;
  bool hasEditor() const override { return true; }

  const juce::String getName() const override { return "The Little Elephant"; }
  bool acceptsMidi() const override { return true; }
  bool producesMidi() const override { return false; }
  bool isMidiEffect() const override { return false; }
  // The longest sound after the last note-off: ADSR RELEASE goes to 5 s and a string rings on.
  double getTailLengthSeconds() const override { return 10.0; }

  int getNumPrograms() override { return 1; }
  int getCurrentProgram() override { return 0; }
  void setCurrentProgram(int) override {}
  const juce::String getProgramName(int) override { return {}; }
  void changeProgramName(int, const juce::String&) override {}

  void getStateInformation(juce::MemoryBlock& destData) override;
  void setStateInformation(const void* data, int sizeInBytes) override;

  juce::AudioProcessorValueTreeState apvts;

  // ── Feeds for the editor (written on the audio thread, read by the UI timer) ──
  static constexpr int kScopeSize = 8192;                 // power of two
  // Copies the most recent `n` output samples (oldest first). Message thread.
  void readScope(float* dest, int n) const;
  float takePeak()        { return peak_.exchange(0.0f); }   // highest |sample| since the last call
  float rms() const       { return rms_.load(); }
  float lfoValue(int i) const { return lfo_[i].load(); }
  float noteHz() const    { return noteHz_.load(); }
  double sampleRate() const { return sampleRate_; }

  // Name shown in the preset box; saved with the plugin state. Message thread.
  void setPresetLabel(const juce::String& label, const juce::String& voice);
  juce::String presetLabel() const { return apvts.state.getProperty("presetLabel", "").toString(); }
  juce::String presetVoice() const { return apvts.state.getProperty("presetVoice", "").toString(); }

private:
  // Mono, last-note priority, legato on release (matches the Electron's MIDI handling).
  struct MonoKeys {
    std::array<int, 128> held{};  // press order stamps (0 = not held)
    int stamp = 0;
    void press(int n)   { held[(size_t) n] = ++stamp; }
    // returns the most recent still-held note, or -1
    int release(int n)  {
      held[(size_t) n] = 0;
      int best = -1, bestStamp = 0;
      for (int i = 0; i < 128; ++i) if (held[(size_t) i] > bestStamp) { bestStamp = held[(size_t) i]; best = i; }
      return best;
    }
    void clear() { held.fill(0); }
  } keys_;

  void renderSegment(float* out, int numSamples);
  void applyOversamplingChoice();
  le::VoiceParams readParams(double bpm);

  std::unique_ptr<le::Voice> voice_;   // ~1 MB (string buffers): heap
  double sampleRate_ = 44100.0;
  int    currentOs_ = -1;
  std::vector<float> scratch_;
  double bpm_ = 120.0;

  std::array<float, kScopeSize> scope_{};
  std::atomic<int>   scopeWrite_{0};
  std::atomic<float> peak_{0.0f}, rms_{0.0f}, noteHz_{82.41f};
  std::atomic<float> lfo_[2] = {0.0f, 0.0f};
  double rmsState_ = 0.0;

  std::atomic<float>* p(const char* id) { return apvts.getRawParameterValue(id); }

  JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(LittleElephantProcessor)
};
