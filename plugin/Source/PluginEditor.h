#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include "PluginProcessor.h"
#include "ElectronPreset.h"
#include "BinaryData.h"

// The editor is the HTML panel (plugin/ui/index.html) in a WebView.
//
// The panel talks to window.LE_HOST, which plugin/ui/bridge.js provides. This
// class is the native end of that bridge:
//
//   page → host   le_set {id,value}   le_begin {id}   le_end {id}
//                 le_voice {name}     le_factory {name}   le_load {}   le_ready {}
//                 le_fullscreen {}    fill the screen / go back to the previous size
//   host → page   le_changes [[id,value],…]   automation, presets, snapped values
//                 le_live {s,p,r,a,b}         scope, peak, rms, LFO 1, LFO 2 (30 Hz)
//                 le_preset {label,voice}     name for the preset box
//                 le_screen {full}            whether the window is filling the screen
//
// Values cross the bridge in real units (choices as their index, bools as 0/1).
// No audio runs in the page.
class LittleElephantEditor : public juce::AudioProcessorEditor, private juce::Timer {
public:
  static constexpr int kWidth = 1200, kHeight = 760;   // the panel's design size; it scales uniformly
  static constexpr int kDefaultWidth = 1440;            // opens at 120 % so the small labels are readable
  static constexpr int kMinWidth = 840, kMaxWidth = 6016; // 70 % up to a 6K display
  static int heightFor(int w) { return juce::roundToInt(w * static_cast<double>(kHeight) / kWidth); }

  explicit LittleElephantEditor(LittleElephantProcessor& p)
    : juce::AudioProcessorEditor(&p), proc_(p),
      web_(juce::WebBrowserComponent::Options{}
             .withNativeIntegrationEnabled()
             .withKeepPageLoadedWhenBrowserIsHidden()
             .withResourceProvider([this](const juce::String& path) { return serve(path); })
             .withEventListener("le_set",     [this](juce::var m) { onSet(m); })
             .withEventListener("le_begin",   [this](juce::var m) { onBegin(m["id"].toString().toStdString()); })
             .withEventListener("le_end",     [this](juce::var m) { onEnd(m["id"].toString().toStdString()); })
             .withEventListener("le_voice",   [this](juce::var m) { applyVoice(m["name"].toString()); })
             .withEventListener("le_factory", [this](juce::var m) { applyFactory(m["name"].toString()); })
             .withEventListener("le_load",    [this](juce::var)   { chooseFile(); })
             .withEventListener("le_fullscreen", [this](juce::var) { toggleFullScreen(); })
             .withEventListener("le_ready",   [this](juce::var)   { pageReady_ = true; })) {
    seed_ = juce::JSON::parse(juce::String::fromUTF8(BinaryData::seedvoices_json, BinaryData::seedvoices_jsonSize));
    factory_ = juce::JSON::parse(juce::String::fromUTF8(BinaryData::factory_json, BinaryData::factory_jsonSize));

    for (auto* param : proc_.getParameters())
      if (auto* r = dynamic_cast<juce::RangedAudioParameter*>(param)) {
        const auto id = r->getParameterID().toStdString();
        params_[id] = r;
        lastSent_[id] = real(r);
      }

    addAndMakeVisible(web_);
    setResizable(true, true);
    getConstrainer()->setFixedAspectRatio(static_cast<double>(kWidth) / kHeight);
    setResizeLimits(kMinWidth, heightFor(kMinWidth), kMaxWidth, heightFor(kMaxWidth));
    // Open at the size the window was left at (saved with the plugin state), else the default.
    const int w = juce::jlimit(kMinWidth, kMaxWidth, static_cast<int>(proc_.apvts.state.getProperty("uiWidth", kDefaultWidth)));
    setSize(w, heightFor(w));
    sizeReady_ = true;
    web_.goToURL(juce::WebBrowserComponent::getResourceProviderRoot());
    startTimerHz(30);
  }

  ~LittleElephantEditor() override {
    stopTimer();
    for (const auto& id : gestures_) if (auto* r = find(id)) r->endChangeGesture();   // never leave a gesture open
  }

  void resized() override {
    web_.setBounds(getLocalBounds());
    if (!sizeReady_) return;
    if (resizingForScreen_) return;                       // our own full-screen resize
    if (full_) { full_ = false; tellScreen(); }           // the user dragged the corner: that is the new normal size
    proc_.apvts.state.setProperty("uiWidth", getWidth(), nullptr);   // only the normal size is remembered
  }
  void paint(juce::Graphics& g) override { g.fillAll(juce::Colour(0xff0b0d10)); }

private:
  using Param = juce::RangedAudioParameter;

  Param* find(const std::string& id) const { auto it = params_.find(id); return it == params_.end() ? nullptr : it->second; }
  static float real(Param* r) { return r->convertFrom0to1(r->getValue()); }

  // ── serving the page ──────────────────────────────────────────────────────
  std::optional<juce::WebBrowserComponent::Resource> serve(const juce::String& path) {
    if (!(path.isEmpty() || path == "/" || path == "/index.html")) return std::nullopt;
    // Current state goes into the bridge script, the bridge script goes at the
    // top of <head>: LE_HOST and every value exist before the panel starts.
    auto* init = new juce::DynamicObject();
    auto* vals = new juce::DynamicObject();
    for (auto& [id, r] : params_) { const float v = real(r); vals->setProperty(juce::Identifier(juce::String(id)), v); lastSent_[id] = v; }
    init->setProperty("values", juce::var(vals));
    init->setProperty("label", proc_.presetLabel());
    init->setProperty("voice", proc_.presetVoice());
    init->setProperty("full", full_);
    const auto json = juce::JSON::toString(juce::var(init), true).replace("<", "\\u003c");   // never close the <script>

    auto bridge = juce::String::fromUTF8(BinaryData::bridge_js, BinaryData::bridge_jsSize);
    const int a = bridge.indexOf("/*LE_INIT*/"), b = bridge.indexOf("/*END_LE_INIT*/");
    if (a >= 0 && b > a) bridge = bridge.substring(0, a) + json + bridge.substring(b + 15);

    // After the charset declaration (it must stay within the first 1024 bytes), before everything else.
    auto html = juce::String::fromUTF8(BinaryData::index_html, BinaryData::index_htmlSize);
    const juce::String charsetTag = "<meta charset=\"utf-8\">", script = "\n<script>\n" + bridge + "\n</script>";
    html = html.contains(charsetTag) ? html.replaceFirstOccurrenceOf(charsetTag, charsetTag + script)
                                     : html.replaceFirstOccurrenceOf("<head>", "<head>" + charsetTag + script);
    pageReady_ = false;
    // A UTF-8 byte-order mark outranks every other way a browser picks the text encoding.
    const auto utf8 = std::string("\xEF\xBB\xBF") + html.toStdString();
    juce::WebBrowserComponent::Resource res;
    res.data.resize(utf8.size());
    std::memcpy(res.data.data(), utf8.data(), utf8.size());
    res.mimeType = "text/html; charset=utf-8";
    return res;
  }

  // ── page → host ───────────────────────────────────────────────────────────
  void onBegin(const std::string& id) {
    if (auto* r = find(id)) if (gestures_.insert(id).second) r->beginChangeGesture();
  }
  void onEnd(const std::string& id) {
    if (auto* r = find(id)) if (gestures_.erase(id) > 0) r->endChangeGesture();
  }
  void onSet(const juce::var& m) {
    const auto id = m["id"].toString().toStdString();
    auto* r = find(id);
    if (r == nullptr || !(m["value"].isDouble() || m["value"].isInt() || m["value"].isInt64() || m["value"].isBool())) return;
    const float asked = static_cast<float>(static_cast<double>(m["value"]));
    // A click on a button or toggle arrives without begin/end: give the host a whole gesture.
    const bool bare = gestures_.count(id) == 0;
    if (bare) r->beginChangeGesture();
    r->setValueNotifyingHost(r->convertTo0to1(asked));
    if (bare) r->endChangeGesture();
    // The page already shows what it asked for. Tell it only if the parameter landed elsewhere (stepped).
    const float got = real(r);
    lastSent_[id] = (std::fabs(got - asked) > 1e-6f) ? asked : got;
  }

  // ── full screen ───────────────────────────────────────────────────────────
  // Grows the panel to the largest size that fits the screen it is on (the panel
  // keeps its shape, so a screen of another shape leaves a margin), and back.
  // In the standalone app the window is also moved to the top of the screen. In a
  // host the window belongs to the host: it is resized, but cannot be moved from here.
  void toggleFullScreen() {
    const double aspect = static_cast<double>(kWidth) / kHeight;
    int w = normalWidth_;
    auto* top = getTopLevelComponent();
    auto* appWindow = dynamic_cast<juce::DocumentWindow*>(top);          // only the standalone app has one
    if (!full_) {
      normalWidth_ = getWidth();
      const auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect(getScreenBounds());
      if (d == nullptr) return;
      const auto area = d->userArea;                                     // without the menu bar and the Dock
      const int chromeW = appWindow ? top->getWidth() - getWidth() : 0;
      const int chromeH = appWindow ? top->getHeight() - getHeight() : kHostTitleBar;
      w = static_cast<int>(std::floor(std::min(static_cast<double>(area.getWidth() - chromeW), (area.getHeight() - chromeH) * aspect)));
    }
    w = juce::jlimit(kMinWidth, kMaxWidth, w);
    full_ = !full_;
    resizingForScreen_ = true;
    setSize(w, heightFor(w));
    resizingForScreen_ = false;
    if (appWindow != nullptr && full_)
      if (const auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect(top->getScreenBounds()))
        top->setTopLeftPosition(d->userArea.getX() + (d->userArea.getWidth() - top->getWidth()) / 2, d->userArea.getY());
    tellScreen();
  }
  void tellScreen() {
    auto* o = new juce::DynamicObject();
    o->setProperty("full", full_);
    web_.emitEventIfBrowserIsVisible("le_screen", juce::var(o));
  }

  // ── presets ───────────────────────────────────────────────────────────────
  // PILONI restores the whole default patch; the other voices overlay their own
  // keys on the current sound, as the Electron's voice buttons do. OUT is kept.
  void applyVoice(const juce::String& name) {
    const auto def = seed_.getProperty("default", {});
    const auto voice = seed_.getProperty("voices", {}).getProperty(juce::Identifier(name), {});
    if (name == "PILONI" || voice.getDynamicObject() == nullptr) le::preset::apply(proc_.apvts, def, false);
    else le::preset::apply(proc_.apvts, voice, false);
    // Each voice carries a level trim that brings it to the Electron's loudness (seed-voices.json "trims").
    le::preset::setParam(proc_.apvts, le::param::kVoiceTrim,
                         static_cast<float>(static_cast<double>(seed_.getProperty("trims", {}).getProperty(juce::Identifier(name), 0.0))));
    announce(name + juce::String::fromUTF8(" \xc2\xb7 Voice"), name);
  }
  void applyFactory(const juce::String& name) {
    if (auto* arr = factory_.getArray())
      for (auto& e : *arr)
        if (e.getProperty("_name", "").toString() == name) {
          le::preset::apply(proc_.apvts, e, true);
          le::preset::setParam(proc_.apvts, le::param::kVoiceTrim, 0.0f);
          announce(name + juce::String::fromUTF8(" \xc2\xb7 Factory"), {});
          return;
        }
  }
  void chooseFile() {
    chooser_ = std::make_unique<juce::FileChooser>("Load a preset saved from the Electron Elephant", juce::File(), "*.json");
    chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
      [this](const juce::FileChooser& fc) {
        const auto f = fc.getResult();
        if (!f.existsAsFile()) return;
        auto v = juce::JSON::parse(f.loadFileAsString());
        // a single preset object, or an array of slots: take the first non-null one
        if (auto* a = v.getArray()) { juce::var first; for (auto& e : *a) if (e.getDynamicObject()) { first = e; break; } v = first; }
        if (v.getDynamicObject() == nullptr) return;
        le::preset::apply(proc_.apvts, v, true);
        le::preset::setParam(proc_.apvts, le::param::kVoiceTrim, 0.0f);
        announce(v.getProperty("_name", f.getFileNameWithoutExtension()).toString(), {});
      });
  }
  void announce(const juce::String& label, const juce::String& voice) {
    proc_.setPresetLabel(label, voice);
    auto* o = new juce::DynamicObject();
    o->setProperty("label", label); o->setProperty("voice", voice);
    web_.emitEventIfBrowserIsVisible("le_preset", juce::var(o));
  }

  // ── host → page, 30 times a second ────────────────────────────────────────
  void timerCallback() override {
    if (!pageReady_) return;

    // Anything that changed without the page asking: automation, presets, state recall.
    juce::Array<juce::var> changes;
    for (auto& [id, r] : params_) {
      if (gestures_.count(id)) continue;                       // the page is dragging this one
      const float v = real(r);
      auto& last = lastSent_[id];
      if (std::fabs(v - last) > 1e-6f) { last = v; juce::Array<juce::var> pair; pair.add(juce::String(id)); pair.add(v); changes.add(juce::var(pair)); }
    }
    if (!changes.isEmpty()) web_.emitEventIfBrowserIsVisible("le_changes", juce::var(changes));

    // Scope: about three cycles of the played note, starting on a rising zero
    // crossing so the picture stands still, scaled to fill the display (the
    // meter shows level; the scope shows shape).
    const double sr = proc_.sampleRate();
    const double hz = juce::jlimit(20.0, 5000.0, static_cast<double>(proc_.noteHz()));
    const int span = juce::jlimit(128, 4096, static_cast<int>(std::lround(3.0 * sr / hz)));
    const int search = juce::jmin(LittleElephantProcessor::kScopeSize - span, static_cast<int>(std::lround(1.5 * sr / hz)) + 8);
    const int total = span + search;
    proc_.readScope(scopeBuf_.data(), total);
    int start = search;                                         // newest window if no crossing is found
    for (int i = search; i >= 1; --i)
      if (scopeBuf_[static_cast<size_t>(i - 1)] < 0.0f && scopeBuf_[static_cast<size_t>(i)] >= 0.0f) { start = i; break; }
    float winPeak = 0.0f;
    for (int i = 0; i < span; ++i) winPeak = std::max(winPeak, std::fabs(scopeBuf_[static_cast<size_t>(start + i)]));
    const float gain = winPeak > 1e-4f ? 1.0f / std::max(winPeak, 0.02f) : 0.0f;
    juce::Array<juce::var> pts;
    pts.ensureStorageAllocated(512);
    for (int k = 0; k < 512; ++k) {
      const double pos = start + k * (span - 1) / 511.0;
      const int i0 = static_cast<int>(pos); const double fr = pos - i0;
      const float a = scopeBuf_[static_cast<size_t>(i0)], b = scopeBuf_[static_cast<size_t>(juce::jmin(total - 1, i0 + 1))];
      pts.add(static_cast<int>(std::lround((a + fr * (b - a)) * gain * 1000.0)));
    }

    // Meter: peak with a 20 dB/s fall so it is readable.
    const float pk = proc_.takePeak();
    meterPeak_ = std::max(pk, meterPeak_ * 0.926f);
    auto* live = new juce::DynamicObject();
    live->setProperty("s", juce::var(pts));
    live->setProperty("p", juce::jlimit(0.0f, 1.0f, meterPeak_));
    live->setProperty("r", juce::jlimit(0.0f, 1.0f, proc_.rms()));
    live->setProperty("a", proc_.lfoValue(0));
    live->setProperty("b", proc_.lfoValue(1));
    web_.emitEventIfBrowserIsVisible("le_live", juce::var(live));
  }

  LittleElephantProcessor& proc_;
  juce::var seed_, factory_;
  std::unordered_map<std::string, Param*> params_;
  std::unordered_map<std::string, float> lastSent_;
  std::unordered_set<std::string> gestures_;
  std::array<float, LittleElephantProcessor::kScopeSize> scopeBuf_{};
  float meterPeak_ = 0.0f;
  bool pageReady_ = false, sizeReady_ = false;
  bool full_ = false, resizingForScreen_ = false;
  int normalWidth_ = kDefaultWidth;
  static constexpr int kHostTitleBar = 56;   // room left for the host's own title bar around the plugin
  std::unique_ptr<juce::FileChooser> chooser_;
  juce::WebBrowserComponent web_;   // last: destroyed first, before anything its callbacks touch
};
