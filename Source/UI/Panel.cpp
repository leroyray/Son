#include "Panel.h"
#include "Light.h"

namespace son
{
Panel::Panel (const juce::String& title, Icon i) : icon (i) { setPanelTitle (title); }

void Panel::setPanelTitle (const juce::String& t)
{
    if (t == panelTitle) return;
    panelTitle = t;
    setTitle (t);
    repaint();
}

void Panel::setActive (bool now)
{
    if (std::exchange (active, now) != now) repaint();
}

int Panel::edgeAt (juce::Point<int> p) const
{
    constexpr int grip = 6;
    int edge = 0;
    if (p.x < grip) edge |= left;
    if (p.x >= getWidth() - grip) edge |= right;
    if (p.y < 4) edge |= top;
    if (p.y >= getHeight() - grip) edge |= bottom;
    if (p.x >= getWidth() - 14 && p.y >= getHeight() - 14) edge = right | bottom;
    return edge != 0 ? edge : p.y < titleHeight ? move : 0;
}

void Panel::mouseMove (const juce::MouseEvent& e)
{
    const int edge = edgeAt (e.getPosition());
    using C = juce::MouseCursor;
    setMouseCursor (edge == (left | top) ? C::TopLeftCornerResizeCursor : edge == (right | bottom) ? C::BottomRightCornerResizeCursor
                  : edge == (right | top) ? C::TopRightCornerResizeCursor : edge == (left | bottom) ? C::BottomLeftCornerResizeCursor
                  : (edge & (left | right)) != 0 ? C::LeftRightResizeCursor : (edge & (top | bottom)) != 0 ? C::UpDownResizeCursor : C::NormalCursor);
}

void Panel::mouseDown (const juce::MouseEvent& e)
{
    pressed = -1;
    for (int i = 0; i < 2; ++i) if (button (i).contains (e.getPosition())) { pressed = i; return; }
    grabbed = edgeAt (e.getPosition());
    placeBefore = getBounds();
}

void Panel::mouseDrag (const juce::MouseEvent& e)
{
    auto* space = getParentComponent();
    if (pressed >= 0 || grabbed == 0 || space == nullptr || ! e.mouseWasDraggedSinceMouseDown()) return;
    const auto by = e.getEventRelativeTo (space).getOffsetFromDragStart();
    auto r = placeBefore;
    if (grabbed == move) r.setPosition (juce::jlimit (80 - r.getWidth(), std::max (0, space->getWidth() - 80), placeBefore.getX() + by.x),
                                        juce::jlimit (0, std::max (0, space->getHeight() - titleHeight), placeBefore.getY() + by.y));
    if ((grabbed & left) != 0) r.setLeft (std::min (placeBefore.getX() + by.x, placeBefore.getRight() - minimumWidth));
    if ((grabbed & right) != 0) r.setRight (std::max (placeBefore.getRight() + by.x, placeBefore.getX() + minimumWidth));
    if ((grabbed & top) != 0) r.setTop (juce::jlimit (0, std::max (0, placeBefore.getBottom() - minimumHeight), placeBefore.getY() + by.y));
    if ((grabbed & bottom) != 0) r.setBottom (std::max (placeBefore.getBottom() + by.y, placeBefore.getY() + minimumHeight));
    setBounds (r);
    if (onPlaced) onPlaced (false);
}

void Panel::mouseUp (const juce::MouseEvent& e)
{
    const int was = std::exchange (pressed, -1);
    const bool moved = std::exchange (grabbed, 0) != 0 && getBounds() != placeBefore;
    if (was >= 0 && button (was).contains (e.getPosition()))
    {
        const auto action = was == 0 ? onClose : onMaximise;
        if (action) action();
    }
    else if (moved && onPlaced) onPlaced (true);
}

void Panel::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (edgeAt (e.getPosition()) == move && ! button (0).contains (e.getPosition()) && ! button (1).contains (e.getPosition()) && onMaximise) onMaximise();
}

void Panel::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    const auto r = getLocalBounds();
    g.setColour (t.panel);
    g.fillRect (r);
    g.setColour (t.background);
    g.fillRect (r.withHeight (titleHeight));
    g.setColour (t.line);
    g.fillRect (1, titleHeight, getWidth() - 2, 1);
    g.setColour (active ? t.bright : t.line);
    g.drawRect (r, 1);

    auto text = titleArea();
    if (icon != Icon::none) { drawIcon (g, icon, text.removeFromLeft (17).withSizeKeepingCentre (15, 15), active ? t.accent : t.dim); text.removeFromLeft (7); }
    drawText (g, panelTitle, text, active ? t.text : t.dim);
    drawIcon (g, Icon::close, button (0).withSizeKeepingCentre (13, 13), t.dim);
    drawIcon (g, Icon::maximise, button (1).withSizeKeepingCentre (13, 13), t.dim);
    g.setColour (t.line);
    for (int i = 0; i < 3; ++i) g.fillRect (getWidth() - 5 - i * 3, getHeight() - 5, 2, 2);
}

// ---- Workspace --------------------------------------------------------------

Workspace::~Workspace() { for (auto& i : items) i.panel->removeMouseListener (this); }

Workspace::Item& Workspace::item (const Panel& p) { return *std::find_if (items.begin(), items.end(), [&] (auto& i) { return i.panel == &p; }); }

void Workspace::add (Panel& p, const juce::String& key, juce::Rectangle<double> home, bool visible)
{
    Item i { &p, "window." + key, home, home, visible, visible };
    const auto saved = juce::StringArray::fromTokens (settings.getValue (i.key), " ", {});
    if (readPlace (saved, i.place))
    {
        // What was open last time does not matter: every start opens the same windows, reaching down to the bottom.
        i.filled = ! visible && saved[5] == "1";
        if (visible && i.place.getY() < 1.0) i.place.setBottom (1.0);
    }
    addChildComponent (p);
    p.setVisible (i.open);
    p.addMouseListener (this, true);
    p.onClose = [this, &p] { show (p, false); };
    p.onMaximise = [this, &p]
    {
        auto& x = item (p);
        x.filled = ! x.filled;
        place (x);
        remember (x);
    };
    p.onPlaced = [this, &p] (bool finished)
    {
        auto& x = item (p);
        x.filled = false;
        const double w = std::max (1, getWidth()), h = std::max (1, getHeight());
        x.place = { p.getX() / w, p.getY() / h, p.getWidth() / w, p.getHeight() / h };
        if (finished) remember (x);
    };
    items.push_back (std::move (i));
}

bool Workspace::readPlace (const juce::StringArray& saved, juce::Rectangle<double>& place)
{
    if (saved.size() != 6) return false;
    const juce::Rectangle<double> r (saved[0].getDoubleValue(), saved[1].getDoubleValue(), saved[2].getDoubleValue(), saved[3].getDoubleValue());
    if (r.getWidth() > 0.05 && r.getHeight() > 0.05 && r.getRight() < 10 && r.getBottom() < 10 && r.getX() > -5) place = r;
    return true;
}

juce::String Workspace::describe (const Item& i)
{
    juce::String s;
    for (double v : { i.place.getX(), i.place.getY(), i.place.getWidth(), i.place.getHeight() }) s << juce::String (v, 5) << " ";
    return s + (i.open ? "1 " : "0 ") + (i.filled ? "1" : "0");
}

void Workspace::remember (const Item& i) { settings.setValue (i.key, describe (i)); }

juce::StringArray Workspace::arrangement() const
{
    juce::StringArray lines;
    for (auto& i : items) lines.add (i.key + "=" + describe (i));
    return lines;
}

void Workspace::arrange (const juce::StringArray& lines)
{
    for (auto& line : lines)
    {
        const auto it = std::find_if (items.begin(), items.end(), [key = line.upToFirstOccurrenceOf ("=", false, false)] (auto& i) { return i.key == key; });
        const auto saved = juce::StringArray::fromTokens (line.fromFirstOccurrenceOf ("=", false, false), " ", {});
        if (it == items.end() || ! readPlace (saved, it->place)) continue;
        auto& panel = *it->panel;
        it->filled = saved[5] == "1";
        place (*it);
        show (panel, saved[4] == "1");
        if (saved[4] != "1") activate (nullptr);
    }
}

void Workspace::place (Item& i)
{
    if (getWidth() < 10 || getHeight() < 10) return;
    if (i.filled) { i.panel->setBounds (getLocalBounds()); return; }
    const auto at = [] (double share, int size) { return juce::roundToInt (share * size); };
    auto r = juce::Rectangle<int>::leftTopRightBottom (at (i.place.getX(), getWidth()), at (i.place.getY(), getHeight()), at (i.place.getRight(), getWidth()), at (i.place.getBottom(), getHeight()));
    r.setSize (std::max (r.getWidth(), std::min (i.panel->minimumWidth, getWidth())), std::max (r.getHeight(), std::min (i.panel->minimumHeight, getHeight())));
    // A window that needs more room than its share moves in from the edge; part of one that the user put there stays outside.
    if (i.place.getRight() <= 1.0001) r.setX (std::max (0, std::min (r.getX(), getWidth() - r.getWidth())));
    if (i.place.getBottom() <= 1.0001) r.setY (std::max (0, std::min (r.getY(), getHeight() - r.getHeight())));
    r.setPosition (juce::jlimit (80 - r.getWidth(), std::max (0, getWidth() - 80), r.getX()), juce::jlimit (0, std::max (0, getHeight() - Panel::titleHeight), r.getY()));
    i.panel->setBounds (r);
}

void Workspace::paintOverChildren (juce::Graphics& g)
{
    // The window in front shines on what is around it.
    if (! glowing.isEmpty() && g.clipRegionIntersects (glowing.expanded (glowReach)) && ! glowing.contains (g.getClipBounds()))
        drawGlow (g, glowing, Theme::get().accent, 0.16f, glowReach);
}

void Workspace::moveGlow()
{
    juce::Rectangle<int> now;
    for (auto& i : items) if (i.open) now = i.panel->getBounds();
    if (now == glowing) return;
    for (auto r : { std::exchange (glowing, now), now })
    {
        juce::RectangleList<int> ring (r.expanded (glowReach));
        ring.subtract (r);
        for (auto& part : ring) repaint (part);
    }
}

void Workspace::resized() { for (auto& i : items) place (i); }

void Workspace::activate (Panel* p)
{
    if (p != nullptr)
    {
        const auto it = std::find_if (items.begin(), items.end(), [&] (auto& i) { return i.panel == p; });
        std::rotate (it, it + 1, items.end());
        p->toFront (false);
    }
    const Panel* front = nullptr;
    for (auto& i : items) if (i.open) front = i.panel;
    for (auto& i : items) i.panel->setActive (i.panel == front);
    moveGlow();
    if (onChange) onChange();
}

void Workspace::show (Panel& p, bool on)
{
    auto& i = item (p);
    if (on && ! i.open) place (i);
    i.open = on;
    p.setVisible (on);
    remember (i);
    activate (on ? &p : nullptr);
}

bool Workspace::isFront (const Panel& p) const
{
    for (auto i = items.rbegin(); i != items.rend(); ++i) if (i->open) return i->panel == &p;
    return false;
}

void Workspace::toggle (Panel& p) { show (p, ! isFront (p)); }

Panel* Workspace::lastUsed (std::initializer_list<Panel*> wanted) const
{
    for (auto i = items.rbegin(); i != items.rend(); ++i)
        if (i->open && std::find (wanted.begin(), wanted.end(), i->panel) != wanted.end()) return i->panel;
    return nullptr;
}

void Workspace::reset()
{
    for (auto& i : items)
    {
        i.place = i.home;
        i.open = i.homeOpen;
        i.filled = false;
        i.panel->setVisible (i.open);
        place (i);
        remember (i);
    }
    activate (nullptr);
}

void Workspace::mouseDown (const juce::MouseEvent& e)
{
    auto* c = e.eventComponent;
    while (c != nullptr && c->getParentComponent() != this) c = c->getParentComponent();
    if (auto* p = dynamic_cast<Panel*> (c); p != nullptr && ! isFront (*p)) activate (p);
}

void Workspace::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    g.fillAll (t.background);
    g.setColour (t.line.withAlpha (0.5f));
    for (int y = 12; y < getHeight(); y += 24) for (int x = 12; x < getWidth(); x += 24) if (g.clipRegionIntersects ({ x, y, 2, 2 })) g.fillRect (x, y, 1, 1);
}
} // namespace son
