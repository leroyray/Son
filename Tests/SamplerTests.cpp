#include "App.h"
#include "Audio/Previewer.h"
#include "Export/OfflineRenderer.h"
#include "Instruments/DrumKit.h"
#include "Project/ProjectFile.h"
#include <catch2/catch_approx.hpp>

using namespace son;

namespace
{
constexpr int kLength = 480;                                    // 10 ms

/** One sampler that plays a rising line once, on the first step. */
struct Bench
{
    Project p;
    Id pattern = 0, channel = 0;
    std::shared_ptr<SampleData> sample = std::make_shared<SampleData>();
    Bench()
    {
        p.bpm = 120;
        p.editMaster().volume = 1.0f;
        channel = addChannel (p, ChannelType::sampler, "Test", "x");
        auto& c = *p.editChannel (channel);
        c.volume = 1.0f;
        c.sampler.env.attack = 0.0f;
        c.sampler.envOn = true;
        pattern = addPattern (p);
        p.editPart (pattern, channel)->steps[0].on = true;
        sample->sampleRate = 48000;
        for (int i = 0; i < kLength; ++i) { sample->left.push_back (0.1f + 0.4f * static_cast<float> (i) / kLength); sample->right.push_back (0.2f); }
    }
    SamplerParams& sampler() { return p.editChannel (channel)->sampler; }
    RenderedAudio play() const
    {
        findPeaks (*sample);
        return renderPattern (p, pattern, [s = SamplePtr (sample)] (const std::string&) { return s; }, { 48000, 1, 0.0, 128 });
    }
};
double level (const std::vector<float>& x, std::size_t from, std::size_t to)
{
    double sum = 0;
    for (auto i = from; i < to; ++i) sum += static_cast<double> (x[i]) * x[i];
    return std::sqrt (sum / static_cast<double> (to - from));
}
/** Compares the middle of a stretch, away from the short fades that prevent clicks. */
void same (const std::vector<float>& x, int at, const std::vector<float>& y, const std::function<int (int)>& index, int count = kLength)
{
    for (int i = count / 4; i < count * 3 / 4; i += 7)
    {
        INFO (i);
        CHECK (x[static_cast<std::size_t> (at + i)] == Catch::Approx (y[static_cast<std::size_t> (index (i))]).margin (0.004));
    }
}
}

TEST_CASE ("sampler: reverse, region, normalize, polarity, stereo and DC")
{
    Bench b;
    const auto base = b.play();
    REQUIRE (base.left[200] > 0.1f);
    b.sampler().reversed = true;
    same (b.play().left, 0, base.left, [] (int i) { return kLength - 1 - i; });
    b.sampler() = Bench().sampler();
    b.sampler().start = 0.5f;
    same (b.play().left, 0, base.left, [] (int i) { return kLength / 2 + i; }, kLength / 2);
    CHECK (level (b.play().left, kLength / 2 + 64, kLength) < 1e-4);
    b.sampler().start = 0.0f;
    b.sampler().end = 0.5f;
    CHECK (level (b.play().left, kLength / 2 + 64, kLength) < 1e-4);
    b.sampler().end = 1.0f;
    b.sampler().normalized = true;
    CHECK (b.play().left[400] == Catch::Approx (base.left[400] / b.sample->loudest).margin (0.005));
    b.sampler().normalized = false;
    b.sampler().inverted = true;
    CHECK (b.play().left[200] == Catch::Approx (-base.left[200]));
    b.sampler().inverted = false;
    b.sampler().swapped = true;
    CHECK (b.play().left[300] == Catch::Approx (base.right[300]));
    b.sampler().swapped = false;
    b.sampler().removeDc = true;
    CHECK (level (b.play().right, 0, kLength) < 1e-3);          // a constant is nothing but offset
}

TEST_CASE ("sampler: the built-in drums are measured like files")
{
    for (const char* name : { "kick", "808", "snare", "clap", "hat", "openhat" })
    {
        INFO (name);
        const auto drum = makeDrum (name);
        REQUIRE (drum != nullptr);
        CHECK (! drum->peaks.empty());
        CHECK (drum->loudest > 0.5f);
        CHECK (drum->loudest <= 1.0f);
    }
}

TEST_CASE ("sampler: pitch, fades and loops")
{
    Bench b;
    const auto base = b.play();
    b.sampler().pitch = 11.0f;
    b.sampler().cents = 100.0f;
    same (b.play().left, 0, base.left, [] (int i) { return 2 * i; }, kLength / 2);
    b.sampler().pitch = b.sampler().cents = 0.0f;
    b.sampler().fadeIn = b.sampler().fadeOut = 0.005f;
    const auto faded = b.play();
    CHECK (std::abs (faded.left[1]) < 0.02f);
    CHECK (faded.left[120] < base.left[120] * 0.85f);
    CHECK (faded.left[470] < base.left[470] * 0.3f);
    b.sampler().fadeIn = b.sampler().fadeOut = 0.0f;

    b.sampler().loop = true;                                    // one step lasts 6000 samples
    const auto looped = b.play();
    same (looped.left, kLength * 3, base.left, [] (int i) { return i; });
    CHECK (level (looped.left, 5000, 5900) > 0.1);
    CHECK (level (looped.left, 6000 + 4800, 20000) < 1e-4);      // ends with its note
    b.sampler().pingPong = true;
    same (b.play().left, kLength, base.left, [] (int i) { return kLength - 1 - i; });
    b.sampler().loopStart = 0.25f;
    b.sampler().loopEnd = 0.5f;
    const auto inner = b.play();
    CHECK (*std::max_element (inner.left.begin() + 1000, inner.left.begin() + 5000) <= base.left[kLength / 2] + 0.01f);
}

TEST_CASE ("sampler: envelope stages, LFOs and the filter")
{
    Bench b;
    b.sample->left.assign (24000, 0.5f);
    b.sample->right = b.sample->left;
    b.sampler().env = { .attack = 0.0f, .decay = 0.01f, .sustain = 0.0f, .release = 0.01f, .delay = 0.02f, .hold = 0.05f };
    const auto staged = b.play();
    CHECK (level (staged.left, 0, 900) < 1e-4);                  // 20 ms of delay
    CHECK (level (staged.left, 1100, 3200) > 0.2);               // held for 50 ms
    CHECK (staged.left[1100] == Catch::Approx (staged.left[3200]).margin (0.01));
    CHECK (level (staged.left, 5000, 9000) < 0.01);              // and gone

    b.sampler().env = { 0.0f, 0.05f, 1.0f, 0.05f };
    const auto plain = b.play();
    b.sampler().volumeLfo = { Wave::square, 10.0f, 1.0f };
    const auto shaken = b.play();
    const auto lowest = *std::min_element (shaken.left.begin() + 500, shaken.left.begin() + 9000), highest = *std::max_element (shaken.left.begin() + 500, shaken.left.begin() + 9000);
    CHECK (lowest < 0.1f * highest);
    b.sampler().volumeLfo = {};
    b.sampler().panMod.amount = 1.0f;
    b.sampler().panMod.envOn = true;
    b.sampler().panMod.env = { 0.0f, 0.05f, 1.0f, 0.05f };
    const auto right = b.play();
    CHECK (level (right.left, 4000, 8000) < 0.05 * level (right.right, 4000, 8000));
    b.sampler().panMod = {};
    CHECK (b.play().left == plain.left);                         // back to exactly the sound without

    for (std::size_t i = 0; i < b.sample->left.size(); ++i) b.sample->left[i] = b.sample->right[i] = i % 8 < 4 ? 0.4f : -0.4f;    // 6 kHz
    const auto open = level (b.play().left, 2000, 9000);
    b.sampler().filter = true;
    b.sampler().cutoffHz = 300;
    CHECK (level (b.play().left, 2000, 9000) < 0.05 * open);
    b.sampler().cutoffMod.envOn = true;
    b.sampler().cutoffMod.amount = 1.0f;                         // five octaves up
    b.sampler().cutoffMod.env = { 0.0f, 0.05f, 1.0f, 0.05f };
    CHECK (level (b.play().left, 2000, 9000) > 0.5 * open);
}

TEST_CASE ("sampler: settings survive saving, and older projects keep their sound")
{
    App app;
    auto& s = *app.session;
    const auto id = s.addSampler ("builtin:snare");
    s.store.edit ("Settings", [&] (Project& p)
    {
        auto& x = p.editChannel (id)->sampler;
        x.pitch = 3; x.time = 1.5f; x.timeMode = TimeMode::resample; x.envOn = true; x.reversed = x.loop = x.pingPong = x.filter = true; x.loopStart = 0.2f; x.loopEnd = 0.7f;
        x.volumeLfo = { Wave::triangle, 3, 0.5f, 0.1f, 0.2f };
        x.pitchMod.amount = -0.5f; x.cutoffMod.lfo.depth = 0.3f; x.env.hold = 0.4f;
    });
    const auto file = app.dir.getChildFile ("S/S.sonproj");
    REQUIRE (s.save (file).wasOk());
    const auto saved = s.project().findChannel (id)->sampler;
    s.newProject();
    REQUIRE (s.open (file).wasOk());
    CHECK (s.project().findChannel (id)->sampler == saved);
}

TEST_CASE ("sampler: a note sounds only while it lasts, a one-shot step to the end of its sound")
{
    Bench b;
    b.sample->left.assign (48000, 0.5f);
    b.sample->right = b.sample->left;
    REQUIRE (b.sampler().oneShot);
    b.sampler().envOn = false;
    CHECK (level (b.play().left, 40000, 47000) > 0.2);           // a step lasts 6000 samples, the sound 48000
    auto& part = *b.p.editPart (b.pattern, b.channel);
    part.usesNotes = true;
    part.notes = { { 0, kPPQ, 60, 1.0f } };                     // half a second
    for (bool loop : { false, true })
        for (bool oneShot : { false, true })
        {
            INFO (loop << oneShot);
            b.sampler().loop = loop;
            b.sampler().oneShot = oneShot;
            const auto heard = b.play();
            CHECK (level (heard.left, 20000, 23900) > 0.2);
            CHECK (level (heard.left, 24000 + 2600, 48000) < 1e-4);
        }
}

TEST_CASE ("sampler: sustain marks how much carries on after the note, and the release ends it")
{
    Bench b;
    b.sample->left.assign (96000, 0.5f);
    b.sample->right = b.sample->left;
    b.sampler().loop = true;
    auto& part = *b.p.editPart (b.pattern, b.channel);
    part.usesNotes = true;
    part.notes = { { 0, kPPQ, 60, 1.0f } };
    const auto after = [&] (float sustain)
    {
        b.sampler().env = { 0.0f, 20.0f, sustain, 0.4f };       // hardly decays while the note lasts
        const auto heard = b.play();
        CHECK (level (heard.left, 20000, 23900) > 0.2);
        CHECK (level (heard.left, 24000 + 26000, 90000) < 1e-3); // whatever the sustain, it ends
        return level (heard.left, 25000, 25200);
    };
    const double none = after (0.0f), half = after (0.5f), all = after (1.0f);
    CHECK (none < 1e-3);
    CHECK (half / all == Catch::Approx (0.5).margin (0.03));
}

TEST_CASE ("sampler: an envelope that is off changes nothing")
{
    Bench b;
    b.sampler().envOn = false;
    b.sampler().env = {};
    b.sampler().panMod = b.sampler().pitchMod = b.sampler().cutoffMod = {};
    const auto plain = b.play();
    b.sampler().env = { .attack = 1.0f, .decay = 0.01f, .sustain = 0.0f, .release = 3.0f, .delay = 0.5f };
    b.sampler().panMod.amount = b.sampler().pitchMod.amount = 1.0f;
    CHECK (b.play().left == plain.left);
    b.sampler().envOn = true;
    CHECK (level (b.play().left, 0, kLength) < 1e-4);
    b.sampler().envOn = false;
    b.sampler().pitchMod.envOn = true;
    CHECK (b.play().left != plain.left);
}

TEST_CASE ("sampler: resampling to twice the time plays at half the speed, at once")
{
    Bench b;
    const auto base = b.play();
    b.sampler().time = 2.0f;
    b.sampler().timeMode = TimeMode::resample;
    CHECK_FALSE (b.sampler().stretches());
    const auto slow = b.play();
    for (int i = 100; i < 860; i += 10) { INFO (i); CHECK (slow.left[static_cast<std::size_t> (i)] == Catch::Approx (base.left[static_cast<std::size_t> (i / 2)]).margin (0.004)); }
    CHECK (level (slow.left, 2 * kLength + 10, 4000) < 1e-4);
    b.sampler().time = 0.5f;
    const auto fast = b.play();
    CHECK (fast.left[150] == Catch::Approx (base.left[300]).margin (0.004));
    CHECK (level (fast.left, kLength / 2 + 10, 4000) < 1e-4);
    b.sampler().timeMode = TimeMode::stretch;
    CHECK (b.sampler().stretches());
}

TEST_CASE ("sampler: older projects switch on the envelopes that did something")
{
    Project p = makeDefaultProject(), loaded;
    p.channels[0].write().sampler.env.release = 0.5f;
    p.channels[0].write().sampler.panMod.amount = 0.3f;
    auto root = juce::JSON::parse (projectFile::toJson (p));
    root.getDynamicObject()->setProperty ("schemaVersion", 10);
    for (auto& c : *root["channels"].getArray())
    {
        auto* s = c["sampler"].getDynamicObject();
        s->removeProperty ("envOn");
        s->removeProperty ("timeMode");
        for (auto* m : { "panMod", "pitchMod", "cutoffMod" }) s->getProperty (m).getDynamicObject()->removeProperty ("envOn");
    }
    REQUIRE (projectFile::fromJson (juce::JSON::toString (root), loaded).wasOk());
    const auto& first = loaded.channels[0]->sampler;
    CHECK (first.envOn);
    CHECK (first.panMod.envOn);
    CHECK_FALSE (first.pitchMod.envOn);
    CHECK (first.timeMode == TimeMode::stretch);
    CHECK_FALSE (loaded.channels[1]->sampler.envOn);
}

TEST_CASE ("sampler: a longer time plays longer at the same pitch")
{
    App app;
    auto& s = *app.session;
    const auto id = s.addSampler (toneFile (app.dir, "One.wav", 1.0).getFullPathName().toStdString());
    s.samples.waitUntilLoaded();
    s.store.edit ("Time", [&] (Project& p)
    {
        p.bpm = 60;
        p.editPart (s.pattern(), id)->steps[0].on = true;
        p.editChannel (id)->sampler.time = 2.0f;
    });
    const auto out = app.dir.getChildFile ("long.wav");
    s.startExport (out, 16, RenderRange::pattern, 1);
    app.finishExport();
    const auto heard = s.samples.load (out.getFullPathName().toStdString());
    REQUIRE (heard != nullptr);
    const auto second = static_cast<std::size_t> (heard->sampleRate);
    CHECK (level (heard->left, second * 11 / 10, second * 13 / 10) > 0.005);
    CHECK (level (heard->left, second * 22 / 10, second * 3) < 0.002);
}

TEST_CASE ("previewer: plays a sound once, changes over and stops")
{
    auto s = std::make_shared<SampleData>();
    s->sampleRate = 48000;
    s->left.assign (1000, 0.5f);
    s->right = s->left;
    Previewer p;
    std::vector<float> l (2048), r (2048);
    float* out[] { l.data(), r.data() };
    p.render (out, 2, 2048, 48000);
    CHECK (level (l, 0, 2048) == 0.0);
    p.play (s);
    p.render (out, 2, 512, 48000);
    CHECK (level (l, 100, 500) > 0.2);
    CHECK (p.progress() == Catch::Approx (0.512f).margin (0.02));
    std::fill (l.begin(), l.end(), 0.0f);
    p.render (out, 2, 2048, 48000);
    CHECK (level (l, 1000, 2048) == 0.0);
    CHECK (p.progress() < 0);
    p.play (s);
    p.play (s);
    p.render (out, 2, 64, 96000);                                 // other rates keep the pitch
    CHECK (p.progress() == Catch::Approx (0.032f).margin (0.005));
    p.stop();
    p.render (out, 2, 512, 48000);
    CHECK (p.progress() < 0);
    p.collect();
    CHECK (s.use_count() == 1);
}
