#pragma once
#include "Controls.h"

namespace son
{
/** "0:00:00": minutes, seconds and hundredths. */
juce::String formatTime (double seconds);

/** The toolbar, in two rows. Above: menus, transport, tempo, switches, time, levels and files.
    Below: master volume, swing, messages, the pattern picker and a button for every window. */
class TopBar final : public juce::Component, private Session::Listener, private juce::Timer
{
public:
    struct Window { Icon icon; juce::String name; std::function<void()> toggle; std::function<bool()> isOpen; };
    struct Actions
    {
        std::function<juce::PopupMenu (int)> menuFor;
        std::function<void (bool)> typingKeysChanged;
        std::function<void()> save, bounce, help;
        std::vector<Window> windows;
    };
    TopBar (Session&, Actions);
    ~TopBar() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void refreshWindows();
    static constexpr int height = 80;
    static constexpr std::array<const char*, 5> menuNames { "FILE", "EDIT", "VIEW", "OPTIONS", "HELP" };

private:
    class Tempo;
    class PatternName;
    void projectChanged() override;
    void selectionChanged() override { projectChanged(); }
    void statusChanged() override { repaint (hintArea); }
    void timerCallback() override;
    void showSignatureMenu();
    void stepPattern (int by);

    Session& session;
    Actions actions;
    std::array<std::unique_ptr<CharButton>, 5> menus;
    CharButton patternMode, songMode, signature;
    IconButton play, stop, record, metronome, countIn, loop, keys, undo, redo, save, bounce, help;
    IconButton previous, next, addPattern;
    std::unique_ptr<PatternName> patternName;
    std::vector<std::unique_ptr<IconButton>> windows;
    std::unique_ptr<Tempo> tempo;
    Knob master, swing;
    juce::String position, stats;
    bool inBars = false;                                // the time shows bars and beats instead
    juce::Rectangle<int> positionArea, monitorArea, scopeArea, meterArea, statsArea, hintArea;
    std::array<float, Engine::scopeSize> scope {};
    bool sounding = false;                              // the scope shows more than a flat line
    float left = 0, right = 0;
    int clipHold = 0, ticks = 0;
};
} // namespace son
