#pragma once
#include <cstddef>

namespace juce { class Component; }

namespace son::platform
{
/** Memory used by this process in bytes, or 0 if unknown. */
std::size_t memoryUsed();
/** Whether the key in a given physical position is down, whatever the keyboard
    layout. row 0 is the bottom letter row (Z on QWERTY, W on AZERTY). */
bool isPhysicalKeyDown (int row, int column);
/** JUCE key code for that physical key, to swallow its normal action. */
int keyCodeAt (int row, int column);
/** Keeps one window above another without floating over other programs. Both must be on the desktop. */
void keepInFrontOf (juce::Component& window, juce::Component& main);
} // namespace son::platform
