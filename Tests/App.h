#pragma once
#include "UI/MainComponent.h"
#include <catch2/catch_test_macros.hpp>

namespace juce::detail { bool dispatchNextMessageOnSystemQueue (bool returnIfNoPendingMessages); }

namespace son
{
/** The real window contents without an audio device. The test pumps the engine itself. */
struct App
{
    juce::ScopedJuceInitialiser_GUI gui;
    juce::File dir = juce::File::createTempFile ("son-ui");
    Look look;
    std::unique_ptr<Session> session;
    std::unique_ptr<MainComponent> main;
    App()
    {
        dir.createDirectory();
        juce::LookAndFeel::setDefaultLookAndFeel (&look);
        Session::Options options { false, dir.getChildFile ("settings.xml") };
        options.recordings = dir.getChildFile ("Recordings");
        session = std::make_unique<Session> (options);
        main = std::make_unique<MainComponent> (*session);
        main->setVisible (true);
        for (Panel* p : std::initializer_list<Panel*> { &main->rack, &main->mixer }) main->workspace.show (*p, true);   // a start opens only the playlist
    }
    ~App()
    {
        main.reset();
        session.reset();
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        dir.deleteRecursively();
    }
    float pump (int blocks)
    {
        std::array<float, 128> l {}, r {};
        float* out[] { l.data(), r.data() };
        float peak = 0;
        for (int i = 0; i < blocks; ++i) { session->engine.process (out, 2, 128); for (float v : l) peak = std::max (peak, std::abs (v)); }
        return peak;
    }
    bool key (int code, int mods = 0) { return main->keyPressed (juce::KeyPress (code, juce::ModifierKeys (mods), 0)); }
    /** Presses, drags and releases on whatever is at a position in the window. */
    void drag (juce::Point<int> from, juce::Point<int> to, int button = juce::ModifierKeys::leftButtonModifier, int clicks = 1)
    {
        auto* target = main->getComponentAt (from);
        REQUIRE (target != nullptr);
        const auto source = juce::Desktop::getInstance().getMainMouseSource();
        const auto now = juce::Time::getCurrentTime();
        const auto event = [&] (juce::Point<int> p, bool moved)
        {
            return juce::MouseEvent (source, target->getLocalPoint (main.get(), p).toFloat(), juce::ModifierKeys (button), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                     target, target, now, target->getLocalPoint (main.get(), from).toFloat(), now, clicks, moved);
        };
        target->mouseDown (event (from, false));
        if (clicks == 2) (dynamic_cast<juce::Button*> (target) != nullptr ? target->getParentComponent() : target)->mouseDoubleClick (event (from, false));   // a button's parent listens
        for (int i = 1; i <= 12 && from != to; ++i) target->mouseDrag (event (from + (to - from) * i / 12, true));
        target->mouseUp (event (to, from != to));
    }
    const ChannelPart& part (std::size_t channel) const { return session->project().findPattern (session->pattern())->parts.at (session->project().channels[channel]->id); }
    /** Lets messages through until something is true, or a few seconds have passed. */
    template <typename Fn> bool waitFor (Fn&& done, int turns = 250)
    {
        for (int i = 0; i < turns; ++i)
        {
            if (done()) return true;
            for (int k = 0; k < 50; ++k) juce::detail::dispatchNextMessageOnSystemQueue (true);
            juce::Thread::sleep (20);
        }
        return done();
    }
    void finishExport()
    {
        for (int i = 0; i < 3000 && session->isExporting(); ++i) { session->pollExport(); juce::Thread::sleep (10); }
        REQUIRE_FALSE (session->isExporting());
    }
    void snapshot (const char* name)
    {
        const auto folder = juce::SystemStats::getEnvironmentVariable ("SON_SNAPSHOTS", {});
        if (folder.isEmpty()) return;
        const auto file = juce::File (folder).getChildFile (juce::String (name) + ".png");
        file.deleteFile();
        juce::FileOutputStream stream (file);
        juce::PNGImageFormat().writeImageToStream (main->createComponentSnapshot (main->getLocalBounds()), stream);
    }
};

inline juce::Component* findTitled (juce::Component& root, const juce::String& title)
{
    if (root.getTitle() == title) return &root;
    for (auto* c : root.getChildren()) if (auto* hit = findTitled (*c, title)) return hit;
    return nullptr;
}

inline juce::File toneFile (const juce::File& folder, const char* name, double seconds)
{
    RenderedAudio a;
    a.sampleRate = 44100;
    for (int i = 0; i < static_cast<int> (seconds * a.sampleRate); ++i)
        a.left.push_back (static_cast<float> (0.5 * std::sin (i * 0.05) * std::exp (-std::fmod (i / a.sampleRate, 0.5) * 6.0)));
    a.right = a.left;
    const auto file = folder.getChildFile (name);
    REQUIRE (writeWav (a, file, 16).wasOk());
    return file;
}
} // namespace son
