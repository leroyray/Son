#include "NoteOps.h"
#include <random>

namespace son
{
namespace
{
template <typename Fn>
void forTargets (Notes& notes, const Selection& sel, Fn&& fn)
{
    if (sel.empty()) { for (auto& n : notes) fn (n); return; }
    for (auto i : sel) if (i < notes.size()) fn (notes[i]);
}
}

void moveNotes (Notes& notes, const Selection& sel, Tick dt, int dp, const Scale* scale)
{
    Tick earliest = std::numeric_limits<Tick>::max();
    int low = 127, high = 0;
    for (auto i : sel)
    {
        if (i >= notes.size()) continue;
        earliest = std::min (earliest, notes[i].start);
        low = std::min (low, notes[i].pitch);
        high = std::max (high, notes[i].pitch);
    }
    if (earliest == std::numeric_limits<Tick>::max()) return;
    dt = std::max (dt, -earliest);
    dp = std::clamp (dp, -low, 127 - high);
    for (auto i : sel)
    {
        if (i >= notes.size()) continue;
        notes[i].start += dt;
        notes[i].pitch += dp;
        if (scale != nullptr && dp != 0) notes[i].pitch = scale->snap (notes[i].pitch);
    }
}

void resizeNotes (Notes& notes, const Selection& sel, Tick delta)
{
    for (auto i : sel) if (i < notes.size()) notes[i].length = std::max (kMinNoteLength, notes[i].length + delta);
}

void quantizeNotes (Notes& notes, const Selection& sel, Tick grid)
{
    forTargets (notes, sel, [=] (Note& n) { n.start = std::max<Tick> (0, roundTo (n.start, grid)); });
}

void humanizeNotes (Notes& notes, const Selection& sel, Tick maxTicks, float maxVelocity, std::uint32_t seed)
{
    std::mt19937 rng (seed);
    std::uniform_real_distribution<double> spread (-1.0, 1.0);
    forTargets (notes, sel, [&] (Note& n)
    {
        n.start = std::max<Tick> (0, n.start + std::llround (spread (rng) * static_cast<double> (maxTicks)));
        n.velocity = std::clamp (n.velocity + static_cast<float> (spread (rng)) * maxVelocity, 0.02f, 1.0f);
    });
}

Selection duplicateNotes (Notes& notes, const Selection& sel, Tick grid)
{
    Tick first = std::numeric_limits<Tick>::max(), last = 0;
    Notes copies;
    for (auto i : sel)
        if (i < notes.size())
        {
            copies.push_back (notes[i]);
            first = std::min (first, notes[i].start);
            last = std::max (last, notes[i].end());
        }
    if (copies.empty()) return {};
    const Tick offset = ceilTo (last - first, grid);
    Selection result;
    for (auto n : copies)
    {
        n.start += offset;
        result.insert (notes.size());
        notes.push_back (n);
    }
    return result;
}

Selection pasteNotes (Notes& notes, const Notes& clipboard, Tick at)
{
    if (clipboard.empty()) return {};
    const Tick first = std::min_element (clipboard.begin(), clipboard.end(), [] (auto& a, auto& b) { return a.start < b.start; })->start;
    Selection result;
    for (auto n : clipboard)
    {
        n.start += at - first;
        result.insert (notes.size());
        notes.push_back (n);
    }
    return result;
}

void eraseNotes (Notes& notes, const Selection& sel)
{
    for (auto it = sel.rbegin(); it != sel.rend(); ++it)
        if (*it < notes.size()) notes.erase (notes.begin() + static_cast<std::ptrdiff_t> (*it));
}

bool sliceNote (Notes& notes, std::size_t index, Tick at)
{
    if (index >= notes.size()) return false;
    auto right = notes[index];
    if (at - right.start < kMinNoteLength || right.end() - at < kMinNoteLength) return false;
    right.length = right.end() - at;
    right.start = at;
    notes[index].length = at - notes[index].start;
    notes.push_back (right);
    return true;
}
} // namespace son
