#pragma once
#include "Icons.h"
#include "Theme.h"

namespace son
{
/** One of the windows inside the main window: a title bar to drag it by, edges to resize it, and
    buttons to fill the workspace or close it. The Workspace places it. */
class Panel : public juce::Component
{
public:
    explicit Panel (const juce::String& title, Icon icon = Icon::none);
    void setPanelTitle (const juce::String&);
    void setActive (bool);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    static constexpr int titleHeight = 28;

    int minimumWidth = 360, minimumHeight = 190;
    std::function<void()> onClose, onMaximise;
    std::function<void (bool finished)> onPlaced;           // after the user moved or resized it

protected:
    [[nodiscard]] juce::Rectangle<int> content() const { return getLocalBounds().reduced (8, 8).withTrimmedTop (titleHeight - 4); }
    /** The title bar, without the window's own buttons. */
    [[nodiscard]] juce::Rectangle<int> titleArea() const { return getLocalBounds().withHeight (titleHeight).withTrimmedLeft (10).withTrimmedRight (54).withTrimmedTop (3).withTrimmedBottom (2); }

private:
    enum Edge { left = 1, right = 2, top = 4, bottom = 8, move = 16 };
    [[nodiscard]] int edgeAt (juce::Point<int>) const;
    [[nodiscard]] juce::Rectangle<int> button (int fromRight) const { return { getWidth() - 25 - fromRight * 23, 4, 21, titleHeight - 8 }; }

    juce::String panelTitle;
    Icon icon;
    int grabbed = 0, pressed = -1;
    bool active = false;
    juce::Rectangle<int> placeBefore;
};

/** The space between the toolbar and the edges of the main window, where the windows live. Remembers
    their places as shares of its own size, so they keep fitting when the main window changes. */
class Workspace final : public juce::Component
{
public:
    explicit Workspace (juce::PropertiesFile& s) : settings (s) { setTitle ("Workspace"); }
    ~Workspace() override;
    /** Its place comes from the last time, but whether it is open at the start is always as given here.
        One that is open at the start reaches down to the bottom. */
    void add (Panel&, const juce::String& key, juce::Rectangle<double> home, bool visible);
    void show (Panel&, bool);
    /** Opens it, brings it to the front, or closes it if it already is there. */
    void toggle (Panel&);
    void reset();                                           // back to the first arrangement
    /** Where the windows are, which are open and which is in front, as text. */
    [[nodiscard]] juce::StringArray arrangement() const;
    void arrange (const juce::StringArray&);                // windows it does not name stay as they are
    [[nodiscard]] bool isFront (const Panel&) const;
    /** The last one used of those that are open; null when none is. */
    [[nodiscard]] Panel* lastUsed (std::initializer_list<Panel*>) const;
    std::function<void()> onChange;

    void resized() override;
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void childBoundsChanged (juce::Component*) override { moveGlow(); }
    void mouseDown (const juce::MouseEvent&) override;

private:
    static constexpr int glowReach = 9;
    void moveGlow();
    juce::Rectangle<int> glowing;                           // the window in front
    struct Item { Panel* panel; juce::String key; juce::Rectangle<double> home, place; bool open, homeOpen, filled = false; };
    Item& item (const Panel&);
    void place (Item&);
    void remember (const Item&);
    [[nodiscard]] static juce::String describe (const Item&);
    static bool readPlace (const juce::StringArray& saved, juce::Rectangle<double>&);
    void activate (Panel*);
    juce::PropertiesFile& settings;
    std::vector<Item> items;                                // the last one is in front
};
} // namespace son
