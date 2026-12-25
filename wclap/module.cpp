/*
    ZL Equalizer as module.wasm: the original's processor, wrapped by the kit's plugin.cpp. ZLEQUALIZER_HEADLESS leaves out
    the editor, which is ui.wasm (editor.cpp). sync.h lists what the two exchange beside parameters and states.
*/

#include "sync.h"

#include <wclap_juce/plugin.h>

#include <clap/plugin-features.h>

#include <atomic>

namespace
{
using namespace zl_sync;

/** Runs on the main thread, while the audio thread may be processing. */
struct Page final : wclap_juce::PageExtension
{
    void receive (juce::AudioProcessor& processor, std::uint8_t type, const void* payload, std::size_t size) override
    {
        auto& p = static_cast<PluginProcessor&> (processor);

        if (type == kFile)
        {
            files.receive (payload, size);
        }
        else if (Controls received {}; type == kControls && read (payload, size, received))
        {
            pageControls = received;
            if (pageIsOpen)
                applyControls (p.getController(), received);
        }
        else if (type == kView)
        {
            const auto& parameters = p.parameters_NA_.processor.getParameters();
            View view ((size_t) parameters.size());
            if (size != view.size() * sizeof (float))
                return;
            std::memcpy (view.data(), payload, size);

            for (int i = 0; i < parameters.size(); ++i)
                if (const auto value = view[(size_t) i]; value >= 0.0f && value <= 1.0f && ! juce::exactlyEqual (value, parameters[i]->getValue()))
                {
                    parameters[i]->setValueNotifyingHost (value);
                    pageEditedState = true;
                }
        }
    }

    void opened() override
    {
        files.forget();
        justOpened = true;
        controls.numSoloGainResets = 0; // the page counts from the start
        pageControls = {};
    }

    void update (juce::AudioProcessor& processor, const Sender& send) override
    {
        auto& p = static_cast<PluginProcessor&> (processor);
        auto& controller = p.getController();
        lastUpdate = juce::Time::getMillisecondCounter();

        if (justOpened)
        {
            if (! files.sendChanges ([&] (const auto& frame) { send (kFile, frame.data(), frame.size()); }, 1 << 20))
                return;
            send (kReady, nullptr, 0);
        }

        if (! pageIsOpen.exchange (true))
        {
            controller.setEditorON (true);
            applyControls (controller, pageControls); // the page only sends them when they change
        }

        Engine engine;
        std::memset (&engine, 0, sizeof (engine));
        engine.sampleRate = p.getSampleRate();
        engine.values = controller.getDisplayValues();
        if (std::exchange (justOpened, false) || std::memcmp (&engine, &sentEngine, sizeof (engine)) != 0)
        {
            std::memcpy (&sentEngine, &engine, sizeof (engine));
            send (kEngine, &engine, sizeof (engine));
        }

        sendAudio (controller, send);
    }

    bool needsMainThread (juce::AudioProcessor&) const noexcept override { return pageIsOpen.load (std::memory_order_relaxed); }

    /** The original's editor switches all this off when it closes. Nobody tells the module, but the updates stop. They also
        stop while the host runs no audio, but then nothing runs here either: only time in which this is called counts. */
    void runMainThread (juce::AudioProcessor& processor) override
    {
        const auto now = juce::Time::getMillisecondCounter();
        if (now - std::exchange (lastRun, now) > 200)
            lastUpdate = now;
        if (! pageIsOpen || now - lastUpdate < 1000)
            return;

        pageIsOpen = false;
        auto& controller = static_cast<PluginProcessor&> (processor).getController();
        controller.setEditorON (false);
        Controls off;
        off.numSoloGainResets = controls.numSoloGainResets;
        applyControls (controller, off);
    }

private:
    void applyControls (zlp::Controller& controller, const Controls& now)
    {
        if (now.soloWholeIndex > 2 * zlp::kBandNum || ! std::isfinite (now.soloGain))
            return;

        const auto before = std::exchange (controls, now);
        if (now.numSoloGainResets != before.numSoloGainResets)
            controller.resetSoloGain();
        if (! juce::exactlyEqual (now.soloGain, controller.getSoloGain()))
            controller.setSoloGain (now.soloGain);
        if (now.soloWholeIndex != before.soloWholeIndex)
            controller.setSoloWholeIdx (now.soloWholeIndex);
        if (now.matchBypassOn != before.matchBypassOn)
            controller.setMatchBypassON (now.matchBypassOn != 0);
        if (now.loudnessMatchOn != before.loudnessMatchOn)
            controller.setLoudnessMatchON (now.loudnessMatchOn != 0);
    }

    /** Takes what the engine has put into its FIFO, as the original's analyser thread does. */
    void sendAudio (zlp::Controller& controller, const Sender& send)
    {
        auto& sender = controller.getAnalyzerSender();
        if (! sender.getLock().try_lock())
            return;

        auto& fifo = sender.getAbstractFIFO();
        const auto numSamples = (size_t) fifo.getNumReady();
        const auto range = fifo.prepareToRead ((int) numSamples);

        AudioHeader header {};
        header.sampleRate = sender.getSampleRate();
        header.numSamples = (uint32_t) numSamples;
        size_t numSent = 0;

        for (size_t c = 0; c < header.numChannels && numSamples > 0; ++c)
        {
            auto& samples = channels[c];
            samples.resize (numSamples);
            const auto* source = sender.getSampleFIFOs()[c / 2][c % 2].data();
            std::copy_n (source + range.start_index1, range.block_size1, samples.begin());
            std::copy_n (source + range.start_index2, range.block_size2, samples.begin() + range.block_size1);

            header.channels[c] = AudioHeader::sent;
            if (std::all_of (samples.begin(), samples.end(), [] (float s) { return juce::exactlyEqual (s, 0.0f); }))
                header.channels[c] = AudioHeader::silent;
            for (size_t other = 0; other < c && header.channels[c] == AudioHeader::sent; ++other)
                if (header.channels[other] == AudioHeader::sent && samples == channels[other])
                    header.channels[c] = (uint8_t) other;
            numSent += header.channels[c] == AudioHeader::sent ? 1 : 0;
        }

        fifo.finishRead ((int) numSamples);
        sender.getLock().unlock();
        if (numSamples == 0)
            return;

        frame.resize (sizeof (header) + numSent * numSamples * sizeof (float));
        std::memcpy (frame.data(), &header, sizeof (header));
        auto* destination = frame.data() + sizeof (header);
        for (size_t c = 0; c < header.numChannels; ++c)
            if (header.channels[c] == AudioHeader::sent)
            {
                std::memcpy (destination, channels[c].data(), numSamples * sizeof (float));
                destination += numSamples * sizeof (float);
            }
        send (kAudio, frame.data(), frame.size());
    }

    wclap_juce::FileSync files { getUserFolder() };
    Engine sentEngine {};
    Controls controls, pageControls; // in the engine, and what the page sent last
    std::array<std::vector<float>, AudioHeader::numChannels> channels;
    std::vector<uint8_t> frame;
    std::atomic<bool> pageIsOpen { false };
    uint32_t lastUpdate = 0, lastRun = 0;
    bool justOpened = false;
};
} // namespace

std::unique_ptr<wclap_juce::PageExtension> wclap_juce::createPageExtension() { return std::make_unique<Page>(); }

const wclap_juce::PluginInfo& wclap_juce::getPluginInfo()
{
    static const char* const features[] = { CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, CLAP_PLUGIN_FEATURE_EQUALIZER, nullptr };

    static const PluginInfo info {
        "com.zlaudio.plugins.ZLEqualizer", // the original's bundle id is the same for several plugins
        JucePlugin_Name,
        JucePlugin_Manufacturer,
        "https://github.com/ZL-Audio/ZLEqualizer",
        JucePlugin_VersionString,
        "Equalizer with dynamic bands",
        features,
        "/ui/index.html",
        (std::uint32_t) zlstate::PWindowW::kDefaultV,
        (std::uint32_t) zlstate::PWindowH::kDefaultV
    };

    return info;
}
