#include "ProjectFile.h"
#include "../Mixer/MixerOps.h"
#include <set>
#include <unordered_map>

namespace son::projectFile
{
namespace
{
using juce::var;

juce::String text (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

/*  One describe() per type drives both directions, so a field cannot be saved
    but forgotten on load. Missing fields keep their defaults. */
struct Writer
{
    static constexpr bool reading = false;
    juce::DynamicObject::Ptr object = new juce::DynamicObject();
    void number (const char* key, float& v, float, float) { object->setProperty (key, static_cast<double> (v)); }
    void number (const char* key, double& v, double, double) { object->setProperty (key, v); }
    void number (const char* key, int& v, int, int) { object->setProperty (key, v); }
    void number (const char* key, Tick& v, Tick, Tick) { object->setProperty (key, static_cast<juce::int64> (v)); }
    void id (const char* key, Id& v) { object->setProperty (key, static_cast<juce::int64> (v)); }
    void flag (const char* key, bool& v) { object->setProperty (key, v); }
    void string (const char* key, std::string& v) { object->setProperty (key, text (v)); }
    template <typename E> void choice (const char* key, E& v, std::initializer_list<const char*> names)
    {
        object->setProperty (key, *(names.begin() + static_cast<int> (v)));
    }
    template <typename T> void child (const char* key, T& v) { Writer w; describe (w, v); object->setProperty (key, var (w.object.get())); }
    template <typename T> void list (const char* key, std::vector<T>& items)
    {
        juce::Array<var> array;
        for (auto& item : items) { Writer w; describe (w, item); array.add (var (w.object.get())); }
        object->setProperty (key, array);
    }
};

struct Reader
{
    static constexpr bool reading = true;
    var object;
    template <typename T> void number (const char* key, T& v, T low, T high)
    {
        const auto& x = object[key];
        if (! (x.isInt() || x.isInt64() || x.isDouble())) return;
        if constexpr (std::is_floating_point_v<T>)
        {
            const auto d = static_cast<double> (x);
            if (std::isfinite (d)) v = std::clamp (static_cast<T> (d), low, high);
        }
        else v = std::clamp (static_cast<T> (static_cast<juce::int64> (x)), low, high);
    }
    void id (const char* key, Id& v) { v = static_cast<Id> (static_cast<juce::int64> (object[key])); }
    void flag (const char* key, bool& v) { if (object[key].isBool()) v = object[key]; }
    void string (const char* key, std::string& v) { if (object[key].isString()) v = object[key].toString().toStdString(); }
    template <typename E> void choice (const char* key, E& v, std::initializer_list<const char*> names)
    {
        int i = 0;
        for (auto* n : names) { if (object[key].toString() == n) v = static_cast<E> (i); ++i; }
    }
    template <typename T> void child (const char* key, T& v) { if (object[key].isObject()) { Reader r { object[key] }; describe (r, v); } }
    template <typename T> void list (const char* key, std::vector<T>& items)
    {
        const auto* array = object[key].getArray();
        if (array == nullptr) return;
        items.clear();
        for (auto& x : *array) { Reader r { x }; T item; describe (r, item); items.push_back (std::move (item)); }
    }
};

constexpr Tick kMaxTick = kPPQ * 4 * 10000;

template <typename A> void describe (A& a, Envelope& e)
{
    a.number ("attack", e.attack, 0.0f, 20.0f); a.number ("decay", e.decay, 0.0f, 20.0f);
    a.number ("sustain", e.sustain, 0.0f, 1.0f); a.number ("release", e.release, 0.0f, 20.0f);
    a.number ("delay", e.delay, 0.0f, 20.0f); a.number ("hold", e.hold, 0.0f, 20.0f);
}
/** Up to version 12 the synth had these. */
template <typename A> void describe (A& a, ClassicSynth& s)
{
    const auto waves = { "sine", "triangle", "saw", "square", "noise" };
    a.choice ("wave1", s.wave1, waves); a.choice ("wave2", s.wave2, waves);
    a.number ("oscMix", s.oscMix, 0.0f, 1.0f);
    a.number ("osc2Semitones", s.osc2Semitones, -24.0f, 24.0f); a.number ("osc2Cents", s.osc2Cents, -100.0f, 100.0f);
    a.choice ("filterType", s.filterType, { "lowpass", "bandpass", "highpass" });
    a.number ("cutoffHz", s.cutoffHz, 20.0f, 20000.0f); a.number ("resonance", s.resonance, 0.0f, 1.0f);
    a.number ("filterEnvOctaves", s.filterEnvOctaves, -6.0f, 6.0f);
    for (auto [key, values] : { std::pair { "ampEnv", &s.amp }, { "filterEnv", &s.filter } })
    {
        auto& v = *values;
        Envelope e { v[0], v[1], v[2], v[3] };
        a.child (key, e);
        v = { e.attack, e.decay, e.sustain, e.release };
    }
    a.number ("lfoHz", s.lfoHz, 0.01f, 40.0f); a.number ("lfoDepth", s.lfoDepth, 0.0f, 1.0f);
    a.choice ("lfoTarget", s.lfoToPitch, { "cutoff", "pitch" });
    a.number ("glide", s.glide, 0.0f, 5.0f);
}
template <typename A> void describe (A& a, ShapePoint& p) { a.number ("x", p.x, 0.0f, 1.0f); a.number ("y", p.y, 0.0f, 1.0f); a.number ("bend", p.bend, -1.0f, 1.0f); }
struct NumberedShape { int number = 0; SynthShape shape; };
template <typename A> void describe (A& a, NumberedShape& s) { a.number ("number", s.number, 0, kSynthShapes - 1); a.number ("grid", s.shape.grid, 1, 32); a.list ("points", s.shape.points); }
struct NumberedSlot { int number = 0; ModSlot slot; };
template <typename A> void describe (A& a, NumberedSlot& s)
{
    a.number ("number", s.number, 0, kModSlots - 1);
    std::string target = s.slot.target >= 0 ? synthTable()[static_cast<std::size_t> (s.slot.target)].info.key : "";
    a.string ("target", target);
    for (auto [key, source] : { std::pair { "source", &s.slot.source }, { "scaledBy", &s.slot.scaledBy } })
    {
        std::string name = modSources()[static_cast<std::size_t> (*source)].first;
        a.string (key, name);
        if constexpr (A::reading) for (std::size_t i = 0; i < modSources().size(); ++i) if (name == modSources()[i].first) *source = static_cast<ModSource> (i);
    }
    a.flag ("bipolar", s.slot.bipolar); a.number ("curve", s.slot.curve, -1.0f, 1.0f);
    if constexpr (A::reading)
    {
        s.slot.target = synthIndex (target);
        // Amounts and choices cannot be moved, whatever a file says.
        if (s.slot.target >= 0 && ((s.slot.target >= syn::amounts && s.slot.target < syn::fx) || ! synthTable()[static_cast<std::size_t> (s.slot.target)].modulates())) s.slot.target = -1;
    }
}
template <typename A> void describe (A& a, SynthParams& s)
{
    int engine = A::reading ? 1 : 2;
    a.number ("engine", engine, 1, 2);
    if constexpr (A::reading) if (engine == 1) { ClassicSynth old; describe (a, old); s = old.upgrade(); return; }
    a.string ("preset", s.preset); a.string ("noise", s.noise);
    a.string ("sample", s.sample);
    for (std::size_t i = 0; i < s.waves.size(); ++i)
    {
        const std::string key = std::string ("wave") + static_cast<char> ('A' + i), dataKey = key + "Data";
        a.string (key.c_str(), s.waves[i].name);
        auto data = *s.waves[i].data;
        if constexpr (A::reading) { a.string (dataKey.c_str(), data); if (! data.empty()) s.waves[i].data = std::move (data); }
        else if (! data.empty()) a.string (dataKey.c_str(), data);
    }
    for (std::size_t i = 0; i < s.macroNames.size(); ++i) a.string (("macroName" + std::to_string (i + 1)).c_str(), s.macroNames[i]);
    // Only what differs from the start is written, so what a control starts at must never change.
    const auto& table = synthTable();
    for (std::size_t i = 0; i < table.size(); ++i)
    {
        if constexpr (! A::reading) if (s.values[i] == table[i].info.initial) continue;
        a.number (table[i].info.key, s.values[i], table[i].info.low, table[i].info.high);
    }
    std::vector<NumberedShape> shapes;
    std::vector<NumberedSlot> matrix;
    if constexpr (! A::reading)
    {
        for (int i = 0; i < kSynthShapes; ++i) if (const auto& x = (*s.shapes)[static_cast<std::size_t> (i)]; ! (x == defaultShapes()[static_cast<std::size_t> (i)])) shapes.push_back ({ i, x });
        for (int i = 0; i < kModSlots; ++i) if (const auto& x = s.matrix[static_cast<std::size_t> (i)]; ! (x == ModSlot {})) matrix.push_back ({ i, x });
    }
    a.list ("shapes", shapes); a.list ("matrix", matrix);
    std::string order;
    for (auto f : s.fxOrder) order += std::string (order.empty() ? "" : " ") + kFxKeys[static_cast<std::size_t> (f)];
    a.string ("fxOrder", order);
    if constexpr (A::reading)
    {
        for (auto& x : shapes)
        {
            auto& points = x.shape.points;
            std::stable_sort (points.begin(), points.end(), [] (auto& l, auto& r) { return l.x < r.x; });
            if (points.size() < 2 || points.size() > 512) continue;
            points.front().x = 0;
            points.back().x = 1;
            s.shapes.write()[static_cast<std::size_t> (x.number)] = std::move (x.shape);
        }
        for (auto& x : matrix) s.matrix[static_cast<std::size_t> (x.number)] = x.slot;
        // Every module once: those named first, then any that are missing.
        std::vector<Fx> found;
        const auto add = [&] (Fx f) { if (std::find (found.begin(), found.end(), f) == found.end()) found.push_back (f); };
        for (auto& word : juce::StringArray::fromTokens (text (order), " ", {}))
            for (int i = 0; i < kNumFx; ++i) if (word == kFxKeys[static_cast<std::size_t> (i)]) add (static_cast<Fx> (i));
        for (int i = 0; i < kNumFx; ++i) add (static_cast<Fx> (i));
        std::copy (found.begin(), found.end(), s.fxOrder.begin());
    }
}
template <typename A> void describe (A& a, Lfo& l)
{
    a.choice ("shape", l.shape, { "sine", "triangle", "saw", "square" });
    a.number ("hz", l.hz, 0.01f, 40.0f); a.number ("depth", l.depth, 0.0f, 1.0f);
    a.number ("delay", l.delay, 0.0f, 20.0f); a.number ("attack", l.attack, 0.0f, 20.0f);
}
template <typename A> void describe (A& a, Modulation& m)
{
    a.child ("env", m.env); a.number ("amount", m.amount, -1.0f, 1.0f); a.child ("lfo", m.lfo);
    if constexpr (A::reading) m.envOn = m.amount != 0.0f;               // before version 11 there was no switch
    a.flag ("envOn", m.envOn);
}
template <typename A> void describe (A& a, SamplerParams& s)
{
    a.number ("pitch", s.pitch, -kPitchSpan, kPitchSpan); a.number ("cents", s.cents, -100.0f, 100.0f); a.number ("time", s.time, kMinSampleTime, kMaxSampleTime);
    a.flag ("removeDc", s.removeDc); a.flag ("normalized", s.normalized); a.flag ("reversed", s.reversed); a.flag ("inverted", s.inverted); a.flag ("swapped", s.swapped);
    a.number ("start", s.start, 0.0f, 1.0f); a.number ("end", s.end, 0.0f, 1.0f); a.number ("fadeIn", s.fadeIn, 0.0f, 20.0f); a.number ("fadeOut", s.fadeOut, 0.0f, 20.0f);
    a.flag ("loop", s.loop); a.flag ("pingPong", s.pingPong); a.number ("loopStart", s.loopStart, 0.0f, 1.0f); a.number ("loopEnd", s.loopEnd, 0.0f, 1.0f);
    a.flag ("filter", s.filter); a.choice ("filterType", s.filterType, { "lowpass", "bandpass", "highpass" });
    a.number ("cutoffHz", s.cutoffHz, 20.0f, 20000.0f); a.number ("resonance", s.resonance, 0.0f, 1.0f);
    a.child ("volumeLfo", s.volumeLfo); a.child ("panMod", s.panMod); a.child ("pitchMod", s.pitchMod); a.child ("cutoffMod", s.cutoffMod);
    a.string ("source", s.source); a.number ("rootNote", s.rootNote, 0, 127); a.child ("env", s.env); a.flag ("oneShot", s.oneShot);
    if constexpr (A::reading) s.envOn = s.env != kPlainEnvelope;        // as above
    a.flag ("envOn", s.envOn); a.choice ("timeMode", s.timeMode, { "stretch", "resample" });
}
template <typename A> void describe (A& a, PluginRef& r)
{
    a.string ("name", r.name); a.string ("vendor", r.vendor);
    a.number ("uid", r.uid, std::numeric_limits<int>::min(), std::numeric_limits<int>::max());
    auto state = *r.state;
    a.string ("state", state);
    a.string ("preset", r.preset);
    if constexpr (A::reading) r.state = std::move (state);
}
template <typename A> void describe (A& a, Channel& c)
{
    a.id ("id", c.id); a.string ("name", c.name); a.number ("colour", c.colour, 0, 5);
    a.choice ("type", c.type, { "sampler", "synth", "plugin" });
    a.flag ("mute", c.mute); a.flag ("solo", c.solo);
    a.number ("volume", c.volume, 0.0f, 1.5f); a.number ("pan", c.pan, -1.0f, 1.0f);
    a.id ("mixerTrack", c.mixerTrack);
    if (c.type == ChannelType::synth) a.child ("synth", c.synth);
    a.child ("sampler", c.sampler);
    if (c.type == ChannelType::plugin) a.child ("plugin", c.plugin);
}
template <typename A> void describe (A& a, EffectSlot& s)
{
    std::string type = effectInfo (s.type).key;
    a.string ("type", type);
    if constexpr (A::reading)
    {
        for (int i = 0; i <= kNumEffectTypes; ++i) if (type == effectInfo (static_cast<EffectType> (i)).key) s.type = static_cast<EffectType> (i);
        s.values = defaultValues (s.type);
        s.mix = effectInfo (s.type).mix;
    }
    if (s.type == EffectType::none) return;
    a.id ("id", s.id); a.flag ("bypass", s.bypass); a.number ("mix", s.mix, 0.0f, 1.0f); a.id ("sidechain", s.sidechain);
    if (s.type == EffectType::plugin) a.child ("plugin", s.plugin);
    const auto& params = effectInfo (s.type).params;
    for (std::size_t i = 0; i < params.size(); ++i) a.number (params[i].key, s.values[i], params[i].low, params[i].high);
}
template <typename A> void describe (A& a, Send& s)
{
    a.id ("target", s.target); a.number ("level", s.level, 0.0f, kMaxFader); a.flag ("preFader", s.preFader);
}
template <typename A> void describe (A& a, MixerTrack& t)
{
    a.id ("id", t.id); a.string ("name", t.name); a.number ("colour", t.colour, 0, 5);
    a.number ("volume", t.volume, 0.0f, kMaxFader); a.number ("pan", t.pan, -1.0f, 1.0f); a.number ("width", t.width, 0.0f, 2.0f);
    a.flag ("mute", t.mute); a.flag ("solo", t.solo); a.flag ("invertLeft", t.invertLeft); a.flag ("invertRight", t.invertRight);
    a.id ("output", t.output); a.list ("sends", t.sends);
    std::vector<EffectSlot> slots (t.slots.begin(), t.slots.end());
    a.list ("slots", slots);
    if constexpr (A::reading) for (std::size_t i = 0; i < t.slots.size(); ++i) t.slots[i] = i < slots.size() ? slots[i] : EffectSlot {};
}
template <typename A> void describe (A& a, Step& s)
{
    a.flag ("on", s.on); a.number ("velocity", s.velocity, 0.0f, 1.0f);
    a.number ("probability", s.probability, 0.0f, 1.0f); a.number ("pitch", s.pitchOffset, -60, 67);
}
template <typename A> void describe (A& a, Note& n)
{
    a.number ("start", n.start, Tick { 0 }, kMaxTick); a.number ("length", n.length, Tick { 1 }, kMaxTick);
    a.number ("pitch", n.pitch, 0, 127); a.number ("velocity", n.velocity, 0.0f, 1.0f);
    a.number ("probability", n.probability, 0.0f, 1.0f); a.flag ("muted", n.muted);
}

template <typename A> void describe (A& a, Track& t)
{
    a.id ("id", t.id); a.string ("name", t.name); a.number ("colour", t.colour, 0, 5); a.number ("height", t.height, 24, 160);
    a.flag ("mute", t.mute); a.flag ("solo", t.solo); a.id ("mixerTrack", t.mixerTrack);
}
template <typename A> void describe (A& a, TakeStart& t) { a.number ("at", t.at, 0.0, 1.0e6); }
template <typename A> void describe (A& a, AudioRegion& r)
{
    constexpr double longest = 1.0e6;
    a.string ("source", r.source); a.string ("name", r.name); a.number ("colour", r.colour, 0, 5);
    a.number ("fileSeconds", r.fileSeconds, 0.0, longest); a.number ("offset", r.offset, 0.0, longest); a.number ("seconds", r.seconds, 0.0, longest);
    a.number ("fadeIn", r.fadeIn, 0.0, longest); a.number ("fadeOut", r.fadeOut, 0.0, longest);
    a.number ("gain", r.gain, 0.0f, kMaxClipGain); a.flag ("reversed", r.reversed);
    a.number ("stretch", r.stretch, kMinStretch, kMaxStretch); a.number ("semitones", r.semitones, -kMaxSemitones, kMaxSemitones); a.number ("sourceBpm", r.sourceBpm, 0.0, 400.0);
    bool withTakes = ! r.takes.empty();
    if constexpr (A::reading) withTakes = true;
    if (withTakes) { a.list ("takes", r.takes); a.number ("take", r.take, 0, 100000); }
}
template <typename A> void describe (A& a, AutomationPoint& p)
{
    a.number ("at", p.at, Tick { 0 }, kMaxTick); a.number ("value", p.value, 0.0f, 1.0f); a.number ("bend", p.bend, -1.0f, 1.0f); a.flag ("hold", p.hold);
}
template <typename A> void describe (A& a, AutomationCurve& c)
{
    a.id ("target", c.target.owner); a.string ("param", c.target.param); a.string ("name", c.name); a.number ("colour", c.colour, 0, 5);
    a.number ("loop", c.loop, Tick { 0 }, kMaxTick); a.list ("points", c.points);
    if constexpr (A::reading)
    {
        std::stable_sort (c.points.begin(), c.points.end(), [] (auto& x, auto& y) { return x.at < y.at; });
        if (c.points.empty()) c.points.push_back ({ 0, 0.5f });
    }
}
template <typename A> void describe (A& a, Clip& c)
{
    a.id ("id", c.id); a.id ("track", c.track); a.id ("pattern", c.pattern);
    a.number ("start", c.start, Tick { 0 }, kMaxTick); a.number ("length", c.length, Tick { 1 }, kMaxTick);
    a.number ("offset", c.offset, Tick { 0 }, kMaxTick); a.flag ("muted", c.muted);
    bool withAudio = c.isAudio();
    if constexpr (A::reading) withAudio = true;
    if (withAudio) a.child ("audio", c.audio);
    if constexpr (A::reading) { AutomationCurve curve; a.child ("automation", curve); c.automation = std::move (curve); }
    else if (c.isAutomation()) { auto curve = *c.automation; a.child ("automation", curve); }
}
template <typename A> void describe (A& a, Sound& s) { a.id ("id", s.id); a.string ("source", s.source); a.flag ("routed", s.routed); a.id ("mixerTrack", s.mixerTrack); }
template <typename A> void describe (A& a, Marker& m) { a.number ("at", m.at, Tick { 0 }, kMaxTick); a.string ("name", m.name); }

struct NamedPart { Id channel = 0; ChannelPart part; };
template <typename A> void describe (A& a, NamedPart& p)
{
    a.id ("channel", p.channel); a.flag ("usesNotes", p.part.usesNotes); a.list ("steps", p.part.steps); a.list ("notes", p.part.notes);
}
struct FlatPattern { Pattern pattern; std::vector<NamedPart> parts; };
template <typename A> void describe (A& a, FlatPattern& f)
{
    auto& p = f.pattern;
    a.id ("id", p.id); a.string ("name", p.name); a.number ("colour", p.colour, 0, 5);
    a.number ("stepCount", p.stepCount, 1, kMaxSteps); a.list ("parts", f.parts);
}
struct FlatProject { Project project; std::vector<Channel> channels; std::vector<MixerTrack> mixer; std::vector<FlatPattern> patterns; };
/** All but the lists that a history shares between its states. */
template <typename A> void describe (A& a, Project& p)
{
    a.string ("name", p.name); a.number ("bpm", p.bpm, kMinBpm, kMaxBpm);
    a.number ("beatsPerBar", p.timeSignature.numerator, 1, 16); a.number ("beatUnit", p.timeSignature.denominator, 1, 16);
    a.number ("swing", p.swing, 0.0f, 1.0f);
    a.list ("tracks", p.tracks); a.list ("sounds", p.sounds); a.list ("markers", p.markers);
    a.number ("loopStart", p.loopStart, Tick { 0 }, kMaxTick); a.number ("loopEnd", p.loopEnd, Tick { 0 }, kMaxTick);
}
template <typename A> void describe (A& a, FlatProject& f)
{
    describe (a, f.project);
    a.list ("mixer", f.mixer); a.list ("channels", f.channels); a.list ("patterns", f.patterns); a.list ("clips", f.project.clips.write());
}
FlatPattern flatten (const Pattern& p)
{
    FlatPattern f { p, {} };
    for (auto& [id, part] : p.parts) f.parts.push_back ({ id, part });
    return f;
}

/** Paths in files are relative to the project's folder; those of files that were missing on saving are not. */
void locate (std::string& path, const juce::File& folder)
{
    const auto source = text (path);
    if (source.isNotEmpty() && ! source.startsWith ("builtin:") && ! juce::File::isAbsolutePath (source))
        path = folder.getChildFile (source).getFullPathName().toStdString();
}
}

juce::Result replaceFile (const juce::File& file, const juce::String& content) { return replaceFile (file, content.toRawUTF8(), content.getNumBytesAsUTF8()); }

juce::Result replaceFile (const juce::File& file, const void* content, std::size_t size)
{
    if (const auto r = file.getParentDirectory().createDirectory(); r.failed()) return r;
    juce::TemporaryFile temporary (file);
    {
        juce::FileOutputStream stream (temporary.getFile());
        if (! stream.openedOk() || ! stream.write (content, size)) return juce::Result::fail ("Could not write to " + file.getParentDirectory().getFullPathName());
        stream.flush();                              // waits for the disk, so a power cut cannot leave an empty file
        if (stream.getStatus().failed()) return juce::Result::fail ("Could not write to " + file.getParentDirectory().getFullPathName() + ": " + stream.getStatus().getErrorMessage());
    }
    return temporary.overwriteTargetFileWithTemporary() ? juce::Result::ok() : juce::Result::fail ("Could not replace " + file.getFullPathName());
}

juce::String toJson (const Project& project)
{
    FlatProject flat;
    flat.project = project;
    for (auto& c : project.channels) flat.channels.push_back (*c);
    for (auto& t : project.mixer) flat.mixer.push_back (*t);
    for (auto& p : project.patterns) flat.patterns.push_back (flatten (*p));
    Writer w;
    w.object->setProperty ("format", "son-project");
    w.object->setProperty ("schemaVersion", schemaVersion);
    describe (w, flat);
    return juce::JSON::toString (var (w.object.get()));
}

static bool isOnSynth (const Project& p, const Clip& c)
{
    const auto* channel = c.isAutomation() ? p.findChannel (c.automation->target.owner) : nullptr;
    return channel != nullptr && channel->type == ChannelType::synth;
}

/** Puts a project together from what a file says, repairs what can be repaired, and refuses the rest. */
static juce::Result assemble (FlatProject flat, Project& result)
{
    auto& p = flat.project;
    if (! juce::isPowerOfTwo (p.timeSignature.denominator)) p.timeSignature.denominator = 4;

    std::set<Id> ids;
    const auto claim = [&] (Id id) { p.nextId = std::max (p.nextId, id + 1); return id != 0 && ids.insert (id).second; };
    for (auto& c : flat.channels)
    {
        if (! claim (c.id)) return juce::Result::fail ("The project file is damaged: duplicate or missing channel id.");
        p.channels.emplace_back (std::move (c));
    }
    if (! flat.mixer.empty() && flat.mixer.front().id != kMasterId) return juce::Result::fail ("The project file is damaged: the mixer has no master track.");
    if (! flat.mixer.empty())
    {
        p.mixer.clear();
        for (auto& t : flat.mixer)
        {
            if (! p.mixer.empty() && ! claim (t.id)) return juce::Result::fail ("The project file is damaged: duplicate or missing mixer track id.");
            for (auto& s : t.slots)
                if (s.type != EffectType::none && ! claim (s.id)) return juce::Result::fail ("The project file is damaged: duplicate or missing effect id.");
            p.mixer.emplace_back (std::move (t));
        }
    }
    for (auto& f : flat.patterns)
    {
        if (! claim (f.pattern.id)) return juce::Result::fail ("The project file is damaged: duplicate or missing pattern id.");
        for (auto& part : f.parts)
            if (p.findChannel (part.channel) != nullptr) f.pattern.parts[part.channel] = std::move (part.part);
        setStepCount (f.pattern, f.pattern.stepCount);
        p.patterns.emplace_back (std::move (f.pattern));
    }
    if (p.patterns.empty()) addPattern (p);

    for (auto& t : p.tracks) if (! claim (t.id)) return juce::Result::fail ("The project file is damaged: duplicate or missing track id.");
    for (auto& c : *p.clips) if (! claim (c.id)) return juce::Result::fail ("The project file is damaged: duplicate or missing clip id.");
    // Before version 13 the synth had other controls. Automation of those that moved goes with them.
    if (std::any_of (p.clips->begin(), p.clips->end(), [&] (auto& c) { if (! isOnSynth (p, c)) return false; std::string key = c.automation->target.param; std::function<float (float)> convert; return ClassicSynth::moveTarget (key, convert); }))
        for (auto& c : p.clips.write())
        {
            std::function<float (float)> convert;
            auto curve = *c.automation;
            if (! isOnSynth (p, c) || ! ClassicSynth::moveTarget (curve.target.param, convert)) continue;
            for (auto& point : curve.points) point.value = convert (point.value);
            c.automation = std::move (curve);
        }
    for (auto& s : p.sounds) if (! claim (s.id)) return juce::Result::fail ("The project file is damaged: duplicate or missing sound id.");
    if (p.tracks.empty()) for (int i = 0; i < 8; ++i) addTrack (p);
    std::erase_if (p.clips.write(), [&] (auto& c) { return p.findTrack (c.track) == nullptr || (c.isPattern() && p.findPattern (c.pattern) == nullptr); });
    // Two sounds with the same content share one file after saving. Before version 10 there was no list.
    std::set<std::string> sources;
    std::erase_if (p.sounds, [&] (auto& s) { return s.source.empty() || ! sources.insert (s.source).second; });
    for (auto& c : *p.clips) addSound (p, c.audio.source);
    sanitiseRoutes (p);
    std::stable_sort (p.markers.begin(), p.markers.end(), [] (auto& x, auto& y) { return x.at < y.at; });
    if (! p.hasLoop()) p.loopStart = p.loopEnd = 0;
    result = std::move (p);
    return juce::Result::ok();
}

juce::Result fromJson (const juce::String& json, Project& result)
{
    var root;
    if (const auto parsed = juce::JSON::parse (json, root); parsed.failed()) return juce::Result::fail ("The project file is damaged: " + parsed.getErrorMessage());
    if (root["format"].toString() != "son-project") return juce::Result::fail ("This is not a Son project file.");
    const int version = root["schemaVersion"];
    if (version > schemaVersion) return juce::Result::fail ("This project was made with a newer version of Son.");
    if (version < 1) return juce::Result::fail ("The project file has no valid schema version.");
    // Version 1 had no playlist: it loads with empty tracks, added below.
    // Versions up to 7 had a sampler without the settings that are missing here: they keep defaults that change nothing.
    // Up to 10 its envelopes were always on: those that did something are switched on.
    // Version 2 had no mixer: every channel goes to the master, at the volume it was saved with.

    FlatProject flat;
    Reader reader { root };
    describe (reader, flat);
    if (flat.mixer.empty()) reader.number ("masterVolume", flat.project.editMaster().volume, 0.0f, kMaxFader);
    return assemble (std::move (flat), result);
}

juce::Result saveChain (const MixerTrack& track, const juce::File& file)
{
    Writer w;
    w.object->setProperty ("format", "son-chain");
    w.object->setProperty ("schemaVersion", schemaVersion);
    std::vector<EffectSlot> slots (track.slots.begin(), track.slots.end());
    w.list ("slots", slots);
    return replaceFile (file, juce::JSON::toString (var (w.object.get())));
}

juce::Result loadChain (const juce::File& file, std::array<EffectSlot, kEffectSlots>& result)
{
    var root;
    if (juce::JSON::parse (file.loadFileAsString(), root).failed() || root["format"].toString() != "son-chain") return juce::Result::fail ("This is not a Son effect chain.");
    if (static_cast<int> (root["schemaVersion"]) > schemaVersion) return juce::Result::fail ("This effect chain was made with a newer version of Son.");
    Reader reader { root };
    std::vector<EffectSlot> slots;
    reader.list ("slots", slots);
    slots.resize (kEffectSlots);
    std::copy (slots.begin(), slots.end(), result.begin());
    return juce::Result::ok();
}

juce::Result saveEffect (const EffectSlot& slot, const juce::File& file)
{
    Writer w;
    w.object->setProperty ("format", "son-effect");
    w.object->setProperty ("schemaVersion", schemaVersion);
    EffectSlot copy;                                               // without what belongs to its place in the project
    copy.type = slot.type;
    copy.mix = slot.mix;
    copy.values = slot.values;
    w.child ("effect", copy);
    return replaceFile (file, juce::JSON::toString (var (w.object.get())));
}

juce::Result loadEffect (const juce::File& file, EffectSlot& result)
{
    var root;
    if (juce::JSON::parse (file.loadFileAsString(), root).failed() || root["format"].toString() != "son-effect" || ! root["effect"].isObject()) return juce::Result::fail ("This is not a Son effect preset.");
    if (static_cast<int> (root["schemaVersion"]) > schemaVersion) return juce::Result::fail ("This preset was made with a newer version of Son.");
    Reader reader { root };
    EffectSlot slot;
    reader.child ("effect", slot);
    if (slot.type != result.type) return juce::Result::fail (juce::String ("This preset is not for the effect ") + effectInfo (result.type).name + ".");
    result.mix = slot.mix;
    result.values = slot.values;
    return juce::Result::ok();
}

juce::Result saveSynth (const SynthParams& synth, const juce::File& file)
{
    Writer w;
    w.object->setProperty ("format", "son-synth");
    w.object->setProperty ("schemaVersion", schemaVersion);
    auto copy = synth;
    w.child ("synth", copy);
    return replaceFile (file, juce::JSON::toString (var (w.object.get())));
}

juce::Result loadSynth (const juce::File& file, SynthParams& result)
{
    var root;
    if (juce::JSON::parse (file.loadFileAsString(), root).failed() || root["format"].toString() != "son-synth" || ! root["synth"].isObject()) return juce::Result::fail ("This is not a Son synth preset.");
    if (static_cast<int> (root["schemaVersion"]) > schemaVersion) return juce::Result::fail ("This preset was made with a newer version of Son.");
    Reader reader { root };
    SynthParams synth;
    reader.child ("synth", synth);
    result = std::move (synth);
    return juce::Result::ok();
}

juce::Result AudioCollector::operator() (std::string& path)
{
    const auto source = text (path);
    if (source.isEmpty() || source.startsWith ("builtin:")) return juce::Result::ok();
    if (const auto known = places.find (path); known != places.end()) { path = known->second; return juce::Result::ok(); }
    const juce::File sample (source);
    if (! sample.existsAsFile()) return juce::Result::ok();        // keep the original path of a missing file
    auto target = sample;
    if (! sample.isAChildOf (folder))
    {
        const auto audio = folder.getChildFile ("Audio");
        if (const auto r = audio.createDirectory(); r.failed()) return r;
        target = audio.getChildFile (sample.getFileName());
        if (target.existsAsFile() && ! target.hasIdenticalContentTo (sample)) target = target.getNonexistentSibling();
        if (! target.existsAsFile() && ! sample.copyFileTo (target)) return juce::Result::fail ("Could not copy " + sample.getFileName() + " into the project.");
    }
    if (collected != nullptr) (*collected)[path] = target.getFullPathName().toStdString();
    path = places[path] = target.getRelativePathFrom (folder).replaceCharacter ('\\', '/').toStdString();
    return juce::Result::ok();
}

juce::Result save (const Project& project, const juce::File& file, std::map<std::string, std::string>* collected)
{
    const auto folder = file.getParentDirectory();
    if (const auto r = folder.createDirectory(); r.failed()) return r;
    auto portable = project;
    portable.name = file.getFileNameWithoutExtension().toStdString();
    AudioCollector collect (folder, collected);
    for (auto& channel : portable.channels)
        for (std::size_t i = 0; i < 2; ++i)
            if (! soundsOf (*channel)[i]->empty()) if (const auto r = collect (*soundsOf (channel.write())[i]); r.failed()) return r;
    for (auto& clip : portable.clips.write())
        if (const auto r = collect (clip.audio.source); r.failed()) return r;
    for (auto& sound : portable.sounds) if (const auto r = collect (sound.source); r.failed()) return r;

    return replaceFile (file, toJson (portable));
}

juce::Result load (const juce::File& file, Project& result)
{
    if (! file.existsAsFile()) return juce::Result::fail ("File not found: " + file.getFullPathName());
    Project loaded;
    if (const auto r = fromJson (file.loadFileAsString(), loaded); r.failed()) return r;
    const auto folder = file.getParentDirectory();
    for (auto& channel : loaded.channels) for (auto* s : soundsOf (channel.write())) locate (*s, folder);
    for (auto& clip : loaded.clips.write()) locate (clip.audio.source, folder);
    for (auto& sound : loaded.sounds) locate (sound.source, folder);
    result = std::move (loaded);
    return juce::Result::ok();
}

// ---- histories --------------------------------------------------------------

namespace
{
/** The different versions of one kind of thing. A state names those it has by their numbers. */
template <typename T> struct Pool
{
    juce::Array<var> items;
    std::unordered_map<const void*, int> known;                   // by address: states share what an edit did not touch
    std::unordered_map<Id, std::pair<const T*, int>> latest;      // and by content, for what was copied but not changed

    template <typename Make> int add (Id id, const T& item, Make&& make)
    {
        if (const auto it = known.find (&item); it != known.end()) return it->second;
        return known[&item] = addNew (id, item, make);
    }
    /** For items that are never at the same address twice. */
    template <typename Make> int addNew (Id id, const T& item, Make&& make)
    {
        const auto last = latest.find (id);
        const int number = last != latest.end() && *last->second.first == item ? last->second.second : items.size();
        if (number == items.size()) items.add (make (item));
        latest[id] = { &item, number };
        return number;
    }
};

/** "0-41 57 43-99": lists hardly change from state to state, so most are a few runs. */
struct Runs
{
    juce::String text;
    int first = -1, last = -1;
    void add (int n)
    {
        if (first >= 0 && n == last + 1) { last = n; return; }
        flush();
        first = last = n;
    }
    void flush()
    {
        if (first < 0) return;
        if (text.isNotEmpty()) text << " ";
        text << first;
        if (last > first) text << "-" << last;
        first = -1;
    }
    [[nodiscard]] juce::String finish() { flush(); return text; }
};

template <typename T> bool pick (const var& runs, const std::vector<T>& from, std::vector<T>& to)
{
    for (auto& run : juce::StringArray::fromTokens (runs.toString(), " ", {}))
    {
        const int first = run.getIntValue(), last = run.containsChar ('-') ? run.fromFirstOccurrenceOf ("-", false, false).getIntValue() : first;
        if (first < 0 || last < first || last >= static_cast<int> (from.size())) return false;
        to.insert (to.end(), from.begin() + first, from.begin() + last + 1);
    }
    return true;
}

template <typename T> var toVar (T item) { Writer w; describe (w, item); return var (w.object.get()); }

/** Uses the storage of the state before for everything that is the same. */
template <typename T> void share (std::vector<Cow<T>>& now, const std::vector<Cow<T>>& before)
{
    std::unordered_map<Id, const Cow<T>*> old;
    for (auto& x : before) old[x->id] = &x;
    for (auto& x : now) if (const auto it = old.find (x->id); it != old.end() && x == *it->second) x = *it->second;
}
}

juce::Result packStates (const std::vector<Project>& states, const std::function<juce::Result (std::string&)>& place, var& packed)
{
    auto result = juce::Result::ok();
    const auto placed = [&] (std::string& path) { if (result.wasOk()) result = place (path); };
    // Plugin settings can be megabytes, and stay the same while the channel around them changes.
    juce::Array<var> settings;
    std::unordered_map<std::string, int> knownSettings;
    const auto pool = [&] (Cow<std::string>& s)
    {
        if (s->empty()) return;
        const auto [it, isNew] = knownSettings.try_emplace (*s, settings.size());
        if (isNew) settings.add (text (*s));
        s = "@" + std::to_string (it->second);
    };
    const auto store = [&] (PluginRef& r) { pool (r.state); };

    Pool<Channel> channels;
    Pool<MixerTrack> mixer;
    Pool<Pattern> patterns;
    Pool<Clip> clips;
    std::unordered_map<const void*, juce::String> clipLists;
    juce::Array<var> list;
    for (auto& p : states)
    {
        auto rest = p;
        for (auto& s : rest.sounds) placed (s.source);
        const auto state = toVar (std::move (rest));
        auto* o = state.getDynamicObject();
        Runs c, m, n;
        for (auto& x : p.channels) c.add (channels.add (x->id, *x, [&] (Channel item) { for (auto* s : soundsOf (item)) placed (*s); store (item.plugin); for (auto& w : item.synth.waves) pool (w.data); return toVar (std::move (item)); }));
        for (auto& x : p.mixer) m.add (mixer.add (x->id, *x, [&] (MixerTrack item) { for (auto& s : item.slots) store (s.plugin); return toVar (std::move (item)); }));
        for (auto& x : p.patterns) n.add (patterns.add (x->id, *x, [] (const Pattern& item) { return toVar (flatten (item)); }));
        auto& clipList = clipLists[&*p.clips];
        if (clipList.isEmpty() && ! p.clips->empty())
        {
            Runs k;
            for (auto& x : *p.clips) k.add (clips.addNew (x.id, x, [&] (Clip item) { placed (item.audio.source); return toVar (std::move (item)); }));
            clipList = k.finish();
        }
        o->setProperty ("channels", c.finish());
        o->setProperty ("mixer", m.finish());
        o->setProperty ("patterns", n.finish());
        o->setProperty ("clips", clipList);
        list.add (state);
        if (result.failed()) return result;
    }
    auto o = std::make_unique<juce::DynamicObject>();
    o->setProperty ("settings", settings);
    o->setProperty ("channels", channels.items);
    o->setProperty ("mixer", mixer.items);
    o->setProperty ("patterns", patterns.items);
    o->setProperty ("clips", clips.items);
    o->setProperty ("states", list);
    packed = o.release();
    return result;
}

juce::Result unpackStates (const var& packed, const juce::File& folder, std::vector<Project>& result)
{
    const auto damaged = [] { return juce::Result::fail ("The session file is damaged: its history does not fit together."); };
    std::vector<Cow<std::string>> settings;
    if (const auto* all = packed["settings"].getArray()) for (auto& s : *all) settings.emplace_back (s.toString().toStdString());
    bool good = true;
    const auto fetch = [&] (Cow<std::string>& s)
    {
        if (s->empty()) return;
        const auto n = s->front() == '@' ? text (s->substr (1)).getIntValue() : -1;
        if (n < 0 || n >= static_cast<int> (settings.size())) good = false;
        else s = settings[static_cast<std::size_t> (n)];
    };
    const auto restore = [&] (PluginRef& r) { fetch (r.state); };

    Reader reader { packed };
    std::vector<Channel> channels;
    std::vector<MixerTrack> mixer;
    std::vector<FlatPattern> patterns;
    std::vector<Clip> clips;
    reader.list ("channels", channels); reader.list ("mixer", mixer); reader.list ("patterns", patterns); reader.list ("clips", clips);
    for (auto& c : channels) { for (auto* s : soundsOf (c)) locate (*s, folder); restore (c.plugin); for (auto& w : c.synth.waves) fetch (w.data); }
    for (auto& t : mixer) for (auto& s : t.slots) restore (s.plugin);
    for (auto& c : clips) locate (c.audio.source, folder);
    const auto* list = packed["states"].getArray();
    if (! good || list == nullptr || list->isEmpty()) return damaged();

    std::vector<Project> states;
    Id nextId = 1;
    for (auto& state : *list)
    {
        FlatProject flat;
        Reader r { state };
        describe (r, flat.project);
        for (auto& s : flat.project.sounds) locate (s.source, folder);
        if (! pick (state["channels"], channels, flat.channels) || ! pick (state["mixer"], mixer, flat.mixer) || flat.mixer.empty()
            || ! pick (state["patterns"], patterns, flat.patterns) || ! pick (state["clips"], clips, flat.project.clips.write())) return damaged();
        Project p;
        if (const auto assembled = assemble (std::move (flat), p); assembled.failed()) return assembled;
        if (! states.empty())
        {
            const auto& before = states.back();
            share (p.channels, before.channels);
            share (p.mixer, before.mixer);
            share (p.patterns, before.patterns);
            if (p.clips == before.clips) p.clips = before.clips;
        }
        nextId = std::max (nextId, p.nextId);
        states.push_back (std::move (p));
    }
    // An id that any state knows must not come to mean something else.
    for (auto& p : states) p.nextId = nextId;
    result = std::move (states);
    return juce::Result::ok();
}
} // namespace son::projectFile
