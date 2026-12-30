#include "SynthDisplays.h"

namespace son
{
const SynthParams& SynthLink::params() const
{
    static const SynthParams nothing;
    const auto* c = session.project().findChannel (id);
    return c != nullptr ? c->synth : nothing;
}
void SynthLink::edit (const juce::String& what, const std::function<void (SynthParams&)>& change) const
{
    session.store.edit (what.toStdString(), [&] (Project& p) { if (auto* c = p.editChannel (id)) change (c->synth); });
}

juce::Result importWavetable (const SynthLink& synth, int osc, const juce::File& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr || reader->lengthInSamples < 32) return juce::Result::fail ("This file cannot be read as audio.");
    const int length = static_cast<int> (std::min<juce::int64> (reader->lengthInSamples, Wavetable::size * Wavetable::maxFrames * 2));
    juce::AudioBuffer<float> audio (static_cast<int> (reader->numChannels), length);
    if (! reader->read (&audio, 0, length, 0, true, true)) return juce::Result::fail ("This file cannot be read as audio.");
    const std::vector<float> left (audio.getReadPointer (0), audio.getReadPointer (0) + length);
    const auto cycles = cyclesFromAudio (left);
    if (cycles.empty()) return juce::Result::fail ("No cycles were found in this file.");
    synth.edit ("Import wavetable", [&] (SynthParams& p) { p.waves[static_cast<std::size_t> (osc)] = { file.getFileNameWithoutExtension().toStdString(), packCycles (cycles) }; });
    synth.session.setStatus ("wavetable with " + juce::String (cycles.size() / Wavetable::size) + " frames");
    return juce::Result::ok();
}

// ---- Wavetable ------------------------------------------------------------------------------------

WaveDisplay::WaveDisplay (SynthLink s, int which) : synth (s), osc (which)
{
    setTitle ("Osc " + juce::String::charToString (static_cast<juce::juce_wchar> ('A' + which)) + " wave");
    setTooltip ("Click to see the whole table. Drop an audio file here to make a wavetable of it.");
}
WaveDisplay::Look WaveDisplay::current() const
{
    const auto tables = synth.session.synthTables (synth.id);
    const auto at = [&] (int p) { return syn::oscAt (osc, p); };
    return { tables != nullptr ? tables->waves[static_cast<std::size_t> (osc)] : nullptr, synth.now (at (syn::osc::position)), synth.now (at (syn::osc::warp)), synth.params()[at (syn::osc::on)], synth.params().choice (at (syn::osc::warpMode)) };
}
void WaveDisplay::animate() { if (! (current() == shown)) repaint(); }
bool WaveDisplay::isInterestedInFileDrag (const juce::StringArray& files) { return files.size() == 1 && synth.session.isSound (files[0]); }
void WaveDisplay::filesDropped (const juce::StringArray& files, int, int) { if (const auto r = importWavetable (synth, osc, juce::File (files[0])); r.failed()) synth.session.setStatus (r.getErrorMessage()); }

void WaveDisplay::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    drawWell (g, getLocalBounds());
    shown = current();
    if (shown.table == nullptr) return;
    const auto& table = *shown.table;
    const bool on = shown.on > 0.5f;
    const auto mode = static_cast<Warp> (shown.mode);
    const auto r = getLocalBounds().toFloat().reduced (3, 6);
    const int columns = std::max (2, static_cast<int> (r.getWidth() / (deep ? 2 : 1)));
    if (! deep)
    {
        drawGrid (g, getLocalBounds().reduced (1), 8, 4);
        juce::Path line;
        for (int i = 0; i <= columns; ++i)
        {
            const float x = static_cast<float> (i) / static_cast<float> (columns), y = warpedWave (table, shown.position, mode, shown.warp, std::min (x, 0.9999f));
            const juce::Point<float> p (r.getX() + x * r.getWidth(), r.getCentreY() - juce::jlimit (-1.1f, 1.1f, y) * r.getHeight() * 0.46f);
            i == 0 ? line.startNewSubPath (p) : line.lineTo (p);
        }
        auto area = line;
        area.lineTo (r.getRight(), r.getCentreY());
        area.lineTo (r.getX(), r.getCentreY());
        area.closeSubPath();
        drawTrace (g, line, area, { on ? t.accent : t.dim, 1.6f, on ? 0.26f : 0.08f, on });
    }
    else
    {
        // The first frame is in front, the last at the back, up and to the right.
        const int rows = std::min (28, table.frames());
        const float slant = r.getWidth() * 0.22f, rise = r.getHeight() * 0.5f, width = r.getWidth() - slant, height = r.getHeight() * 0.2f;
        const auto row = [&] (float position, bool warped)
        {
            juce::Path line;
            for (int i = 0; i <= columns; ++i)
            {
                const float x = static_cast<float> (i) / static_cast<float> (columns), phase = std::min (x, 0.9999f);
                const float y = warped ? warpedWave (table, position, mode, shown.warp, phase) : table.at (position, phase);
                const juce::Point<float> p (r.getX() + x * width + position * slant, r.getBottom() - height * 1.2f - position * rise - juce::jlimit (-1.1f, 1.1f, y) * height);
                i == 0 ? line.startNewSubPath (p) : line.lineTo (p);
            }
            return line;
        };
        for (int i = rows - 1; i >= 0; --i)
        {
            const float position = rows == 1 ? 0.0f : static_cast<float> (i) / static_cast<float> (rows - 1);
            g.setColour ((on ? t.accent : t.dim).interpolatedWith (t.background, 0.45f + 0.35f * position));
            g.strokePath (row (position, false), juce::PathStrokeType (0.9f));
        }
        drawTrace (g, row (shown.position, true), {}, { on ? t.second : t.dim, 1.8f, 0, on });
    }
    g.setFont (monoFont (5.4f));
    g.setColour (t.dim);
    const int frames = table.frames();
    g.drawText (juce::String (juce::roundToInt (shown.position * static_cast<float> (frames - 1)) + 1) + "/" + juce::String (frames), getLocalBounds().reduced (5, 3), juce::Justification::bottomRight, false);
}

// ---- Sample ------------------------------------------------------------------------------------------

void loadSample (const SynthLink& synth, const std::string& source)
{
    synth.session.samples.forgetMissing();
    synth.edit ("Load sample", [&] (SynthParams& p)
    {
        p.sample = source;
        p[syn::smpAt (syn::smp::mode)] = p.osc (kSampleOsc, syn::osc::on) = 1;
        p[syn::smpAt (syn::smp::start)] = p[syn::smpAt (syn::smp::loopStart)] = 0;
        p[syn::smpAt (syn::smp::end)] = p[syn::smpAt (syn::smp::loopEnd)] = 1;
    });
}

SampleDisplay::SampleDisplay (SynthLink s) : synth (s)
{
    setTitle ("Osc C sample");
    setTooltip ("Drag the lines to set where the sound starts, ends and loops. Drop a sound here to load it.");
}
int SampleDisplay::lineAt (juce::Point<float> p) const
{
    const auto& s = synth.params();
    if (s.sample.empty()) return -1;
    const bool loops = s.choice (syn::smpAt (syn::smp::loop)) != 0, lower = p.y > static_cast<float> (getHeight()) / 2;
    int best = -1;
    float distance = 7;
    // Where two lie on top of each other, the lower half is for the loop.
    for (auto [param, below] : { std::pair { syn::smpAt (syn::smp::start), false }, { syn::smpAt (syn::smp::end), false }, { syn::smpAt (syn::smp::loopStart), true }, { syn::smpAt (syn::smp::loopEnd), true } })
    {
        if (below && ! loops) continue;
        const float d = std::abs (xOf (s[param]) - p.x) + (loops && below != lower ? 3.0f : 0.0f);
        if (d < distance) { distance = d; best = param; }
    }
    return best;
}
void SampleDisplay::mouseMove (const juce::MouseEvent& e)
{
    const int next = lineAt (e.position);
    setMouseCursor (next >= 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
    if (next != hot) { hot = next; repaint(); }
}
void SampleDisplay::mouseDown (const juce::MouseEvent& e)
{
    held = e.mods.isPopupMenu() ? -1 : lineAt (e.position);
    if (held >= 0) synth.begin (juce::String (synthTable()[static_cast<std::size_t> (held)].info.label));
}
void SampleDisplay::mouseDrag (const juce::MouseEvent& e)
{
    if (held < 0) return;
    const auto& info = synthTable()[static_cast<std::size_t> (held)].info;
    float to = juce::jlimit (0.0f, 1.0f, (e.position.x - 2) / static_cast<float> (std::max (1, getWidth() - 4)));
    synth.edit (info.label, [&] (SynthParams& p)
    {
        const auto at = [&] (int k) { return p[syn::smpAt (k)]; };
        // A start stays before its end.
        constexpr float least = 0.001f;
        if (held == syn::smpAt (syn::smp::start)) to = std::min (to, at (syn::smp::end) - least);
        if (held == syn::smpAt (syn::smp::end)) to = std::max (to, at (syn::smp::start) + least);
        if (held == syn::smpAt (syn::smp::loopStart)) to = std::min (to, at (syn::smp::loopEnd) - least);
        if (held == syn::smpAt (syn::smp::loopEnd)) to = std::max (to, at (syn::smp::loopStart) + least);
        p[held] = juce::jlimit (0.0f, 1.0f, to);
    });
    synth.session.setStatus (juce::String (info.label) + "  " + juce::String (to * 100, 1) + "%");
    repaint();
}
void SampleDisplay::mouseUp (const juce::MouseEvent&) { if (std::exchange (held, -1) >= 0) synth.end(); }
void SampleDisplay::animate()
{
    const auto* m = synth.monitor();
    const float next = synth.sounding() ? m->samplePlace.load (std::memory_order_relaxed) : -1.0f;
    if (next != dot || sample().get() != drawn) { dot = next; repaint(); }
}
bool SampleDisplay::isInterestedInFileDrag (const juce::StringArray& files) { return files.size() == 1 && synth.session.isSound (files[0]); }
void SampleDisplay::filesDropped (const juce::StringArray& files, int, int) { loadSample (synth, files[0].toStdString()); }
bool SampleDisplay::isInterestedInDragSource (const SourceDetails& d) { const auto x = Dragged::from (d.description); return x.kind == Dragged::Kind::sound && synth.session.isSound (x.value); }
void SampleDisplay::itemDropped (const SourceDetails& d) { loadSample (synth, Dragged::from (d.description).value.toStdString()); }

void SampleDisplay::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    drawWell (g, getLocalBounds());
    const auto& p = synth.params();
    const auto data = sample();
    drawn = data.get();
    if (data == nullptr || data->size() == 0)
    {
        const bool loading = ! p.sample.empty() && synth.session.samples.status (p.sample) == SampleLibrary::Status::loading;
        drawText (g, p.sample.empty() ? "Drop a sound here" : loading ? "loading" : "This sound is missing", getLocalBounds(), p.sample.empty() || loading ? t.dim : t.warn, juce::Justification::centred);
        return;
    }
    const auto at = [&] (int k) { return p[syn::smpAt (k)]; };
    const bool on = p.on (syn::oscAt (kSampleOsc, syn::osc::on)), loops = p.choice (syn::smpAt (syn::smp::loop)) != 0;
    const float h = static_cast<float> (getHeight()), middle = h / 2, first = at (syn::smp::start), last = at (syn::smp::end);
    if (loops) { g.setColour (t.second.withAlpha (0.14f)); g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xOf (at (syn::smp::loopStart)), 1, xOf (at (syn::smp::loopEnd)), h - 1)); }
    const int width = std::max (1, getWidth() - 4);
    const auto size = static_cast<std::int64_t> (data->size());
    const bool coarse = size / width > 2 * SampleData::peakFrames && ! data->peaks.empty();
    const auto cells = coarse ? static_cast<std::int64_t> (data->peaks.size()) : size;
    for (int x = 0; x < width; ++x)
    {
        const auto from = x * cells / width, to = std::min (cells, std::max (from + 1, (x + 1) * cells / width));
        float low = 0, high = 0;
        for (auto k = from; k < to; ++k)
        {
            const auto i = static_cast<std::size_t> (k);
            low = std::min (low, coarse ? data->peaks[i].low : data->left[i]);
            high = std::max (high, coarse ? data->peaks[i].high : data->left[i]);
        }
        const float share = static_cast<float> (x) / static_cast<float> (width);
        g.setColour (on && share >= first && share <= last ? t.accent : t.dim.withAlpha (0.5f));
        g.fillRect (static_cast<float> (x + 2), middle - std::min (1.0f, high) * h * 0.46f, 1.0f, std::max (1.0f, (std::min (1.0f, high) - std::max (-1.0f, low)) * h * 0.46f));
    }
    const auto line = [&] (int k, juce::Colour c, bool below)
    {
        const float x = xOf (at (k));
        const bool lit = hot == syn::smpAt (k) || held == syn::smpAt (k);
        g.setColour (lit ? t.text : c);
        g.fillRect (x - 0.5f, 1.0f, lit ? 2.0f : 1.0f, h - 2);
        const bool begins = k == syn::smp::start || k == syn::smp::loopStart;
        g.fillRect (begins ? x : x - 6, below ? h - 6 : 1.0f, 6.0f, 5.0f);
    };
    line (syn::smp::start, t.text, false);
    line (syn::smp::end, t.text, false);
    if (loops) { line (syn::smp::loopStart, t.second, true); line (syn::smp::loopEnd, t.second, true); }
    if (dot >= 0) { g.setColour (t.text); g.fillRect (xOf (dot), 1.0f, 1.5f, h - 2); }
}

// ---- Drawn shapes ----------------------------------------------------------------------------------

ShapeEditor::ShapeEditor (SynthLink s, std::function<int()> w) : synth (s), which (std::move (w))
{
    setTitle ("LFO shape");
    setTooltip ("Double-click adds or removes a point. Drag between points to bend the line. Alt leaves the grid. Right-click for ready shapes.");
}
void ShapeEditor::change (const juce::String& what, const std::function<void (SynthShape&)>& f)
{
    synth.edit (what, [&, w = static_cast<std::size_t> (which())] (SynthParams& p) { f (p.shapes.write()[w]); });
}
void ShapeEditor::animate()
{
    const auto next = live != nullptr ? live() : std::nullopt;
    if (next != dot) { dot = next; repaint(); }
}
ShapeEditor::Spot ShapeEditor::spotAt (juce::Point<float> p) const
{
    const auto& points = shape().points;
    Spot best;
    float distance = 9;
    for (std::size_t i = 0; i < points.size(); ++i)
        if (const float d = at (points[i].x, points[i].y).getDistanceFrom (p); d < distance) { distance = d; best.point = static_cast<int> (i); }
    if (best.point >= 0) return best;
    const float x = (p.x - area().getX()) / area().getWidth();
    for (std::size_t i = 0; i + 1 < points.size(); ++i)
        if (x >= points[i].x && x < points[i + 1].x && std::abs (points[i].y - points[i + 1].y) > 0.001f && std::abs (at (x, shape().at (x)).y - p.y) < 16) best.line = static_cast<int> (i);
    return best;
}
ShapePoint ShapeEditor::pointFor (const juce::MouseEvent& e) const
{
    const auto a = area();
    ShapePoint p { juce::jlimit (0.0f, 1.0f, (e.position.x - a.getX()) / a.getWidth()), juce::jlimit (0.0f, 1.0f, (a.getBottom() - e.position.y) / a.getHeight()), 0 };
    if (! e.mods.isAltDown())
    {
        const float grid = static_cast<float> (std::max (1, shape().grid));
        p.x = std::round (p.x * grid) / grid;
        p.y = std::round (p.y * 8) / 8;
    }
    return p;
}
void ShapeEditor::mouseMove (const juce::MouseEvent& e)
{
    if (const auto s = spotAt (e.position); ! (s == hot)) { hot = s; repaint(); }
    setMouseCursor (hot.line >= 0 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
}
void ShapeEditor::mouseDown (const juce::MouseEvent& e)
{
    held = spotAt (e.position);
    if (e.mods.isPopupMenu()) { const auto spot = std::exchange (held, {}); showMenu (spot); return; }
    synth.begin (getTitle());
    if (held.line >= 0) bendFrom = shape().points[static_cast<std::size_t> (held.line)].bend;
}
void ShapeEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (held.point >= 0)
    {
        const auto to = pointFor (e);
        change (getTitle(), [&] (SynthShape& s)
        {
            const auto i = static_cast<std::size_t> (held.point);
            if (i >= s.points.size()) return;
            auto& p = s.points[i];
            p.y = to.y;
            if (i > 0 && i + 1 < s.points.size()) p.x = juce::jlimit (s.points[i - 1].x, s.points[i + 1].x, to.x);       // the ends stay at the ends
        });
    }
    else if (held.line >= 0)
        change (getTitle(), [&] (SynthShape& s)
        {
            const auto i = static_cast<std::size_t> (held.line);
            if (i + 1 >= s.points.size()) return;
            const float up = static_cast<float> (-e.getDistanceFromDragStartY()) / 90.0f;
            s.points[i].bend = juce::jlimit (-1.0f, 1.0f, bendFrom + (s.points[i + 1].y > s.points[i].y ? -up : up));
        });
    repaint();
}
void ShapeEditor::mouseUp (const juce::MouseEvent& e)
{
    held = {};
    if (! e.mods.isPopupMenu()) synth.end();
    repaint();
}
void ShapeEditor::mouseDoubleClick (const juce::MouseEvent& e)
{
    const auto spot = spotAt (e.position);
    const auto to = pointFor (e);
    change (getTitle(), [&] (SynthShape& s)
    {
        if (spot.point >= 0)
        {
            if (spot.point > 0 && spot.point + 1 < static_cast<int> (s.points.size())) s.points.erase (s.points.begin() + spot.point);
            return;
        }
        if (s.points.size() >= 200) return;
        const auto next = std::upper_bound (s.points.begin(), s.points.end(), to.x, [] (float x, const ShapePoint& p) { return x < p.x; });
        s.points.insert (next == s.points.end() ? std::prev (next) : next == s.points.begin() ? std::next (next) : next, to);
    });
    repaint();
}
void ShapeEditor::showMenu (Spot spot)
{
    static SynthShape copied = triangleShape();
    using Points = std::vector<ShapePoint>;
    juce::PopupMenu m;
    const auto add = [&] (const juce::String& name, std::function<void (SynthShape&)> f)
    {
        m.addItem (name, [safe = juce::Component::SafePointer<ShapeEditor> (this), name, f] { if (safe != nullptr) { safe->change (name, f); safe->repaint(); } });
    };
    if (spot.line >= 0) add ("Straighten this line", [i = static_cast<std::size_t> (spot.line)] (SynthShape& s) { if (i < s.points.size()) s.points[i].bend = 0; });
    const auto ready = [&] (const juce::String& name, Points points) { add (name, [points] (SynthShape& s) { s.points = points; }); };
    m.addSectionHeader ("shapes");
    ready ("Triangle", { { 0, 0 }, { 0.5f, 1 }, { 1, 0 } });
    ready ("Ramp up", { { 0, 0 }, { 1, 1 } });
    ready ("Ramp down", { { 0, 1 }, { 1, 0 } });
    ready ("Square", { { 0, 1 }, { 0.5f, 1 }, { 0.5f, 0 }, { 1, 0 } });
    ready ("Pluck", { { 0, 1, -0.6f }, { 1, 0 } });
    ready ("Side-chain", { { 0, 0, -0.4f }, { 0.5f, 1 }, { 1, 1 } });
    Points stairs, gate;
    for (int i = 0; i < 8; ++i)
    {
        const float a = static_cast<float> (i) / 8, b = static_cast<float> (i + 1) / 8;
        stairs.push_back ({ a, static_cast<float> (i) / 7 }); stairs.push_back ({ b, static_cast<float> (i) / 7 });
        for (float x : { a, a + 0.0625f }) gate.push_back ({ x, 1 });
        for (float x : { a + 0.0625f, b }) gate.push_back ({ x, 0 });
    }
    ready ("Stairs", stairs);
    ready ("Gate", gate);
    m.addSeparator();
    add ("Flip upside down", [] (SynthShape& s) { for (auto& p : s.points) p.y = 1 - p.y; });
    add ("Reverse", [] (SynthShape& s)
    {
        Points r;
        for (std::size_t i = s.points.size(); i-- > 0;) r.push_back ({ 1 - s.points[i].x, s.points[i].y, i > 0 ? -s.points[i - 1].bend : 0.0f });
        s.points = std::move (r);
    });
    m.addItem ("Copy", [this_ = juce::Component::SafePointer<ShapeEditor> (this)] { if (this_ != nullptr) copied = this_->shape(); });
    add ("Paste", [] (SynthShape& s) { s = copied; });
    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}
void ShapeEditor::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    drawWell (g, getLocalBounds());
    const auto& s = shape();
    drawGrid (g, area().toNearestInt(), std::max (1, s.grid), 4);
    juce::Path line;
    for (std::size_t i = 0; i < s.points.size(); ++i)
    {
        const auto& p = s.points[i];
        if (i == 0) { line.startNewSubPath (at (p.x, p.y)); continue; }
        const auto& a = s.points[i - 1];
        const int pieces = a.bend == 0 || p.x <= a.x ? 1 : 24;
        for (int k = 1; k <= pieces; ++k)
        {
            const float part = static_cast<float> (k) / static_cast<float> (pieces);
            line.lineTo (at (a.x + (p.x - a.x) * part, a.y + (p.y - a.y) * static_cast<float> (bentLine (part, a.bend))));
        }
    }
    auto fill = line;
    fill.lineTo (at (1, 0));
    fill.lineTo (at (0, 0));
    fill.closeSubPath();
    drawTrace (g, line, fill, { t.second, 1.6f, 0.2f, true });
    for (std::size_t i = 0; i < s.points.size(); ++i)
    {
        const bool lit = static_cast<int> (i) == hot.point || static_cast<int> (i) == held.point;
        const auto box = juce::Rectangle<float> (lit ? 8.0f : 5.0f, lit ? 8.0f : 5.0f).withCentre (at (s.points[i].x, s.points[i].y));
        g.setColour (t.text);
        g.fillEllipse (box);
    }
    if (dot)
    {
        const auto p = at (*dot, s.at (*dot));
        g.setColour (t.text.withAlpha (0.25f));
        g.fillRect (juce::Rectangle<float> (p.x, area().getY(), 1, area().getHeight()));
        g.setColour (t.accent);
        g.fillEllipse (juce::Rectangle<float> (7, 7).withCentre (p));
    }
}

// ---- Filter ------------------------------------------------------------------------------------------

FilterDisplay::FilterDisplay (SynthLink s) : synth (s), engine (std::make_unique<SynthEngine> (48000.0))
{
    setTitle ("Filter response");
    setTooltip ("Drag sideways for the cutoff, up and down for the resonance.");
}
FilterDisplay::Look FilterDisplay::current() const
{
    const auto& p = synth.params();
    return { p[syn::filterOn], p[syn::filterType], synth.now (syn::cutoff), synth.now (syn::resonance), synth.now (syn::filterFat), synth.now (syn::filterMix), static_cast<float> (getWidth()) };
}
void FilterDisplay::animate() { if (current() != shown) repaint(); }
void FilterDisplay::measure()
{
    shown = current();
    SynthParams p;
    p[syn::filterType] = shown[1]; p[syn::cutoff] = shown[2]; p[syn::resonance] = shown[3]; p[syn::filterFat] = shown[4]; p[syn::filterMix] = shown[5];
    std::vector<float> data (std::size_t { 2 } << order, 0.0f);
    engine->filterClick (p, data.data(), 1 << order);
    fft.performFrequencyOnlyForwardTransform (data.data(), true);
    decibels.resize (static_cast<std::size_t> (std::max (2, getWidth() - 2)));
    for (std::size_t i = 0; i < decibels.size(); ++i)
    {
        const float hz = 20.0f * std::pow (1000.0f, static_cast<float> (i) / static_cast<float> (decibels.size() - 1)), bin = hz * static_cast<float> (1 << order) / 48000.0f;
        const auto k = static_cast<std::size_t> (bin);
        const float a = data[k], b = data[k + 1];
        decibels[i] = juce::Decibels::gainToDecibels (a + (b - a) * (bin - static_cast<float> (k)), -100.0f);
    }
}
void FilterDisplay::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    drawWell (g, getLocalBounds());
    drawGrid (g, getLocalBounds().reduced (1), 6, 4);
    if (current() != shown || decibels.empty()) measure();
    const bool on = shown[0] > 0.5f;
    const float height = static_cast<float> (getHeight()), width = static_cast<float> (getWidth());
    juce::Path line;
    const auto type = static_cast<SynthFilter> (juce::roundToInt (shown[1]));
    const bool plain = type != SynthFilter::ringMod && type != SynthFilter::sampleHold;      // these two have no response: they make new frequencies
    for (std::size_t i = 0; i < decibels.size(); ++i)
    {
        const float y = juce::jmap (juce::jlimit (-42.0f, 26.0f, plain ? decibels[i] : 0.0f), -42.0f, 26.0f, height - 2, 2.0f);
        i == 0 ? line.startNewSubPath (1.0f, y) : line.lineTo (static_cast<float> (i) + 1.0f, y);
    }
    auto area = line;
    area.lineTo (width - 1, height - 1);
    area.lineTo (1, height - 1);
    area.closeSubPath();
    drawTrace (g, line, area, { on ? t.accent : t.dim, 1.6f, on ? 0.24f : 0.08f, on });
    const float x = 1 + (width - 2) * std::log (shown[2] / 20.0f) / std::log (1000.0f);
    g.setColour (t.text.withAlpha (on ? 0.45f : 0.15f));
    g.fillRect (juce::Rectangle<float> (x, 2, 1, height - 4));
}
void FilterDisplay::mouseDown (const juce::MouseEvent&)
{
    synth.begin ("Filter");
    cutoffFrom = synth.params()[syn::cutoff];
    resonanceFrom = synth.params()[syn::resonance];
}
void FilterDisplay::mouseDrag (const juce::MouseEvent& e)
{
    const float x = static_cast<float> (e.getDistanceFromDragStartX()) / static_cast<float> (getWidth()), y = static_cast<float> (-e.getDistanceFromDragStartY()) / static_cast<float> (getHeight());
    synth.edit ("Filter", [&] (SynthParams& p)
    {
        p[syn::cutoff] = juce::jlimit (20.0f, 20000.0f, cutoffFrom * std::pow (1000.0f, x));
        p[syn::resonance] = juce::jlimit (0.0f, 1.0f, resonanceFrom + y);
    });
}

// ---- Keys and wheels ----------------------------------------------------------------------------------

namespace { constexpr bool isBlack (int pitch) { const int k = pitch % 12; return k == 1 || k == 3 || k == 6 || k == 8 || k == 10; } }

SynthKeyboard::SynthKeyboard (SynthLink s) : synth (s) { setTitle ("Keyboard"); }
juce::Rectangle<float> SynthKeyboard::keyArea (int pitch) const
{
    constexpr std::array<float, 12> place { 0, 0.68f, 1, 1.78f, 2, 3, 3.64f, 4, 4.72f, 5, 5.8f, 6 };
    const float white = static_cast<float> (getWidth()) / static_cast<float> (octaves * 7), h = static_cast<float> (getHeight());
    const float x = (static_cast<float> ((pitch - lowest) / 12 * 7) + place[static_cast<std::size_t> (pitch % 12)]) * white;
    return isBlack (pitch) ? juce::Rectangle<float> (x, 0, white * 0.58f, h * 0.62f) : juce::Rectangle<float> (x, 0, white, h);
}
int SynthKeyboard::keyAt (juce::Point<float> p) const
{
    for (bool black : { true, false })
        for (int k = lowest; k < lowest + octaves * 12; ++k) if (isBlack (k) == black && keyArea (k).contains (p)) return k;
    return -1;
}
void SynthKeyboard::press (int pitch, float velocity)
{
    if (pressed >= 0) synth.session.noteOff (pressed);
    pressed = pitch;
    if (pitch >= 0) synth.session.noteOn (pitch, velocity);
    repaint();
}
void SynthKeyboard::animate()
{
    const auto* m = synth.monitor();
    const int now = synth.sounding() ? juce::roundToInt (m->note.load (std::memory_order_relaxed) * 127) : -1;
    if (std::exchange (sounding, now) != now) repaint();
}
void SynthKeyboard::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    const auto white = t.text.interpolatedWith (t.panel, 0.12f);
    for (bool black : { false, true })
        for (int k = lowest; k < lowest + octaves * 12; ++k)
        {
            if (isBlack (k) != black) continue;
            const auto r = keyArea (k).reduced (black ? 0.0f : 0.5f, 0.0f);
            g.setColour (k == pressed || k == sounding ? t.accent : black ? t.background : white);
            g.fillRect (r);
            if (black) { g.setColour (t.line); g.drawRect (r, 1.0f); }
            if (k % 12 == 0)
            {
                g.setFont (monoFont (5.4f));
                g.setColour (t.background.withAlpha (0.75f));
                g.drawText ("C" + juce::String (k / 12 - 1), r.withTrimmedTop (r.getHeight() - 13), juce::Justification::centred, false);
            }
        }
}

SynthWheel::SynthWheel (SynthLink s, bool pitch) : synth (s), bends (pitch) { setTitle (pitch ? "Pitch wheel" : "Modulation wheel"); setTooltip (getTitle()); }
void SynthWheel::set (float v) { bends ? synth.session.bendWheel (v) : synth.session.modulationWheel (v); shown = v; repaint(); }
void SynthWheel::mouseDrag (const juce::MouseEvent& e)
{
    const float share = juce::jlimit (0.0f, 1.0f, 1.0f - (e.position.y - 8) / static_cast<float> (getHeight() - 16));
    set (bends ? share * 2 - 1 : share);
}
void SynthWheel::mouseUp (const juce::MouseEvent&) { if (bends) set (0); }
void SynthWheel::animate()
{
    const auto* m = synth.monitor();
    if (m == nullptr || isMouseButtonDown()) return;
    const float now = (bends ? m->bend : m->wheel).load (std::memory_order_relaxed);
    if (std::exchange (shown, now) != now) repaint();
}
void SynthWheel::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    drawWell (g, getLocalBounds());
    const auto r = getLocalBounds().reduced (3);
    g.setColour (t.line);
    for (int y = r.getY() + 4; y < r.getBottom(); y += 5) g.fillRect (r.getX() + 2, y, r.getWidth() - 4, 1);
    const float share = bends ? 0.5f + 0.5f * shown : shown;
    const int y = r.getBottom() - 5 - juce::roundToInt (share * static_cast<float> (r.getHeight() - 10));
    drawThumb (g, { r.getX(), y - 5, r.getWidth(), 10 }, bends ? t.second : t.accent);
}
} // namespace son
