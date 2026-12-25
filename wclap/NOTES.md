# ZL Equalizer

A WCLAP port of [ZL Equalizer](https://github.com/ZL-Audio/ZLEqualizer) by zsliu98 (AGPL-3.0, release 1.4.2, which calls itself
"ZL Equalizer 2" in hosts and has 24 bands). It is not an official build.

Build: `scripts/build-port.sh ../zl-equalizer` in `circuit-forge`. It needs the submodules `nlopt`, `highway` and `zldsp_fft`, not `JUCE`.

## What works

Tried by script in the kit's test page, in Chromium, WebKit and Firefox:

- adding and dragging bands, dynamic bands with learned threshold, the external sidechain, the six filter structures
- the analyser, EQ match with its files, the output panel with loudness match
- presets: saving, groups, importing, loading, also after reopening
- the settings with colours, and the size, also after reopening
- loading a state with the editor open

In Chromium only: solo, the tooltips in Chinese, and editing, loading a state and reopening while the host runs no audio.

The sound of the unchanged original with its own JUCE and of these sources with the kit's JUCE is identical to the bit in 582 renders:
all structures, static and dynamic bands, sidechain connected, silent and missing, mono and stereo. `module.wasm` differs from the
original on ARM by up to 0.0004, because WebAssembly has no fused multiply-add. Against the original built without it, the
difference is at most 0.0000006.

## What doesn't

- The original keeps settings and presets in files for all its instances. Here they are kept as long as the plugin is loaded, and
  beyond that only if the host gives the plugin a folder. A setting changed less than a second before the editor closes may be lost.
- The folder button of the presets imports files, as there is no folder to show. The folder button of the settings does nothing.
- Moving many static bands with steep slopes at once is expensive, as in the original: with 24 bands of 96 dB/oct in zero phase, all
  moved in every block, a block of 128 took 7 ms on an Apple Silicon Mac, more than the 2.7 ms it lasts. One moved band takes 0.4 ms.
- Names of presets show gaps for characters outside of the fonts: these have Latin, Greek and Cyrillic, but of Chinese and Japanese
  only the characters in the tooltips. The names themselves are kept.
- A fit of EQ match takes about three seconds instead of up to one. It is dropped when its panel closes or the bands change in the
  meantime, as by a loaded state. The original ends it, opens the panel again and replaces the bands.
  Starting a fit switches all bands off, as in the original. If it is dropped because its panel closes, they stay off; only the host's
  undo can bring them back.
- While the host runs no audio, the sum curve doesn't follow the gain of dynamic bands: it comes from the audio.
- As in the original, auto gain clips the output at 0 dB.

Not tested: the page in a native host, long sessions, touch.

## What was changed

- `PluginProcessor.cpp`: no editor with `ZLEQUALIZER_HEADLESS`. `module.wasm` plays and has no editor, `ui.wasm` holds a second
  processor that is only edited and shown.
- `controller`, `lufs_matcher.hpp`: the latency is reported in `prepare()` as well, before only after the first block. Access to the
  values that the editor shows and to the controls that it sets, to pass them between the two processors.
- `worker_thread.hpp`, `curve_panel`, `response_panel`: the threads that calculate the curves run from the message loop with
  `ZLEQUALIZER_NO_THREADS`.
- `eq_match_optimizer.hpp`, `match_fft_panel`: the fit of EQ match is divided into steps, so that the page stays responsive.
- `logo_panel.cpp`: the name in place of the logos with `ZLEQUALIZER_TEXT_LOGO`.
- `preset_browser`: importing files with `ZLEQUALIZER_IMPORT_PRESETS`. Presets and groups whose name starts with `~` were written
  outside of the presets' folder.
- `compact_combobox`, `item_tooltip.hpp`: tooltips of menu items without the author's changes to JUCE.

## Licences

- The logos of ZL Audio and of ZL Equalizer aren't covered by the AGPL, says the README. They are left out.
- Inter is under the OFL. Its subset is ASCII only: the translated tooltips use a subset of Noto Sans SC (OFL).
- The README credits Material Symbols (Apache-2.0) without saying for which icons.
- EQ match uses NLopt, which includes Luksan's routines (LGPL-2.1-or-later).
