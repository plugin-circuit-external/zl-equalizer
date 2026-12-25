/*
    ZL Equalizer's editor as ui.wasm.

    The original editor runs on the original's processor, which never processes audio here. The kit's bridge carries the
    parameters and states. The rest is the glue in this file, see sync.h: the user's files, what the engine measures, and what
    the panels set in the engine directly.

    The original keeps settings and presets in files, which its editor reads when it is constructed. So it is created once the
    module has sent them.

    The exports at the end are called from webclap-ui.js.
*/

#include <emscripten.h>

#include <wclap_juce/editor.h>
#include <wclap_juce/editor_bridge.h>

#include "BinaryData.h"
#include "PluginEditor.hpp"
#include "sync.h"

#include <optional>
#include <span>

EM_JS (void, wclap_js_send, (const void* data, int size), {
    const host = Module["webclapHost"];
    if (host && host.send) host.send (HEAPU8.slice (data, data + size));
});

namespace
{
using namespace zl_sync;

struct App
{
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> juce;
    std::unique_ptr<PluginProcessor> processor;
    std::unique_ptr<juce::webclap::ProcessorBridge> bridge;
    std::unique_ptr<juce::AudioProcessorEditor> editor;

    wclap_juce::FileSync files { getUserFolder() };
    bool filesReceived = false;
    double lastFileCheck = 0.0;

    std::optional<Controls> sentControls;
    uint32_t numSoloGainResets = 0;
    View view; // what the module has

    int lastWidth = 0, lastHeight = 0;
    double pixelRatio = 1.0, startTime = -1.0;
};

App* app = nullptr;

void sendToHost (const void* data, size_t size) { wclap_js_send (data, (int) size); }

void createEditor()
{
    app->editor.reset (app->processor->createEditorIfNeeded()); // reads the file
    app->editor->setTopLeftPosition (0, 0);
    app->lastWidth = app->editor->getWidth();
    app->lastHeight = app->editor->getHeight();
    juce::webclap::setDesktop (app->lastWidth, app->lastHeight, app->pixelRatio);

    app->editor->addToDesktop (0);
    app->editor->setVisible (true);
    app->bridge->sendResize (app->lastWidth, app->lastHeight);
}

void followSize()
{
    const auto width = app->editor->getWidth(), height = app->editor->getHeight();

    if (width != app->lastWidth || height != app->lastHeight)
    {
        app->lastWidth = width;
        app->lastHeight = height;
        app->bridge->sendResize (width, height);
    }
}

//==============================================================================
/** A folder without files isn't sent, so a group of presets that is still empty gets a hidden file. */
void keepEmptyGroups()
{
    for (const auto& group : getUserFolder().getChildFile ("Presets").findChildFiles (juce::File::findDirectories, false))
        if (group.getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 0)
            group.getChildFile (".group").replaceWithText ("empty");
}

void sendFiles (double timeMs)
{
    if (! app->filesReceived || timeMs - app->lastFileCheck < 100.0)
        return;

    app->lastFileCheck = timeMs;
    keepEmptyGroups();
    app->files.sendChanges ([] (const auto& frame) { app->bridge->sendPluginFrame (kFile, frame.data(), frame.size()); }, 4 << 20);
}

void sendControls()
{
    const auto now = app->processor->getController().takeEditorControls();
    app->numSoloGainResets += now.reset_solo_gain ? 1 : 0;

    const Controls controls { now.solo_gain, now.solo_whole_idx, app->numSoloGainResets, now.match_bypass_on, now.loudness_match_on };
    if (app->sentControls != controls)
    {
        app->sentControls = controls;
        app->bridge->sendPluginFrame (kControls, &controls, sizeof (controls));
    }
}

void sendView()
{
    if (auto view = getView (*app->processor); view != app->view)
    {
        app->view = std::move (view);
        app->bridge->sendPluginFrame (kView, app->view.data(), app->view.size() * sizeof (float));
    }
}

//==============================================================================
/** The panels take the sample rate from the processor and the analyser's FIFO. This one holds 0.2 s, more than ever waits here. */
void setSampleRate (double sampleRate)
{
    auto& p = *app->processor;
    if (sampleRate < 1000.0 || sampleRate > 1.0e6 || juce::exactlyEqual (sampleRate, p.getSampleRate()))
        return;

    const auto blockSize = juce::roundToInt (sampleRate * 0.2);
    p.setRateAndBufferSizeDetails (sampleRate, blockSize);
    p.prepareToPlay (sampleRate, blockSize);
}

void receiveAudio (const juce::uint8* payload, size_t size)
{
    AudioHeader header {};
    if (size < sizeof (header))
        return;
    std::memcpy (&header, payload, sizeof (header));

    const auto numSent = (size_t) std::count (std::begin (header.channels), std::end (header.channels), AudioHeader::sent);
    if (header.numSamples > 1000000 || size != sizeof (header) + numSent * header.numSamples * sizeof (float))
        return;

    setSampleRate (header.sampleRate);

    static std::array<std::vector<double>, AudioHeader::numChannels> channels;
    std::array<double*, AudioHeader::numChannels> c {};
    const auto* samples = payload + sizeof (header);
    for (size_t i = 0; i < c.size(); ++i)
    {
        channels[i].assign (header.numSamples, 0.0);
        c[i] = channels[i].data();
        if (header.channels[i] == AudioHeader::sent)
        {
            for (auto& sample : channels[i])
            {
                float value;
                std::memcpy (&value, samples, sizeof (value));
                sample = value;
                samples += sizeof (value);
            }
        }
        else if (header.channels[i] < i)
        {
            channels[i] = channels[header.channels[i]];
            c[i] = channels[i].data();
        }
    }
    app->processor->getController().getAnalyzerSender().process ({ std::span (&c[0], 2), std::span (&c[2], 2), std::span (&c[4], 2) },
                                                                 header.numSamples);
}

void receiveFrame (juce::uint8 type, const juce::uint8* payload, size_t size)
{
    if (type == kFile)
    {
        app->files.receive (payload, size);
    }
    else if (type == kReady)
    {
        // It may come late, when the host starts the module
        if (! std::exchange (app->filesReceived, true) && app->editor != nullptr)
        {
            app->processor->editorBeingDeleted (app->editor.get()); // as a plugin wrapper does
            app->editor.reset();
            createEditor();
        }
    }
    else if (type == kAudio)
    {
        receiveAudio (payload, size);
    }
    else if (Engine engine {}; type == kEngine && read (payload, size, engine))
    {
        setSampleRate (engine.sampleRate);
        app->processor->getController().setDisplayValues (engine.values);
    }
}
} // namespace

extern "C"
{
EMSCRIPTEN_KEEPALIVE void wclap_ui_set_screen (int width, int height)
{
    juce::webclap::setScreenSize (width, height);
}

EMSCRIPTEN_KEEPALIVE int wclap_ui_init (double pixelRatio)
{
    if (app != nullptr)
        return 1;

    app = new App();
    app->pixelRatio = pixelRatio;

    // The original's font has only ASCII. The operating system adds the rest there, and Noto Sans here
    juce::webclap::registerFont (BinaryData::InterSubsetMedium_ttf, (size_t) BinaryData::InterSubsetMedium_ttfSize, true);
    juce::webclap::registerFont (BinaryData::NotoSansSCMediumSubset_otf, (size_t) BinaryData::NotoSansSCMediumSubset_otfSize, false);
    juce::webclap::setDesktop (16, 16, pixelRatio);

    app->juce = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    app->processor = std::make_unique<PluginProcessor>();
    app->bridge = std::make_unique<juce::webclap::ProcessorBridge> (*app->processor, sendToHost);
    app->bridge->onPluginFrame = receiveFrame;
    app->bridge->onRemoteState = [] { app->view = getView (*app->processor); };
    app->view = getView (*app->processor);
    app->bridge->sendHello();
    return 1;
}

/** Returns the number of dirty rectangles to copy to the canvas. */
EMSCRIPTEN_KEEPALIVE int wclap_ui_frame (double timeMs)
{
    if (app == nullptr)
        return 0;

    if (app->startTime < 0)
        app->startTime = timeMs;

    // Without an answer from the module after a second, it shows the defaults
    if (app->editor == nullptr
        && ((app->filesReceived && app->bridge->getSnapshotsReceived() > 0) || timeMs - app->startTime > 1000.0))
        createEditor();

    const auto changed = juce::webclap::tick (timeMs);

    if (app->editor != nullptr)
    {
        followSize();
        sendFiles (timeMs);
        sendControls();
        sendView();
    }

    app->bridge->flush();

    return changed ? (int) juce::webclap::getDirtyRects().size() : 0;
}

EMSCRIPTEN_KEEPALIVE void wclap_ui_set_desktop (int width, int height, double pixelRatio)
{
    if (app != nullptr)
        app->pixelRatio = pixelRatio;

    juce::webclap::setDesktop (width, height, pixelRatio);
}

EMSCRIPTEN_KEEPALIVE const uint8_t* wclap_ui_framebuffer() { return juce::webclap::getFramebuffer(); }
EMSCRIPTEN_KEEPALIVE int wclap_ui_framebuffer_width()      { return juce::webclap::getFramebufferWidth(); }
EMSCRIPTEN_KEEPALIVE int wclap_ui_framebuffer_height()     { return juce::webclap::getFramebufferHeight(); }

/** x, y, width, height per rectangle, physical pixels. */
EMSCRIPTEN_KEEPALIVE const int* wclap_ui_dirty_rects()
{
    return reinterpret_cast<const int*> (juce::webclap::getDirtyRects().data());
}

EMSCRIPTEN_KEEPALIVE void wclap_ui_mouse (int type, float x, float y, int buttons, int modifiers)
{
    juce::webclap::mouse ((juce::webclap::MouseEventType) type, x, y, buttons, modifiers);
}

EMSCRIPTEN_KEEPALIVE int wclap_ui_wheel (float x, float y, float deltaX, float deltaY, int isSmooth, int modifiers)
{
    return juce::webclap::wheel (x, y, deltaX, deltaY, isSmooth != 0, modifiers) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int wclap_ui_key (int isDown, int keyCode, int textCharacter, int modifiers)
{
    return juce::webclap::key (isDown != 0, keyCode, (juce::juce_wchar) textCharacter, modifiers) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE void wclap_ui_focus (int hasFocus) { juce::webclap::focus (hasFocus != 0); }

EMSCRIPTEN_KEEPALIVE void wclap_ui_clipboard (const char* utf8)
{
    juce::webclap::setClipboardText (juce::String::fromUTF8 (utf8));
}

/** A protocol frame from the DSP side (relayed by the host). */
EMSCRIPTEN_KEEPALIVE void wclap_ui_receive (const uint8_t* data, int size)
{
    if (app != nullptr)
        app->bridge->receive (data, (size_t) size);
}

/** Parameter list as JSON, for test hosts that have no DSP module to ask. Not part of the protocol. */
EMSCRIPTEN_KEEPALIVE const char* wclap_ui_describe()
{
    static std::string json;

    if (app == nullptr)
        return "[]";

    juce::Array<juce::var> list;

    for (auto* parameter : app->processor->getParameters())
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("id", (juce::int64) juce::webclap::ProcessorBridge::clapIdFor (*parameter));
        object->setProperty ("name", parameter->getName (64));
        object->setProperty ("value", parameter->getValue());
        object->setProperty ("text", parameter->getCurrentValueAsText());
        list.add (juce::var (object));
    }

    json = juce::JSON::toString (juce::var (list), true).toStdString();
    return json.c_str();
}

/** Display text for a normalised value, for the same test hosts. */
EMSCRIPTEN_KEEPALIVE const char* wclap_ui_value_text (uint32_t clapId, double value)
{
    static std::string text;

    if (app == nullptr)
        return "";

    if (auto* parameter = app->bridge->findParameter (clapId))
        text = parameter->getText ((float) value, 32).toStdString();
    else
        text.clear();

    return text.c_str();
}
}
