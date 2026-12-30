#include "CurveEditor.h"

namespace son
{
namespace
{
juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
constexpr int kMargin = 7;
}

juce::PopupMenu automationMenu (const Session& s, const AutomationTarget& current, std::function<void (const AutomationTarget&)> choose)
{
    const auto parameters = [&] (Id owner)
    {
        juce::PopupMenu m;
        const auto targets = s.targetsOf (owner);
        const auto add = [&] (juce::PopupMenu& to, const AutomationTarget& t) { if (const auto info = s.findTarget (t)) to.addItem (utf8 (info->label), true, t == current, [choose, t] { choose (t); }); };
        if (const auto* c = s.project().findChannel (owner); c != nullptr && c->type == ChannelType::synth)
        {
            // The synth's controls by the part of its window they are in.
            juce::PopupMenu part;
            std::string group;
            const auto close = [&] { if (part.getNumItems() > 0) m.addSubMenu (utf8 (group), part); part.clear(); };
            for (auto& t : targets)
            {
                const int i = synthIndex (t.param);
                if (i < 0) { add (m, t); continue; }
                const auto& info = synthTable()[static_cast<std::size_t> (i)];
                if (info.group != group) { close(); group = info.group; }
                part.addItem (info.info.label, true, t == current, [choose, t] { choose (t); });
            }
            close();
            return m;
        }
        constexpr std::size_t most = 40;                 // some plugins have thousands
        if (targets.size() <= most) { for (auto& t : targets) add (m, t); return m; }
        for (std::size_t i = 0; i < targets.size(); i += most)
        {
            juce::PopupMenu part;
            const auto end = std::min (targets.size(), i + most);
            for (auto k = i; k < end; ++k) add (part, targets[k]);
            m.addSubMenu (juce::String (i + 1) + " to " + juce::String (end), part);
        }
        return m;
    };
    juce::PopupMenu m;
    const auto& p = s.project();
    m.addSectionHeader ("channels");
    for (auto& c : p.channels) m.addSubMenu (utf8 (c->name), parameters (c->id));
    m.addSectionHeader ("mixer");
    for (auto& t : p.mixer)
    {
        auto track = parameters (t->id);
        bool first = true;
        for (auto& slot : t->slots)
        {
            if (slot.type == EffectType::none) continue;
            if (std::exchange (first, false)) track.addSeparator();
            track.addSubMenu (slot.type == EffectType::plugin ? utf8 (slot.plugin.name) : juce::String (effectInfo (slot.type).name), parameters (slot.id));
        }
        m.addSubMenu (utf8 (t->name), track);
    }
    return m;
}

juce::String formatPosition (const TargetInfo& t, float position)
{
    return t.plugin != nullptr ? t.plugin->parameterText (t.parameter, position) : formatValue (t.range, ParamScale (t.range).value (position));
}

// ---- Curve ----------------------------------------------------------------

CurveEditor::CurveEditor (Session& s, Axis a) : session (s), axis (std::move (a))
{
    setTitle ("Automation curve");
    setWantsKeyboardFocus (true);
    setOpaque (true);
}

const Clip* CurveEditor::clip() const
{
    for (auto& c : *session.project().clips) if (c.id == id && c.isAutomation()) return &c;
    return nullptr;
}

void CurveEditor::setClip (Id clipId)
{
    if (id != clipId) { active.reset(); held = hot = {}; }
    id = clipId;
    const auto* c = clip();
    if (active && (c == nullptr || *active >= c->automation->points.size())) active.reset();
    repaint();
}

void CurveEditor::change (const char* name, const std::function<void (AutomationPoints&)>& edit)
{
    session.store.edit (name, [&] (Project& p) { for (auto& c : p.clips.write()) if (c.id == id && c.isAutomation()) edit (c.automation.write().points); });
}

float CurveEditor::valueAt (int y) const { return juce::jlimit (0.0f, 1.0f, 1.0f - static_cast<float> (y - kMargin) / static_cast<float> (std::max (1, getHeight() - 2 * kMargin - 1))); }
int CurveEditor::yFor (float v) const { return kMargin + juce::roundToInt ((1.0f - v) * static_cast<float> (getHeight() - 2 * kMargin - 1)); }

Tick CurveEditor::snapped (Tick t, const juce::ModifierKeys& mods) const { return mods.isAltDown() ? t : roundTo (t, std::min (axis.snap(), kStepTicks)); }

Tick CurveEditor::originAt (const Clip& c, double songTick) const
{
    const Tick origin = c.start - c.offset, loop = c.automation->loop;
    return loop > 0 ? origin + static_cast<Tick> (std::floor ((songTick - static_cast<double> (origin)) / static_cast<double> (loop))) * loop : origin;
}

void CurveEditor::eachPass (const Clip& c, const std::function<void (Tick, Tick, Tick)>& fn) const
{
    const Tick loop = c.automation->loop, last = std::min (c.end(), static_cast<Tick> (axis.tickAt (getWidth())) + 1);
    if (loop == 0) { fn (c.start - c.offset, c.start, c.end()); return; }
    if (axis.xAt (static_cast<double> (loop)) - axis.xAt (0) < 4) return;                  // too small to show or to hit
    for (Tick origin = originAt (c, std::max (static_cast<double> (c.start), axis.tickAt (0))); origin < last; origin += loop) fn (origin, std::max (c.start, origin), std::min (c.end(), origin + loop));
}

juce::Point<int> CurveEditor::pointAt (Tick origin, const AutomationPoint& p) const { return { axis.xAt (static_cast<double> (origin + p.at)), yFor (p.value) }; }

std::optional<juce::Point<int>> CurveEditor::handleAt (Tick origin, const AutomationPoints& points, std::size_t i) const
{
    if (i + 1 >= points.size()) return {};
    const auto &a = points[i], &b = points[i + 1];
    const auto from = pointAt (origin, a), to = pointAt (origin, b);
    if (a.hold || a.value == b.value || to.x - from.x < 24) return {};
    return juce::Point<int> ((from.x + to.x) / 2, yFor (a.value + (b.value - a.value) * static_cast<float> (bentLine (0.5, a.bend))));
}

CurveEditor::Spot CurveEditor::spotAt (juce::Point<int> where) const
{
    const auto* c = clip();
    if (c == nullptr) return {};
    Spot best;
    int nearest = 9 * 9;
    const auto& points = c->automation->points;
    eachPass (*c, [&] (Tick origin, Tick from, Tick to)
    {
        const auto consider = [&] (juce::Point<int> p, Part part, std::size_t i, int handicap)
        {
            const int d = p.getDistanceSquaredFrom (where) + handicap;
            if (d < nearest) { nearest = d; best = { part, i, origin }; }
        };
        for (std::size_t i = 0; i < points.size(); ++i)
        {
            const Tick at = origin + points[i].at;
            if (at >= from && at <= to) consider (pointAt (origin, points[i]), Part::point, i, 0);
            if (const auto h = handleAt (origin, points, i); h && h->x >= axis.xAt (static_cast<double> (from)) && h->x <= axis.xAt (static_cast<double> (to))) consider (*h, Part::bend, i, 8);
        }
    });
    return best;
}

void CurveEditor::hover (juce::Point<int> p)
{
    const auto* c = clip();
    if (c == nullptr || ! onHover) return;
    const auto info = session.findTarget (c->automation->target);
    const auto spot = drag == Drag::edit ? held : spotAt (p);
    const auto& points = c->automation->points;
    const bool onPoint = spot.part == Part::point && spot.index < points.size();
    const Tick at = onPoint ? spot.origin + points[spot.index].at : static_cast<Tick> (std::max (0.0, axis.tickAt (p.x)));
    const float value = onPoint ? points[spot.index].value : drag == Drag::none ? curveValue (*c->automation, static_cast<double> (at - c->start + c->offset)) : valueAt (p.y);
    if (! onPoint && (at < c->start || at >= c->end())) { onHover ({}); return; }
    onHover ((info ? formatPosition (*info, value) : formatPercent (value)) + " at " + juce::String (formatPosition (at, session.project().timeSignature)));
}

void CurveEditor::mouseMove (const juce::MouseEvent& e)
{
    const auto spot = spotAt (e.getPosition());
    setMouseCursor (drawing ? juce::MouseCursor::CrosshairCursor : spot.part == Part::point ? juce::MouseCursor::PointingHandCursor : spot.part == Part::bend ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
    if (spot != hot) { hot = spot; repaint(); }
    hover (e.getPosition());
}

void CurveEditor::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    const auto* c = clip();
    if (c == nullptr || e.mods.isMiddleButtonDown()) return;
    const auto p = e.getPosition();
    const double at = axis.tickAt (p.x);
    const bool inside = at >= static_cast<double> (c->start) && at < static_cast<double> (c->end());
    auto spot = spotAt (p);
    if (e.mods.isPopupMenu())
    {
        if (spot.part == Part::none && inside)
        {
            // The line under the mouse belongs to the point before it.
            const Tick origin = originAt (*c, at);
            const auto& points = c->automation->points;
            for (std::size_t i = 0; i + 1 < points.size(); ++i) if (static_cast<double> (origin + points[i].at) <= at && at < static_cast<double> (origin + points[i + 1].at)) spot = { Part::bend, i, origin };
        }
        if (spot.part != Part::none) showMenu (spot);
        return;
    }
    if (drawing)
    {
        if (! inside) return;
        session.store.beginGesture ("Draw automation");
        drag = Drag::stroke;
        active.reset();
        held = { Part::none, 0, originAt (*c, at) };
        strokeAt = strokeFrom = strokeTo = static_cast<Tick> (at) - held.origin;
        strokeValue = valueAt (p.y);
        change ("Draw automation", [&] (AutomationPoints& x) { drawLine (x, strokeAt, strokeValue, strokeAt, strokeValue); });
        hover (p);
        return;
    }
    if (spot.part == Part::none)
    {
        if (! inside) return;
        const Tick origin = originAt (*c, at), loop = c->automation->loop;
        const Tick to = juce::jlimit (c->start, c->end(), snapped (static_cast<Tick> (at), e.mods)) - origin;
        session.store.beginGesture ("Add point");
        std::size_t index = 0;
        change ("Add point", [&] (AutomationPoints& x) { index = addPoint (x, loop > 0 ? std::min (to, loop) : to, valueAt (p.y)); });
        spot = { Part::point, index, origin };
    }
    else session.store.beginGesture (spot.part == Part::point ? "Move point" : "Bend line");
    drag = Drag::edit;
    held = hot = spot;
    active = spot.index;
    original = clip()->automation->points;
    grab = spot.part == Part::point ? p - pointAt (spot.origin, original[spot.index]) : juce::Point<int>();
    hover (p);
    repaint();
}

void CurveEditor::mouseDrag (const juce::MouseEvent& e)
{
    const auto* c = clip();
    if (c == nullptr || drag == Drag::none) return;
    auto p = e.getPosition();
    const Tick loop = c->automation->loop;
    if (drag == Drag::stroke)
    {
        const Tick low = std::max (c->start - held.origin, Tick { 0 }), high = loop > 0 ? std::min (loop, c->end() - held.origin) : c->end() - held.origin;
        const Tick to = juce::jlimit (low, high, static_cast<Tick> (std::max (0.0, axis.tickAt (p.x))) - held.origin);
        const float value = valueAt (p.y);
        change ("Draw automation", [&] (AutomationPoints& x) { drawLine (x, strokeAt, strokeValue, to, value); });
        strokeAt = to;
        strokeValue = value;
        strokeFrom = std::min (strokeFrom, to);
        strokeTo = std::max (strokeTo, to);
    }
    else if (e.mouseWasDraggedSinceMouseDown() || e.getDistanceFromDragStart() >= 2)
    {
        p -= grab;
        float value = valueAt (p.y);
        if (held.part == Part::point)
        {
            const auto& from = original[held.index];
            if (e.mods.isShiftDown()) value = juce::jlimit (0.0f, 1.0f, from.value + (value - from.value) * 0.1f);
            // Straight up and down leaves the time alone, so a point off the grid is not pulled onto it.
            const Tick to = std::abs (e.getDistanceFromDragStartX()) < 3 ? from.at : snapped (static_cast<Tick> (std::max (0.0, axis.tickAt (p.x))), e.mods) - held.origin;
            change ("Move point", [&] (AutomationPoints& x) { x = original; movePoint (x, held.index, loop > 0 ? std::min (to, loop) : to, value); });
        }
        else change ("Bend line", [&] (AutomationPoints& x) { x = original; bendThrough (x, held.index, value); });
    }
    hover (e.getPosition());
}

void CurveEditor::mouseUp (const juce::MouseEvent& e)
{
    const auto was = std::exchange (drag, Drag::none);
    if (was == Drag::none) return;
    if (was == Drag::stroke) change ("Draw automation", [this] (AutomationPoints& x) { simplify (x, strokeFrom, strokeTo, 0.012f); });
    session.store.endGesture();
    hover (e.getPosition());
    repaint();
}

void CurveEditor::mouseDoubleClick (const juce::MouseEvent& e)
{
    const auto spot = spotAt (e.getPosition());
    if (! drawing && spot.part == Part::bend) change ("Straight line", [&] (AutomationPoints& x) { x[spot.index].bend = 0; });
}

bool CurveEditor::keyPressed (const juce::KeyPress& key)
{
    const auto* c = clip();
    if (c == nullptr || ! active || *active >= c->automation->points.size()) return false;
    const auto i = *active;
    const auto point = c->automation->points[i];
    const Tick step = std::min (axis.snap(), kStepTicks), loop = c->automation->loop;
    const auto move = [&] (Tick ticks, float value) { change ("Move point", [&] (AutomationPoints& x) { movePoint (x, i, loop > 0 ? std::min (loop, point.at + ticks) : point.at + ticks, point.value + value); }); return true; };
    const float fine = key.getModifiers().isShiftDown() ? 0.001f : 0.01f;
    if (key.isKeyCode (juce::KeyPress::deleteKey) || key.isKeyCode (juce::KeyPress::backspaceKey))
    {
        if (c->automation->points.size() < 2) { session.setStatus ("a curve keeps its last point; delete the clip to remove it all"); return true; }
        active.reset();
        change ("Delete point", [&] (AutomationPoints& x) { removePoint (x, i); });
        return true;
    }
    if (key.getModifiers().isCommandDown()) return false;
    if (key.isKeyCode (juce::KeyPress::leftKey)) return move (-step, 0);
    if (key.isKeyCode (juce::KeyPress::rightKey)) return move (step, 0);
    if (key.isKeyCode (juce::KeyPress::upKey)) return move (0, fine);
    if (key.isKeyCode (juce::KeyPress::downKey)) return move (0, -fine);
    return false;
}

void CurveEditor::showMenu (Spot spot)
{
    const auto* c = clip();
    if (c == nullptr) return;
    const auto& points = c->automation->points;
    const auto point = points[spot.index];
    const bool isPoint = spot.part == Part::point, line = spot.index + 1 < points.size();
    if (isPoint) active = spot.index;
    repaint();
    const auto edit = [safe = juce::Component::SafePointer<CurveEditor> (this), clipId = id, i = spot.index] (const char* name, std::function<void (AutomationPoints&, std::size_t)> fn)
    {
        return [safe, clipId, i, name, fn] { if (safe != nullptr && safe->id == clipId) safe->change (name, [&] (AutomationPoints& x) { if (i < x.size()) fn (x, i); }); };
    };
    juce::PopupMenu m;
    if (isPoint)
    {
        const auto info = session.findTarget (c->automation->target);
        if (info && info->plugin == nullptr)
        {
            const auto range = info->range;
            const bool percent = range.unit == Unit::percent || range.unit == Unit::pan, gain = range.unit == Unit::gain;
            const double now = ParamScale (range).value (point.value);
            const auto shown = gain ? juce::String (juce::Decibels::gainToDecibels (now), 1) : juce::String (percent ? now * 100.0 : now, 2);
            m.addItem ("Set value...", [edit, range, percent, gain, shown]
            {
                askForText (juce::String (range.label) + (gain ? " in dB" : range.unit == Unit::pan ? ", -100 is left and 100 is right" : percent ? " in percent" : range.unit == Unit::hertz ? " in Hz" : range.unit == Unit::choice ? ", counting from 0" : ""), shown, [=] (const juce::String& text)
                {
                    const double v = text.getDoubleValue();
                    const auto value = static_cast<float> (gain ? juce::Decibels::decibelsToGain (v) : percent ? v / 100.0 : v);
                    edit ("Set value", [=] (AutomationPoints& x, std::size_t i) { x[i].value = ParamScale (range).position (value); })();
                });
            });
        }
        else m.addItem ("Set value...", [edit, shown = juce::String (point.value * 100.0f, 2)]
        {
            askForText ("Position of the control in percent", shown, [=] (const juce::String& text) { edit ("Set value", [v = text.getFloatValue()] (AutomationPoints& x, std::size_t i) { x[i].value = juce::jlimit (0.0f, 1.0f, v / 100.0f); })(); });
        });
        m.addSeparator();
    }
    if (line)
    {
        m.addSectionHeader ("to the next point");
        m.addItem ("Straight line", true, ! point.hold && point.bend == 0, edit ("Straight line", [] (AutomationPoints& x, std::size_t i) { x[i].hold = false; x[i].bend = 0; }));
        m.addItem ("Curve, changing late", true, ! point.hold && point.bend > 0, edit ("Curved line", [] (AutomationPoints& x, std::size_t i) { x[i].hold = false; x[i].bend = 0.35f; }));
        m.addItem ("Curve, changing early", true, ! point.hold && point.bend < 0, edit ("Curved line", [] (AutomationPoints& x, std::size_t i) { x[i].hold = false; x[i].bend = -0.35f; }));
        m.addItem ("Step: hold, then jump", true, point.hold, edit ("Step", [] (AutomationPoints& x, std::size_t i) { x[i].hold = true; }));
        m.addSeparator();
        m.addItem ("All lines straight", edit ("Straight lines", [] (AutomationPoints& x, std::size_t) { for (auto& p : x) { p.hold = false; p.bend = 0; } }));
        m.addItem ("All steps", edit ("Steps", [] (AutomationPoints& x, std::size_t) { for (auto& p : x) p.hold = true; }));
    }
    if (isPoint) { m.addSeparator(); m.addItem ("Delete point", points.size() > 1, false, edit ("Delete point", [] (AutomationPoints& x, std::size_t i) { removePoint (x, i); })); }
    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}

void CurveEditor::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    g.fillAll (t.background);
    const auto* c = clip();
    if (c == nullptr) return;
    const auto sig = session.project().timeSignature;
    const auto x = [&] (Tick at) { return axis.xAt (static_cast<double> (at)); };
    const juce::Rectangle<int> body (x (c->start), 0, x (c->end()) - x (c->start), getHeight());
    g.setColour (t.panel);
    g.fillRect (body);

    Tick fine = kStepTicks;
    while (x (fine) - x (0) < 9) fine = fine < sig.barTicks() ? std::min (fine * 2, sig.barTicks()) : fine * 2;
    for (Tick at = floorTo (static_cast<Tick> (std::max (0.0, axis.tickAt (0))), fine); x (at) < getWidth(); at += fine)
    {
        g.setColour (t.line.withAlpha (at % sig.barTicks() == 0 ? 0.6f : 0.25f));
        g.fillRect (x (at), 0, 1, getHeight());
    }
    g.setColour (t.line.withAlpha (0.5f));
    for (float v : { 0.0f, 0.5f, 1.0f }) g.fillRect (0, yFor (v), getWidth(), 1);

    const auto& curve = *c->automation;
    if (const auto info = session.findTarget (curve.target))
    {
        // Where the control itself stands.
        g.setColour (t.dim);
        const int y = yFor (ParamScale (info->range).position (info->value));
        for (int at = 0; at < getWidth(); at += 8) g.fillRect (at, y, 3, 1);
    }
    const auto colour = c->muted ? t.dim : t.clip (curve.colour);
    const int from = std::max (0, body.getX()), to = std::min (getWidth(), body.getRight());
    juce::RectangleList<float> line, fill;
    int previous = -1;
    for (int px = from; px < to; ++px)
    {
        const int y = yFor (curveValue (curve, axis.tickAt (px) - static_cast<double> (c->start - c->offset)));
        const int top = previous < 0 ? y : std::min (y, previous), bottom = previous < 0 ? y : std::max (y, previous);
        line.addWithoutMerging (juce::Rectangle<int> (px, top, 1, bottom - top + 2).toFloat());
        fill.addWithoutMerging (juce::Rectangle<int> (px, y, 1, getHeight() - y).toFloat());
        previous = y;
    }
    // Under the line the light falls off in characters.
    Characters near, far;
    for (int cx = from / kCharW * kCharW; cx < to; cx += kCharW)
    {
        if (cx < from) continue;
        const int y = yFor (curveValue (curve, axis.tickAt (cx + 3) - static_cast<double> (c->start - c->offset)));
        for (int cy = (y / kCharH + 1) * kCharH; cy + kCharH <= getHeight(); cy += kCharH)
        {
            const float light = 0.5f - static_cast<float> (cy - y) / 130.0f;
            if (light < 0.06f) break;
            (light > 0.3f ? near : far).add (glyphFor (light, scramble (cx, cy, 5)), cx, cy);
        }
    }
    far.draw (g, t.second.withAlpha (0.55f));
    near.draw (g, colour.withMultipliedAlpha (0.5f));
    g.setColour (glowOf (colour).withAlpha (0.12f));
    g.fillRectList (fill);
    g.setColour (colour);
    g.fillRectList (line);
    g.fillRect (body.getX(), 0, 1, getHeight());
    g.fillRect (body.getRight() - 1, 0, 1, getHeight());

    eachPass (*c, [&] (Tick origin, Tick first, Tick last)
    {
        if (curve.loop > 0 && origin > c->start) { g.setColour (t.second.withAlpha (0.6f)); g.fillRect (x (origin), 0, 1, getHeight()); }
        for (std::size_t i = 0; i < curve.points.size(); ++i)
        {
            const Tick at = origin + curve.points[i].at;
            const bool isHot = hot.index == i && hot.origin == origin;
            if (const auto h = handleAt (origin, curve.points, i); h && h->x >= x (first) && h->x <= x (last))
            {
                g.setColour (isHot && hot.part == Part::bend ? t.accent : colour);
                g.drawRect (juce::Rectangle<int> (6, 6).withCentre (*h));
            }
            if (at < first || at > last) continue;
            const bool chosen = active == i;
            const int size = chosen || (isHot && hot.part == Part::point) ? 10 : 7;
            g.setColour (chosen && hasKeyboardFocus (false) ? t.accent : t.text);
            g.fillRect (juce::Rectangle<int> (size, size).withCentre (pointAt (origin, curve.points[i])));
        }
    });
}

// ---- Strip ----------------------------------------------------------------

AutomationStrip::AutomationStrip (Session& s, CurveEditor::Axis axis, int labelWidth, int rightMargin)
    : session (s), left (labelWidth), right (rightMargin),
      target ("", "What the clip automates", [this]
      {
          const auto* c = editor.clip();
          if (c != nullptr) automationMenu (session, c->automation->target, [safe = juce::Component::SafePointer<AutomationStrip> (this)] (const AutomationTarget& t) { if (safe != nullptr) safe->retarget (t); })
              .showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target));
      }),
      loop ("LOOP OFF", "Repeat the curve", [this] { loopMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (loop)); }),
      pen ("FREEHAND", "Draw the curve freehand", [this] { editor.drawing = ! editor.drawing; pen.setToggleState (editor.drawing, juce::dontSendNotification); }),
      editor (s, std::move (axis))
{
    loop.onColour = pen.onColour = [] { return Theme::get().accent; };
    for (auto* c : std::initializer_list<juce::Component*> { &target, &loop, &pen, &editor }) addAndMakeVisible (c);
    editor.onHover = [this] (const juce::String& text) { if (text != hovered) { hovered = text; repaint (0, 0, left, getHeight()); } };
}

void AutomationStrip::setClip (Id id) { editor.setClip (id); refresh(); }

void AutomationStrip::refresh()
{
    const auto* c = editor.clip();
    if (c == nullptr) return;
    const auto info = session.findTarget (c->automation->target);
    const auto name = info ? utf8 (info->owner + " " + info->label) : "missing: " + utf8 (c->automation->name);
    const int room = (left - 14) / kCellW - 2;
    target.setText (name.length() > room ? name.substring (0, std::max (1, room - 2)) + ".." : name);
    target.setTooltip (name);
    const Tick bar = session.project().timeSignature.barTicks(), length = c->automation->loop;
    loop.setToggleState (length > 0, juce::dontSendNotification);
    loop.setText (length == 0 ? juce::String ("LOOP OFF") : length % bar == 0 ? "LOOP " + juce::String (length / bar) + (length == bar ? " BAR" : " BARS") : "LOOP " + juce::String (static_cast<double> (length) / static_cast<double> (kPPQ), 2) + " BEATS");
    resized();
    repaint();
}

void AutomationStrip::retarget (const AutomationTarget& t)
{
    const auto info = session.findTarget (t);
    const auto* c = editor.clip();
    if (! info || c == nullptr) return;
    session.store.edit ("Automate something else", [&, id = c->id] (Project& p)
    {
        for (auto& x : p.clips.write()) if (x.id == id) { auto& a = x.automation.write(); a.target = t; a.name = info->owner + " " + info->label; }
    });
}

juce::PopupMenu AutomationStrip::loopMenu()
{
    juce::PopupMenu m;
    const auto* c = editor.clip();
    if (c == nullptr) return m;
    const Tick bar = session.project().timeSignature.barTicks(), beat = session.project().timeSignature.beatTicks(), now = c->automation->loop;
    const auto add = [&] (const char* name, Tick length)
    {
        m.addItem (name, true, now == length, [&s = session, id = c->id, length] { s.store.edit ("Loop automation", [&] (Project& p)
        {
            for (auto& x : p.clips.write()) if (x.id == id) { x.automation.write().loop = length; if (length > 0) x.offset %= length; }
        }); });
    };
    m.addSectionHeader ("start the curve again after");
    add ("Never", 0);
    add ("Half a beat", beat / 2);
    add ("1 beat", beat);
    add ("2 beats", beat * 2);
    add ("1 bar", bar);
    add ("2 bars", bar * 2);
    add ("4 bars", bar * 4);
    add ("8 bars", bar * 8);
    return m;
}

void AutomationStrip::resized()
{
    auto r = getLocalBounds().withTrimmedTop (1);
    r.removeFromRight (right);
    auto side = r.removeFromLeft (left).reduced (4, 3);
    target.setBounds (side.removeFromTop (24).withWidth (std::min (side.getWidth(), target.idealWidth())));
    loop.setBounds (side.removeFromTop (24).withWidth (std::min (side.getWidth(), loop.idealWidth())));
    pen.setBounds (side.removeFromTop (24).withWidth (pen.idealWidth()));
    editor.setBounds (r);
}

void AutomationStrip::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    g.setColour (t.line);
    g.fillRect (getLocalBounds().removeFromTop (1));
    g.setFont (monoFont (7.0f));
    g.setColour (hovered.isNotEmpty() ? t.text : t.dim);
    g.drawText (hovered.isNotEmpty() ? hovered : juce::String ("click adds a point"), 8, 78, left - 12, 20, juce::Justification::centredLeft, true);
    if (hovered.isEmpty()) g.drawText ("right-click for shapes", 8, 96, left - 12, 20, juce::Justification::centredLeft, true);
}
} // namespace son
