// The Little Elephant — host side of the UI bridge.
// Injected by the plugin at the top of <head>, before the panel's own script,
// so window.LE_HOST exists when the panel starts. The panel talks only to
// LE_HOST; this file is the only place that knows about JUCE.
//
// LE_INIT is replaced by the plugin with the current state each time the
// page is served: { values: {id: number}, label: string, voice: string, full: boolean }.
(function () {
  'use strict';
  var INIT = /*LE_INIT*/{ values: {}, label: '', voice: '', full: false }/*END_LE_INIT*/;
  var values = INIT.values || {};
  var changeCbs = [], scopeCbs = [], meterCbs = [], lfoCbs = [], presetCbs = [], screenCbs = [];

  function backend() { return window.__JUCE__ && window.__JUCE__.backend; }
  function send(name, payload) { var b = backend(); if (b) b.emitEvent(name, payload); }
  function each(list, a, b) { for (var i = 0; i < list.length; i++) { try { list[i](a, b); } catch (e) { /* a panel error must not stop the feed */ } } }

  window.LE_HOST = {
    presetLabel: INIT.label || '',
    voice: INIT.voice || '',
    get: function (id) { return values[id]; },
    set: function (id, value) { values[id] = value; send('le_set', { id: id, value: value }); },
    begin: function (id) { send('le_begin', { id: id }); },
    end: function (id) { send('le_end', { id: id }); },
    onChange: function (cb) { changeCbs.push(cb); },
    applyVoice: function (name) { send('le_voice', { name: name }); },
    applyFactory: function (name) { send('le_factory', { name: name }); },
    loadPresetFile: function () { send('le_load', {}); },
    onScope: function (cb) { scopeCbs.push(cb); },
    onMeter: function (cb) { meterCbs.push(cb); },
    onLfo: function (cb) { lfoCbs.push(cb); },
    onPreset: function (cb) { presetCbs.push(cb); },
    // full screen: the plugin grows the window to fill the screen, or puts it back
    fullScreen: !!INIT.full,
    toggleFullScreen: function () { send('le_fullscreen', {}); },
    onScreen: function (cb) { screenCbs.push(cb); }
  };

  var scope = new Float32Array(512);
  function attach() {
    var b = backend();
    if (!b) return false;
    // [[id, value], ...] — values changed by automation, a preset, or snapped by the host
    b.addEventListener('le_changes', function (list) {
      for (var i = 0; i < list.length; i++) { values[list[i][0]] = list[i][1]; each(changeCbs, list[i][0], list[i][1]); }
    });
    // { s: [512 ints, ±1000 = full height], p: peak, r: rms, a: lfo1, b: lfo2 }
    b.addEventListener('le_live', function (m) {
      if (m.s && m.s.length) { for (var i = 0; i < 512 && i < m.s.length; i++) scope[i] = m.s[i] / 1000; each(scopeCbs, scope); }
      each(meterCbs, m.p, m.r);
      each(lfoCbs, m.a, m.b);
    });
    b.addEventListener('le_preset', function (m) {
      window.LE_HOST.presetLabel = m.label; window.LE_HOST.voice = m.voice; each(presetCbs, m.label, m.voice);
    });
    b.addEventListener('le_screen', function (m) { window.LE_HOST.fullScreen = !!m.full; each(screenCbs, !!m.full); });
    send('le_ready', {});
    return true;
  }
  if (!attach()) document.addEventListener('DOMContentLoaded', attach);
})();
