#pragma once
#include <array>
#include <cstdint>

namespace son
{
/** A scale is a 12-bit mask of semitones above the root. */
struct ScaleType { const char* name; std::uint16_t mask; };

constexpr std::uint16_t scaleMask (std::initializer_list<int> degrees)
{
    unsigned m = 0;
    for (int d : degrees) m |= 1u << d;
    return static_cast<std::uint16_t> (m);
}

inline constexpr std::array kScales {
    ScaleType { "Major", scaleMask ({ 0, 2, 4, 5, 7, 9, 11 }) },
    ScaleType { "Natural minor", scaleMask ({ 0, 2, 3, 5, 7, 8, 10 }) },
    ScaleType { "Harmonic minor", scaleMask ({ 0, 2, 3, 5, 7, 8, 11 }) },
    ScaleType { "Melodic minor", scaleMask ({ 0, 2, 3, 5, 7, 9, 11 }) },
    ScaleType { "Dorian", scaleMask ({ 0, 2, 3, 5, 7, 9, 10 }) },
    ScaleType { "Phrygian", scaleMask ({ 0, 1, 3, 5, 7, 8, 10 }) },
    ScaleType { "Lydian", scaleMask ({ 0, 2, 4, 6, 7, 9, 11 }) },
    ScaleType { "Mixolydian", scaleMask ({ 0, 2, 4, 5, 7, 9, 10 }) },
    ScaleType { "Locrian", scaleMask ({ 0, 1, 3, 5, 6, 8, 10 }) },
    ScaleType { "Major pentatonic", scaleMask ({ 0, 2, 4, 7, 9 }) },
    ScaleType { "Minor pentatonic", scaleMask ({ 0, 3, 5, 7, 10 }) },
    ScaleType { "Blues", scaleMask ({ 0, 3, 5, 6, 7, 10 }) },
    ScaleType { "Chromatic", 0x0fff },
};

struct Scale
{
    int root = 0;                       // 0 = C
    std::uint16_t mask = kScales[0].mask;

    [[nodiscard]] constexpr bool contains (int pitch) const noexcept
    {
        return ((mask >> ((pitch - root + 120) % 12)) & 1u) != 0;
    }
    [[nodiscard]] constexpr bool isRoot (int pitch) const noexcept { return (pitch - root + 120) % 12 == 0; }

    /** Nearest pitch in the scale; ties go down. */
    [[nodiscard]] constexpr int snap (int pitch) const noexcept
    {
        for (int d = 0; d < 12; ++d)
        {
            if (pitch - d >= 0 && contains (pitch - d)) return pitch - d;
            if (pitch + d <= 127 && contains (pitch + d)) return pitch + d;
        }
        return pitch;
    }
};

inline constexpr std::array<const char*, 12> kNoteNames { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
} // namespace son
