#include "ClipOps.h"
#include <cctype>
#include <cmath>
#include <limits>
#include <map>

namespace son
{
namespace
{
Tick wrapOffset (const Project& p, const Clip& c, Tick offset)
{
    const auto* pattern = p.findPattern (c.pattern);
    if (c.isAutomation() && c.automation->loop == 0) return std::max<Tick> (0, offset);
    if (pattern == nullptr && ! c.isAutomation()) return 0;
    const Tick length = c.isAutomation() ? c.automation->loop : patternLength (*pattern, p.timeSignature);
    return ((offset % length) + length) % length;
}
/** After the length changed in ticks. */
void lengthChanged (Clip& c, double bpm)
{
    auto& a = c.audio;
    if (! c.isAudio()) return;
    a.seconds = ticksToSeconds (static_cast<double> (c.length), bpm);
    a.fadeIn = std::clamp (a.fadeIn, 0.0, a.seconds);
    a.fadeOut = std::clamp (a.fadeOut, 0.0, a.seconds - a.fadeIn);
}
ClipSelection addCopies (Project& p, Clips copies, Tick shift)
{
    ClipSelection made;
    for (auto& c : copies)
    {
        c.id = p.nextId++;
        c.start = std::max<Tick> (0, c.start + shift);
        made.insert (c.id);
        p.clips.write().push_back (c);
    }
    return made;
}
}

void moveClips (Clips& clips, const ClipSelection& sel, Tick dt, int dTrack, const std::vector<Track>& tracks)
{
    const auto indexOf = [&] (Id id) { return static_cast<int> (std::find_if (tracks.begin(), tracks.end(), [=] (auto& t) { return t.id == id; }) - tracks.begin()); };
    Tick earliest = std::numeric_limits<Tick>::max();
    int top = std::numeric_limits<int>::max(), bottom = 0;
    for (auto& c : clips)
        if (sel.contains (c.id))
        {
            earliest = std::min (earliest, c.start);
            top = std::min (top, indexOf (c.track));
            bottom = std::max (bottom, indexOf (c.track));
        }
    if (earliest == std::numeric_limits<Tick>::max()) return;
    dt = std::max (dt, -earliest);
    dTrack = std::clamp (dTrack, -top, static_cast<int> (tracks.size()) - 1 - bottom);
    for (auto& c : clips)
        if (sel.contains (c.id))
        {
            c.start += dt;
            c.track = tracks[static_cast<std::size_t> (indexOf (c.track) + dTrack)].id;
        }
}

void resizeClipEnds (Project& p, const ClipSelection& sel, Tick delta)
{
    for (auto& c : p.clips.write())
    {
        if (! sel.contains (c.id)) continue;
        const Tick longest = c.isAudio() ? std::max (c.length, audioTicks (c.audio.fileSeconds - c.audio.offset, p.bpm)) : std::numeric_limits<Tick>::max();
        c.length = std::clamp (c.length + delta, std::min (kMinClipLength, longest), longest);
        lengthChanged (c, p.bpm);
    }
}

void resizeClipStarts (Project& p, const ClipSelection& sel, Tick delta)
{
    for (auto& c : p.clips.write())
    {
        if (! sel.contains (c.id)) continue;
        Tick d = std::max (-c.start, std::min (delta, c.length - kMinClipLength));
        if (c.isAudio())
        {
            d = std::max (d, -static_cast<Tick> (secondsToTicks (c.audio.offset, p.bpm)));
            c.audio.offset = std::max (0.0, c.audio.offset + ticksToSeconds (static_cast<double> (d), p.bpm));
        }
        else
        {
            // Room in front of a curve: the points move along, so that they stay where they are in the song.
            if (c.isAutomation() && c.automation->loop == 0 && c.offset + d < 0)
            {
                for (auto& point : c.automation.write().points) point.at -= c.offset + d;
                c.offset = -d;
            }
            c.offset = wrapOffset (p, c, c.offset + d);
        }
        c.start += d;
        c.length -= d;
        lengthChanged (c, p.bpm);
    }
}

Id splitClip (Project& p, Id id, Tick at)
{
    for (auto& c : p.clips.write())
    {
        if (c.id != id) continue;
        if (at - c.start < kMinClipLength || c.end() - at < kMinClipLength) return 0;
        auto right = c;
        right.id = p.nextId++;
        if (! c.isAudio()) right.offset = wrapOffset (p, c, c.offset + at - c.start);
        right.length = c.end() - at;
        right.start = at;
        c.length = at - c.start;
        if (c.isAudio())
        {
            right.audio.offset += ticksToSeconds (static_cast<double> (c.length), p.bpm);
            right.audio.fadeIn = c.audio.fadeOut = 0;
            lengthChanged (right, p.bpm);
            lengthChanged (c, p.bpm);
        }
        p.clips.write().push_back (right);
        return right.id;
    }
    return 0;
}

ClipSelection duplicateClips (Project& p, const ClipSelection& sel, Tick grid)
{
    Clips copies;
    Tick first = std::numeric_limits<Tick>::max(), last = 0;
    for (auto& c : *p.clips)
        if (sel.contains (c.id)) { copies.push_back (c); first = std::min (first, c.start); last = std::max (last, c.end()); }
    return copies.empty() ? ClipSelection {} : addCopies (p, std::move (copies), ceilTo (last - first, grid));
}

ClipSelection pasteClips (Project& p, const Clips& clipboard, Tick at)
{
    Clips copies;
    Tick first = std::numeric_limits<Tick>::max();
    for (auto c : clipboard)
    {
        if (c.isPattern() && p.findPattern (c.pattern) == nullptr) continue;
        if (p.findTrack (c.track) == nullptr) c.track = p.tracks.front().id;
        if (c.isAudio()) applyTempo (c, p.bpm);      // the tempo may have changed since it was copied
        first = std::min (first, c.start);
        if (c.isAudio()) addSound (p, c.audio.source);
        copies.push_back (c);
    }
    return copies.empty() ? ClipSelection {} : addCopies (p, std::move (copies), at - first);
}

void eraseClips (Clips& clips, const ClipSelection& sel) { std::erase_if (clips, [&] (auto& c) { return sel.contains (c.id); }); }

Id addAudioClip (Project& p, Id track, Tick start, AudioRegion region)
{
    Clip c { p.nextId++, track, 0, std::max<Tick> (0, start) };
    c.audio = std::move (region);
    c.length = audioTicks (c.audio.seconds, p.bpm);
    p.clips.write().push_back (c);
    addSound (p, c.audio.source);
    return c.id;
}

void editAudio (Project& p, const ClipSelection& sel, const std::function<void (AudioRegion&)>& change)
{
    for (auto& c : p.clips.write())
    {
        if (! c.isAudio() || ! sel.contains (c.id)) continue;
        auto& a = c.audio;
        const double before = a.seconds;
        change (a);
        if (a.seconds != before) c.length = audioTicks (a.seconds, p.bpm);
        a.gain = std::clamp (a.gain, 0.0f, kMaxClipGain);
        a.fadeIn = std::clamp (a.fadeIn, 0.0, a.seconds);
        a.fadeOut = std::clamp (a.fadeOut, 0.0, a.seconds - a.fadeIn);
    }
}

void reverseAudio (AudioRegion& a)
{
    a.reversed = ! a.reversed;
    a.offset = std::max (0.0, a.fileSeconds - a.offset - a.seconds);
}

void stretchBy (AudioRegion& a, double stretch, double bpm)
{
    setStretch (a, stretch);
    if (a.sourceBpm > 0) a.sourceBpm = a.stretch * bpm;
}

void stretchClipEnds (Project& p, const ClipSelection& sel, Tick delta)
{
    for (auto& c : p.clips.write())
    {
        if (! c.isAudio() || ! sel.contains (c.id)) continue;
        const Tick wanted = std::max (kMinClipLength, c.length + delta);
        const double seconds = ticksToSeconds (static_cast<double> (wanted), p.bpm);
        stretchBy (c.audio, std::clamp (c.audio.stretch * seconds / c.audio.seconds, std::min (0.25, c.audio.stretch), std::max (4.0, c.audio.stretch)), p.bpm);
        c.length = audioTicks (c.audio.seconds, p.bpm);
    }
}

void fitToTempo (AudioRegion& a, double sourceBpm, double bpm)
{
    a.sourceBpm = std::clamp (sourceBpm, 20.0, 400.0);
    setStretch (a, a.sourceBpm / bpm);
}
void freeFromTempo (AudioRegion& a) { a.sourceBpm = 0; setStretch (a, 1.0); }
double tempoForBeats (const AudioRegion& a, double beats) { return beats * 60.0 * a.stretch / a.seconds; }

double guessBeats (const AudioRegion& a, double bpm)
{
    double best = 1, closest = 1.0e9;
    for (double beats = 1; beats <= 1024; beats *= 2)
        if (const double off = std::abs (std::log2 (tempoForBeats (a, beats) / bpm)); off < closest) { closest = off; best = beats; }
    return best;
}

double tempoInName (const std::string& name)
{
    std::string lower;
    for (char c : name) lower += static_cast<char> (std::tolower (static_cast<unsigned char> (c)));
    for (auto at = lower.find ("bpm"); at != std::string::npos; at = lower.find ("bpm", at + 1))
    {
        auto end = at;
        while (end > 0 && (lower[end - 1] == ' ' || lower[end - 1] == '_' || lower[end - 1] == '-')) --end;
        auto from = end;
        while (from > 0 && std::isdigit (static_cast<unsigned char> (lower[from - 1]))) --from;
        if (end - from < 2 || end - from > 3) continue;
        if (const double bpm = std::stod (lower.substr (from, end - from)); bpm >= 20 && bpm <= 400) return bpm;
    }
    return 0;
}

void chooseTake (AudioRegion& a, int take)
{
    if (take < 0 || take >= static_cast<int> (a.takes.size()) || a.take >= static_cast<int> (a.takes.size())) return;
    const double shift = a.takes[static_cast<std::size_t> (take)].at - a.takes[static_cast<std::size_t> (a.take)].at;
    a.offset = std::max (0.0, a.offset + (a.reversed ? -shift : shift));
    a.take = take;
}

float peakOf (const AudioRegion& a, const SampleData& s)
{
    const double from = a.reversed ? a.fileSeconds - a.offset - a.seconds : a.offset;
    const auto size = static_cast<double> (s.size());
    const auto first = static_cast<std::size_t> (std::clamp (from * s.sampleRate, 0.0, size)), last = static_cast<std::size_t> (std::clamp (std::ceil ((from + a.seconds) * s.sampleRate), 0.0, size));
    float peak = 0;
    for (auto i = first; i < last; ++i) peak = std::max ({ peak, std::abs (s.left[i]), std::abs (s.right[i]) });
    return peak;
}

ClipSelection joinClips (Project& p, const ClipSelection& sel)
{
    Clips chosen, others;
    for (auto& c : *p.clips) (sel.contains (c.id) ? chosen : others).push_back (c);
    std::stable_sort (chosen.begin(), chosen.end(), [] (auto& a, auto& b) { return std::pair (a.track, a.start) < std::pair (b.track, b.start); });
    Clips joined;
    for (auto& c : chosen)
    {
        if (! joined.empty())
        {
            auto& l = joined.back();
            auto &a = l.audio, &b = c.audio;
            const bool together = l.isAudio() && c.isAudio() && l.track == c.track && a.source == b.source && a.reversed == b.reversed && a.stretch == b.stretch && a.semitones == b.semitones && a.sourceBpm == b.sourceBpm && a.gain == b.gain && l.muted == c.muted
                               && std::abs (l.end() - c.start) <= 1 && std::abs (a.offset + a.seconds - b.offset) < 0.002;
            if (together)
            {
                l.length = c.end() - l.start;
                a.seconds = b.offset + b.seconds - a.offset;
                a.fadeOut = b.fadeOut;
                continue;
            }
        }
        joined.push_back (c);
    }
    ClipSelection left;
    for (auto& c : joined) { left.insert (c.id); others.push_back (c); }
    if (joined.size() < chosen.size()) p.clips = std::move (others);
    return left;
}

int crossfadeClips (Project& p, const ClipSelection& sel)
{
    int made = 0;
    auto& clips = p.clips.write();
    for (auto& a : clips)
        for (auto& b : clips)
        {
            if (&a == &b || ! a.isAudio() || ! b.isAudio() || ! sel.contains (a.id) || ! sel.contains (b.id) || a.track != b.track) continue;
            if (a.start >= b.start || b.start >= a.end() || a.end() >= b.end()) continue;
            const double overlap = ticksToSeconds (static_cast<double> (a.end() - b.start), p.bpm);
            a.audio.fadeOut = std::min (overlap, a.audio.seconds);
            a.audio.fadeIn = std::min (a.audio.fadeIn, a.audio.seconds - a.audio.fadeOut);
            b.audio.fadeIn = std::min (overlap, b.audio.seconds);
            b.audio.fadeOut = std::min (b.audio.fadeOut, b.audio.seconds - b.audio.fadeIn);
            ++made;
        }
    return made;
}

Id makeUnique (Project& p, const ClipSelection& sel)
{
    std::map<Id, Id> copies;                          // clips that shared a pattern go on sharing the copy
    Id made = 0;
    const auto before = *p.clips;
    for (auto& c : before)
        if (sel.contains (c.id) && c.isPattern() && ! copies.contains (c.pattern)) made = copies[c.pattern] = clonePattern (p, c.pattern);
    for (auto& c : p.clips.write()) if (sel.contains (c.id) && c.isPattern()) c.pattern = copies[c.pattern];
    return made;
}
} // namespace son
