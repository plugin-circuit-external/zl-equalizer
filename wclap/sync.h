/*
    What the editor (ui.wasm) and the engine (module.wasm) exchange beside parameters and states. Both hold a complete
    PluginProcessor, but the editor's never plays.

        file        both           the user's files in the original's folder: settings (ui.xml), presets, match presets, see
                                   wclap_juce/file_sync.h. To the module when the user changes them, back when a page opens
        ready       module -> UI   empty, when a page opens, after the files
        engine      module -> UI   Engine: the sample rate and what the panels show of the bands and gains, when it changes
        audio       module -> UI   AudioHeader and samples: what the analysers and meters read, while audio runs
        controls    UI -> module   Controls: solo and what else the panels set directly in the engine
        view        UI -> module   parameters_NA_, the values in the state that aren't parameters of the host

    Everything here runs on the main thread.
*/

#pragma once

#include "PluginProcessor.hpp"

#include <wclap_juce/file_sync.h>
#include <wclap_juce/protocol.h>

#include <cstring>

namespace zl_sync
{
enum Frame : uint8_t
{
    kFile = juce::webclap::protocol::firstPluginType,
    kReady,
    kEngine,
    kAudio,
    kControls,
    kView
};

struct Engine
{
    double sampleRate; // 0 before the plugin is activated
    zlp::Controller::DisplayValues values;
};

/** Followed by the samples (float) of every channel that is `sent`. */
struct AudioHeader
{
    static constexpr uint32_t numChannels = 6; // left and right before the bands, after them, and of the sidechain
    static constexpr uint8_t silent = 0xff, sent = 0xfe; // or the number of an earlier channel that is the same

    double sampleRate;
    uint32_t numSamples;
    uint8_t channels[numChannels];
    uint8_t unused[6];
};

struct Controls
{
    double soloGain = 0.0;
    uint32_t soloWholeIndex = 2 * zlp::kBandNum; // none
    uint32_t numSoloGainResets = 0;
    uint32_t matchBypassOn = 0, loudnessMatchOn = 0;

    bool operator== (const Controls&) const = default;
};

/** False if the frame is damaged. */
template <typename T>
bool read (const void* data, size_t size, T& value)
{
    static_assert (std::is_trivially_copyable_v<T>);
    if (size != sizeof (T))
        return false;
    std::memcpy (&value, data, sizeof (T));
    return true;
}

using View = std::vector<float>;

/** 0 to 1, in the order both sides create them. */
inline View getView (PluginProcessor& p)
{
    View view;
    for (const auto* parameter : p.parameters_NA_.processor.getParameters())
        view.push_back (parameter->getValue());
    return view;
}

/** The original's, see state/property.hpp and preset_browser.cpp. */
inline juce::File getUserFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("ZL Audio").getChildFile (JucePlugin_Name);
}
} // namespace zl_sync
