#include "Wavetables.h"
#include <cmath>
#include <functional>
#include <juce_dsp/juce_dsp.h>
#include <mutex>
#include <numbers>

namespace son
{
namespace
{
constexpr double kPi = std::numbers::pi, kTurn = 2.0 * std::numbers::pi;

struct Random
{
    std::uint32_t state;
    double operator() () noexcept { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return static_cast<double> (state) / 2147483648.0 - 1.0; }
};

int harmonicsAt (int level) noexcept { return std::max (1, static_cast<int> (1023.0 * std::exp2 (-0.5 * level))); }

/** Every frame as loud as the others: the peak at 1. */
void normalise (std::vector<float>& cycles)
{
    for (std::size_t at = 0; at < cycles.size(); at += Wavetable::size)
    {
        float peak = 0;
        for (std::size_t i = 0; i < Wavetable::size; ++i) peak = std::max (peak, std::abs (cycles[at + i]));
        if (peak > 1.0e-5f) for (std::size_t i = 0; i < Wavetable::size; ++i) cycles[at + i] /= peak;
    }
}

std::vector<float> draw (int frames, const std::function<double (double phase, double y)>& f)
{
    std::vector<float> cycles;
    cycles.reserve (static_cast<std::size_t> (frames) * Wavetable::size);
    for (int k = 0; k < frames; ++k)
        for (int i = 0; i < Wavetable::size; ++i) cycles.push_back (static_cast<float> (f (static_cast<double> (i) / Wavetable::size, frames > 1 ? static_cast<double> (k) / (frames - 1) : 0.0)));
    normalise (cycles);
    return cycles;
}

/** From the strength and the phase, in turns, of every harmonic. */
std::vector<float> add (int frames, int harmonics, const std::function<std::pair<double, double> (int harmonic, double y)>& f)
{
    static const std::vector<double> sine = [] { std::vector<double> s (Wavetable::size); for (std::size_t i = 0; i < s.size(); ++i) s[i] = std::sin (static_cast<double> (i) * kTurn / Wavetable::size); return s; }();
    std::vector<float> cycles;
    for (int k = 0; k < frames; ++k)
    {
        std::vector<double> frame (Wavetable::size);
        for (int h = 1; h <= harmonics; ++h)
        {
            const auto [strength, phase] = f (h, frames > 1 ? static_cast<double> (k) / (frames - 1) : 0.0);
            if (std::abs (strength) < 1.0e-5) continue;
            const auto from = static_cast<std::size_t> ((phase - std::floor (phase)) * Wavetable::size);
            for (std::size_t i = 0; i < frame.size(); ++i) frame[i] += strength * sine[(from + i * static_cast<std::size_t> (h)) % Wavetable::size];
        }
        for (double v : frame) cycles.push_back (static_cast<float> (v));
    }
    normalise (cycles);
    return cycles;
}

double saw (double p) noexcept { return 2.0 * (p - std::floor (p)) - 1.0; }
double between (double a, double b, double t) noexcept { return a + (b - a) * t; }

/** Vowels A, E, I, O and U as three resonances each. */
double vowel (double hz, double y) noexcept
{
    static constexpr double f[5][3] { { 800, 1150, 2900 }, { 400, 1700, 2600 }, { 280, 2250, 3000 }, { 450, 800, 2830 }, { 325, 700, 2700 } };
    const double at = std::clamp (y, 0.0, 1.0) * 4;
    const int i = std::min (3, static_cast<int> (at));
    double sum = 0;
    for (int k = 0; k < 3; ++k)
    {
        const double centre = between (f[i][k], f[i + 1][k], at - i), away = (hz - centre) / (70 + centre * 0.05);
        sum += (k == 0 ? 1.0 : k == 1 ? 0.6 : 0.3) / (1.0 + away * away);
    }
    return sum;
}

struct Maker { const char* group; const char* name; std::vector<float> (*make)(); };
const std::vector<Maker>& makers()
{
    static const std::vector<Maker> list {
        { "Analog", "Basic Shapes", [] { return draw (4, [] (double p, double y) { const int k = static_cast<int> (y * 3 + 0.5); return k == 0 ? 2 * p - 1 : k == 1 ? (p < 0.5 ? 1.0 : -1.0) : k == 2 ? 4 * std::abs (p - 0.5) - 1 : std::sin (p * kTurn); }); } },
        { "Analog", "Pulse Width", [] { return draw (32, [] (double p, double y) { return p < 0.5 - y * 0.47 ? 1.0 : -1.0; }); } },
        { "Analog", "Sync Saw", [] { return draw (64, [] (double p, double y) { return saw (p * (1 + y * 7)); }); } },
        { "Analog", "Sync Sine", [] { return draw (64, [] (double p, double y) { return std::sin (p * kTurn * (1 + y * 11)) * (1 - p); }); } },
        { "Analog", "Reso Sweep", [] { return add (64, 512, [] (int h, double y) { const double c = std::exp2 (1 + y * 7), x = h / c, peak = 6 * std::exp (-std::pow ((h - c) / (0.12 * c + 0.6), 2)); return std::pair { (1 / std::sqrt (1 + std::pow (x, 6)) + peak / (1 + c * 0.02)) / h, 0.5 }; }); } },
        { "Spectral", "Harmonic Rise", [] { return add (64, 64, [] (int h, double y) { return std::pair { std::exp (-std::pow ((h - 1 - y * 40) / (1.5 + y * 6), 2)) + (h == 1 ? 0.5 : 0.0), 0.0 }; }); } },
        { "Spectral", "Comb Sweep", [] { return add (64, 400, [] (int h, double y) { return std::pair { std::abs (std::cos (kPi * h * (0.02 + y * 0.46))) / h, 0.5 }; }); } },
        { "Spectral", "Drawbars", [] { return add (32, 16, [] (int h, double y) { const double k = h == 1 ? 1.0 : h == 2 || h == 3 ? std::min (1.0, y * 3) : h == 4 || h == 6 ? std::clamp (y * 3 - 1, 0.0, 1.0) * 0.8 : h == 8 || h == 10 || h == 12 || h == 16 ? std::clamp (y * 3 - 2, 0.0, 1.0) * 0.6 : 0.0; return std::pair { k, 0.0 }; }); } },
        { "Spectral", "Random Partials", [] { return add (32, 96, [] (int h, double y) { const double at = y * 6, t = at - std::floor (at); const auto pick = [h] (int k) { Random r { static_cast<std::uint32_t> (h * 7919 + k * 104729 + 1) }; r(); r(); return std::pow (std::abs (r()), 4.0); }; const int k = static_cast<int> (at); return std::pair { between (pick (k), pick (k + 1), t) / std::sqrt (h), 0.31 * h }; }); } },
        { "Voice", "Vowels", [] { return add (64, 60, [] (int h, double y) { return std::pair { vowel (h * 110.0, y) / std::sqrt (h), 0.0 }; }); } },
        { "Voice", "Choir", [] { return add (64, 90, [] (int h, double y) { Random r { static_cast<std::uint32_t> (h * 2654435761u + 17u) }; r(); r(); return std::pair { vowel (h * 65.4, y) / std::pow (h, 0.35), r() }; }); } },
        { "Digital", "FM Growl", [] { return draw (64, [] (double p, double y) { return std::sin (p * kTurn + y * 5 * std::sin (p * kTurn * 2) + y * 2.2 * std::sin (p * kTurn * 5 + 1)); }); } },
        { "Digital", "Glass Bell", [] { return draw (64, [] (double p, double y) { return std::sin (p * kTurn * 2 + y * 4 * std::sin (p * kTurn * 7)) + 0.4 * std::sin (p * kTurn) + 0.25 * y * std::sin (p * kTurn * 11); }); } },
        { "Digital", "Wavefold", [] { return draw (64, [] (double p, double y) { return std::sin (kPi * 0.5 * (1 + y * 9) * std::sin (p * kTurn)); }); } },
        { "Digital", "Digital", [] { return draw (64, [] (double p, double y) { const double steps = std::exp2 (6 - y * 5); return std::round (std::sin (kTurn * std::floor (p * steps * 4) / (steps * 4)) * steps) / steps + 0.3 * y * (std::fmod (p * 16, 2.0) < 1 ? 1 : -1); }); } },
        { "Digital", "Screech", [] { return draw (64, [] (double p, double y) { return std::tanh (3 * std::sin (p * kTurn) + (1 + 5 * y) * std::sin (p * kTurn * (3 + std::floor (y * 5)) + y * 6)); }); } },
        { "Digital", "Monster", [] { return draw (64, [] (double p, double y) { const double a = std::sin (p * kTurn + 3 * y * std::sin (p * kTurn)); return std::sin (kPi * (1 + 4 * y) * a) * std::cos (p * kTurn * (1 + std::floor (y * 6))) + 0.6 * a; }); } },
        { "Digital", "Bit Pattern", [] { return draw (64, [] (double p, double y) { const int i = static_cast<int> (p * 64), k = 1 + static_cast<int> (y * 30); return static_cast<double> ((i * k ^ i >> 2) & 31) / 15.5 - 1; }); } },
    };
    return list;
}

// ---- Noises -----------------------------------------------------------------

using Filler = void (*) (std::vector<float>& x, Random& random);
struct NoiseMaker { const char* group; const char* name; Filler fill; };
constexpr double kNoiseRate = NoiseTable::sampleRate;

/** White noise through a resonance that `centre` moves. */
template <typename F> void sweepNoise (std::vector<float>& x, Random& random, double q, F&& centre)
{
    double ic1 = 0, ic2 = 0;
    for (std::size_t i = 0; i < x.size(); ++i)
    {
        const double g = std::tan (kPi * std::min (18000.0, centre (static_cast<double> (i) / static_cast<double> (x.size()))) / kNoiseRate), k = 1 / q, a1 = 1 / (1 + g * (g + k));
        const double v3 = random() - ic2, v1 = a1 * ic1 + g * a1 * v3, v2 = ic2 + g * v1;
        ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2;
        x[i] = static_cast<float> (v1 * k);
    }
}
/** A burst that starts at once and dies away. */
template <typename F> void hit (std::vector<float>& x, double seconds, F&& f)
{
    for (std::size_t i = 0; i < x.size(); ++i) { const double t = static_cast<double> (i) / kNoiseRate; x[i] = static_cast<float> (f (t) * std::exp (-t * 6.9 / seconds) * std::min (1.0, t * 4000)); }
}

const std::vector<NoiseMaker>& noises()
{
    static const std::vector<NoiseMaker> list {
        { "Noise", "White", [] (auto& x, auto& r) { for (auto& v : x) v = static_cast<float> (r()); } },
        { "Noise", "Pink", [] (auto& x, auto& r) { double b0 = 0, b1 = 0, b2 = 0; for (auto& v : x) { const double w = r(); b0 = 0.99765 * b0 + w * 0.099046; b1 = 0.963 * b1 + w * 0.2965164; b2 = 0.57 * b2 + w * 1.0526913; v = static_cast<float> (b0 + b1 + b2 + w * 0.1848); } } },
        { "Noise", "Brown", [] (auto& x, auto& r) { double b = 0; for (auto& v : x) { b = b * 0.998 + r() * 0.06; v = static_cast<float> (b); } } },
        { "Noise", "Bright", [] (auto& x, auto& r) { double last = 0; for (auto& v : x) { const double w = r(); v = static_cast<float> (w - last); last = w; } } },
        { "Noise", "Air", [] (auto& x, auto& r) { sweepNoise (x, r, 0.9, [] (double) { return 9000.0; }); } },
        { "Noise", "Wind", [] (auto& x, auto& r) { sweepNoise (x, r, 5, [] (double t) { return 700 + 350 * std::sin (t * kTurn) + 160 * std::sin (t * kTurn * 3); }); } },
        { "Analog", "AC Hum", [] (auto& x, auto& r) { for (std::size_t i = 0; i < x.size(); ++i) { const double t = static_cast<double> (i) / kNoiseRate; double s = 0; for (int h = 1; h < 14; ++h) s += std::sin (kTurn * 60 * h * t + h) / (h % 2 == 0 ? h : h * 2.0); x[i] = static_cast<float> (s + r() * 0.05); } } },
        { "Analog", "Tape Hiss", [] (auto& x, auto& r) { sweepNoise (x, r, 0.5, [] (double) { return 5200.0; }); } },
        { "Analog", "Vinyl", [] (auto& x, auto& r) { double ring = 0, last = 0; for (auto& v : x) { if (r() > 0.9994) ring = r() * 6; const double w = r() * 0.12 + ring; ring *= 0.72; last += (w - last) * 0.5; v = static_cast<float> (last); } } },
        { "Analog", "Radio Static", [] (auto& x, auto& r) { double held = 0, gate = 1; int k = 0; for (auto& v : x) { if (k++ % 5 == 0) held = r(); if (r() > 0.9996) gate = 0.2 + std::abs (r()); v = static_cast<float> (held * gate + r() * 0.1); } } },
        { "Analog", "Chip Noise", [] (auto& x, auto&) { std::uint32_t bits = 1; int k = 0; for (auto& v : x) { if (k++ % 6 == 0) bits = bits >> 1 | ((bits ^ bits >> 1) & 1) << 14; v = (bits & 1) != 0 ? 0.8f : -0.8f; } } },
        { "Attack", "Click", [] (auto& x, auto& r) { hit (x, 0.008, [&] (double) { return r(); }); } },
        { "Attack", "Thump", [] (auto& x, auto&) { hit (x, 0.16, [] (double t) { return std::sin (kTurn * (55 * t + 3.2 * (1 - std::exp (-t * 45)))); }); } },
        { "Attack", "Key Tick", [] (auto& x, auto& r) { hit (x, 0.03, [&] (double t) { return 0.6 * std::sin (kTurn * 1850 * t) + 0.5 * std::sin (kTurn * 3170 * t) + r() * 0.5; }); } },
        { "Attack", "Breath", [] (auto& x, auto& r) { sweepNoise (x, r, 1.4, [] (double t) { return 1400 + 2600 * std::exp (-t * 14); }); for (std::size_t i = 0; i < x.size(); ++i) { const double t = static_cast<double> (i) / kNoiseRate; x[i] *= static_cast<float> (std::min (1.0, t * 30) * std::exp (-t * 9)); } } },
        { "Attack", "Metal", [] (auto& x, auto&) { hit (x, 0.7, [] (double t) { double s = 0; for (double f : { 523.0, 811.0, 1229.0, 1873.0, 2711.0, 3907.0, 5273.0 }) s += std::sin (kTurn * f * t) * std::exp (-t * f * 0.002); return s; }); } },
    };
    return list;
}

/** Keeps what is in use, and the last few so that flicking through a list is quick. */
template <typename T> class Shelf
{
public:
    template <typename Make> std::shared_ptr<const T> get (const std::string& name, Make&& make)
    {
        const std::scoped_lock lock (mutex);
        auto& place = known[name];
        auto item = place.lock();
        if (item == nullptr) place = item = make();
        recent[next++ % recent.size()] = item;
        return item;
    }

private:
    std::mutex mutex;
    std::unordered_map<std::string, std::weak_ptr<const T>> known;
    std::array<std::shared_ptr<const T>, 4> recent;
    std::size_t next = 0;
};
}

Wavetable::Wavetable (const std::vector<float>& cycles) : count (std::clamp (static_cast<int> (cycles.size()) / size, 1, maxFrames))
{
    for (int k = 0; k < levels; ++k)
    {
        auto& l = table[static_cast<std::size_t> (k)];
        l.harmonics = harmonicsAt (k);
        l.size = std::clamp (juce::nextPowerOfTwo (8 * l.harmonics), 64, size);
        samples[static_cast<std::size_t> (k)].resize (static_cast<std::size_t> (count) * static_cast<std::size_t> (l.size + 2));
    }
    juce::dsp::FFT forward (11);
    std::map<int, std::unique_ptr<juce::dsp::FFT>> back;
    for (auto& l : table) if (auto& f = back[l.size]; f == nullptr) f = std::make_unique<juce::dsp::FFT> (juce::roundToInt (std::log2 (l.size)));
    std::vector<float> spectrum (size * 2), work (size * 2);
    for (int f = 0; f < count; ++f)
    {
        std::fill (spectrum.begin(), spectrum.end(), 0.0f);
        const auto from = static_cast<std::size_t> (f) * size;
        if (from + size <= cycles.size()) std::copy_n (cycles.begin() + static_cast<std::ptrdiff_t> (from), size, spectrum.begin());
        forward.performRealOnlyForwardTransform (spectrum.data(), true);
        for (int k = 0; k < levels; ++k)
        {
            const auto& l = level (k);
            std::fill (work.begin(), work.end(), 0.0f);
            // Everything above the limit goes, and so does a constant offset.
            const float scale = static_cast<float> (l.size) / static_cast<float> (size);
            for (int h = 1; h <= std::min (l.harmonics, l.size / 2 - 1); ++h)
            {
                const auto at = static_cast<std::size_t> (h) * 2, mirror = static_cast<std::size_t> (l.size - h) * 2;
                work[at] = work[mirror] = spectrum[at] * scale;
                work[at + 1] = spectrum[at + 1] * scale;
                work[mirror + 1] = -work[at + 1];
            }
            back[l.size]->performRealOnlyInverseTransform (work.data());
            auto* to = samples[static_cast<std::size_t> (k)].data() + f * (l.size + 2);
            std::copy_n (work.data(), l.size, to);
            to[l.size] = to[0];
            to[l.size + 1] = to[1];
        }
    }
}

int Wavetable::levelFor (double step) noexcept
{
    // The highest harmonic may pass half the sample rate a little: it comes back above what can be heard.
    const double most = 0.58 / std::max (step, 1.0e-9);
    return most >= 1023.0 ? 0 : std::min (levels - 1, static_cast<int> (std::ceil (2.0 * std::log2 (1023.0 / most))));
}

float Wavetable::at (float position, float phase) const noexcept
{
    const float p = std::clamp (position, 0.0f, 1.0f) * static_cast<float> (count - 1), x = (phase - std::floor (phase)) * size;
    const int frame = std::min (count - 1, static_cast<int> (p)), next = std::min (count - 1, frame + 1), i = std::min (size - 1, static_cast<int> (x));
    const float f = x - static_cast<float> (i), g = p - static_cast<float> (frame);
    const auto read = [&] (int k) { const auto* d = data (2, k); return d[i] + (d[i + 1] - d[i]) * f; };        // level 2 still has all its samples, and less ringing
    return read (frame) * (1 - g) + read (next) * g;
}

const std::vector<std::pair<const char*, const char*>>& wavetableNames()
{
    static const auto list = [] { std::vector<std::pair<const char*, const char*>> l; for (auto& m : makers()) l.push_back ({ m.group, m.name }); return l; }();
    return list;
}
const std::vector<std::pair<const char*, const char*>>& noiseNames()
{
    static const auto list = [] { std::vector<std::pair<const char*, const char*>> l; for (auto& m : noises()) l.push_back ({ m.group, m.name }); return l; }();
    return list;
}

std::vector<float> builtInCycles (const std::string& name)
{
    for (auto& m : makers()) if (name == m.name) return m.make();
    return makers().front().make();
}

WavetablePtr builtInWavetable (const std::string& name)
{
    static Shelf<Wavetable> shelf;
    const auto known = std::any_of (makers().begin(), makers().end(), [&] (auto& m) { return name == m.name; }) ? name : std::string (makers().front().name);
    return shelf.get (known, [&] { return std::make_shared<const Wavetable> (builtInCycles (known)); });
}

WavetablePtr subWaves()
{
    static const auto table = std::make_shared<const Wavetable> (draw (6, [] (double p, double y)
    {
        switch (static_cast<int> (y * 5 + 0.5))
        {
            case 0:  return std::sin (p * kTurn);
            case 1:  return std::tanh (3.5 * std::sin (p * kTurn));
            case 2:  return 1 - 4 * std::abs (std::fmod (p + 0.25, 1.0) - 0.5);
            case 3:  return std::fmod (2 * p + 1, 2.0) - 1;
            case 4:  return p < 0.5 ? 1.0 : -1.0;
            default: return p < 0.25 ? 1.0 : -1.0;
        }
    }));
    return table;
}

NoisePtr builtInNoise (const std::string& name)
{
    static Shelf<NoiseTable> shelf;
    const auto* maker = &noises().front();
    for (auto& m : noises()) if (name == m.name) maker = &m;
    return shelf.get (maker->name, [&]
    {
        constexpr std::size_t length = 88200, blend = 4096;
        const bool loops = std::string (maker->group) != "Attack";
        auto n = std::make_shared<NoiseTable>();
        std::uint32_t seed = 0x2545f491u;
        float peak = 1.0e-6f;
        for (auto* side : { &n->left, &n->right })
        {
            Random random { seed };
            seed = seed * 1664525u + 1013904223u;
            std::vector<float> x (length + (loops ? blend : 0));
            maker->fill (x, random);
            if (loops)                                  // the end runs into the beginning
                for (std::size_t i = 0; i < blend; ++i)
                {
                    const float t = static_cast<float> (i) / static_cast<float> (blend);
                    x[i] = x[i] * std::sqrt (t) + x[length + i] * std::sqrt (1 - t);
                }
            x.resize (length + 1);
            x[length] = x[0];
            for (float v : x) peak = std::max (peak, std::abs (v));
            *side = std::move (x);
        }
        for (auto* side : { &n->left, &n->right }) for (auto& v : *side) v /= peak;
        return n;
    });
}

// ---- The user's own ---------------------------------------------------------

std::string packCycles (const std::vector<float>& cycles)
{
    juce::MemoryOutputStream bytes;
    for (float v : cycles) bytes.writeShort (static_cast<short> (juce::roundToInt (std::clamp (v, -1.0f, 1.0f) * 32767.0f)));
    return juce::Base64::toBase64 (bytes.getData(), bytes.getDataSize()).toStdString();
}
std::vector<float> unpackCycles (const std::string& text)
{
    juce::MemoryOutputStream bytes;
    std::vector<float> cycles;
    if (text.empty() || ! juce::Base64::convertFromBase64 (bytes, juce::StringRef (text.c_str()))) return cycles;
    juce::MemoryInputStream in (bytes.getData(), bytes.getDataSize(), false);
    const auto whole = std::min<std::size_t> (bytes.getDataSize() / 2 / Wavetable::size, Wavetable::maxFrames) * Wavetable::size;
    cycles.reserve (whole);
    for (std::size_t i = 0; i < whole; ++i) cycles.push_back (static_cast<float> (in.readShort()) / 32767.0f);
    return cycles;
}
std::vector<float> cyclesOf (const WaveSource& w)
{
    if (w.data->empty()) return builtInCycles (w.name);
    auto cycles = unpackCycles (*w.data);
    return cycles.empty() ? builtInCycles ({}) : cycles;
}
WavetablePtr loadWavetable (const WaveSource& w)
{
    if (! w.data->empty()) if (const auto cycles = unpackCycles (*w.data); ! cycles.empty()) return std::make_shared<const Wavetable> (cycles);
    return builtInWavetable (w.name);
}

std::vector<float> cyclesFromAudio (const std::vector<float>& audio, int cycle)
{
    if (audio.size() < 64) return {};
    if (cycle <= 0)
    {
        cycle = Wavetable::size;
        const bool looksLikeTable = audio.size() % Wavetable::size == 0 && audio.size() / Wavetable::size <= Wavetable::maxFrames;
        if (! looksLikeTable && audio.size() > 8192)
        {
            // The distance at which the loudest part resembles itself most.
            std::size_t loudest = 0;
            float most = 0;
            for (std::size_t i = 0; i + 8192 < audio.size(); i += 2048) { float e = 0; for (std::size_t k = 0; k < 4096; k += 4) e += audio[i + k] * audio[i + k]; if (e > most) { most = e; loudest = i; } }
            std::vector<double> alike (2049, 0.0);
            double best = 0;
            for (std::size_t lag = 32; lag <= 2048; ++lag)
            {
                double xy = 0, xx = 1.0e-9, yy = 1.0e-9;
                for (std::size_t k = 0; k < 4096; k += 2) { const double a = audio[loudest + k], b = audio[loudest + k + lag]; xy += a * b; xx += a * a; yy += b * b; }
                best = std::max (best, alike[lag] = xy / std::sqrt (xx * yy));
            }
            if (best > 0.6)
                for (std::size_t lag = 33; lag < 2048; ++lag)
                    if (alike[lag] > best * 0.93 && alike[lag] >= alike[lag - 1] && alike[lag] >= alike[lag + 1]) { cycle = static_cast<int> (lag); break; }
        }
    }
    const auto length = static_cast<std::size_t> (cycle);
    const auto available = std::max<std::size_t> (1, audio.size() / length), frames = std::min<std::size_t> (available, length == Wavetable::size ? Wavetable::maxFrames : 64);
    std::vector<float> cycles;
    cycles.reserve (frames * Wavetable::size);
    for (std::size_t f = 0; f < frames; ++f)
    {
        const auto from = f * available / frames * length;
        const auto read = [&] (double x) { const auto i = from + static_cast<std::size_t> (x); const float t = static_cast<float> (x - std::floor (x)); const auto get = [&] (std::size_t k) { return k < audio.size() ? audio[k] : 0.0f; }; return get (i) * (1 - t) + get (i + 1) * t; };
        const float jump = read (static_cast<double> (length)) - read (0);          // a slope takes out the step where the cycle closes
        for (int i = 0; i < Wavetable::size; ++i)
        {
            const double share = static_cast<double> (i) / Wavetable::size;
            cycles.push_back (read (share * static_cast<double> (length)) - (length == Wavetable::size ? 0.0f : jump * static_cast<float> (share)));
        }
    }
    float peak = 0;
    for (float v : cycles) peak = std::max (peak, std::abs (v));
    if (peak < 1.0e-5f) return {};
    for (auto& v : cycles) v /= peak;
    return cycles;
}

namespace
{
/** Sums, products, powers, brackets, functions and the names that a wave may use. */
class Formula
{
public:
    using Node = std::function<double (const std::array<double, 3>&)>;       // x, w, y
    explicit Formula (const std::string& s) : text (s) { result = sum(); skip(); if (error.empty() && at < text.size()) fail ("Did not expect '" + text.substr (at, 1) + "'"); }
    Node result;
    std::string error;

private:
    void skip() { while (at < text.size() && std::isspace (static_cast<unsigned char> (text[at])) != 0) ++at; }
    bool take (char c) { skip(); if (at < text.size() && text[at] == c) { ++at; return true; } return false; }
    Node fail (const std::string& why) { if (error.empty()) error = why; at = text.size(); return [] (auto&) { return 0.0; }; }
    Node sum()
    {
        auto a = product();
        for (;;)
        {
            if (take ('+')) a = [a, b = product()] (auto& v) { return a (v) + b (v); };
            else if (take ('-')) a = [a, b = product()] (auto& v) { return a (v) - b (v); };
            else return a;
        }
    }
    Node product()
    {
        auto a = sign();
        for (;;)
        {
            if (take ('*')) a = [a, b = sign()] (auto& v) { return a (v) * b (v); };
            else if (take ('/')) a = [a, b = sign()] (auto& v) { const double d = b (v); return d == 0 ? 0.0 : a (v) / d; };
            else if (take ('%')) a = [a, b = sign()] (auto& v) { const double d = b (v); return d == 0 ? 0.0 : std::fmod (a (v), d); };
            else return a;
        }
    }
    Node sign()
    {
        if (++depth > 200) return fail ("The formula is too deep");
        Node a;
        if (take ('-')) a = [b = sign()] (auto& v) { return -b (v); };
        else
        {
            a = item();
            if (take ('^')) a = [a, b = sign()] (auto& v) { return std::pow (a (v), b (v)); };
        }
        --depth;
        return a;
    }
    Node item()
    {
        skip();
        if (at >= text.size()) return fail ("Something is missing at the end");
        if (take ('(')) { auto a = sum(); return take (')') ? a : fail ("A bracket is not closed"); }
        if (std::isdigit (static_cast<unsigned char> (text[at])) != 0 || text[at] == '.')
        {
            const auto from = at;
            while (at < text.size() && (std::isdigit (static_cast<unsigned char> (text[at])) != 0 || text[at] == '.')) ++at;
            const auto digits = text.substr (from, at - from);
            if (digits == "." || std::count (digits.begin(), digits.end(), '.') > 1) return fail ("'" + digits + "' is not a number");
            const double n = juce::String (digits).getDoubleValue();
            return [n] (auto&) { return n; };
        }
        std::string name;
        while (at < text.size() && std::isalnum (static_cast<unsigned char> (text[at])) != 0) name += text[at++];
        if (name.empty()) return fail ("Did not expect '" + text.substr (at, 1) + "'");
        if (name == "x") return [] (auto& v) { return v[0]; };
        if (name == "w") return [] (auto& v) { return v[1]; };
        if (name == "y") return [] (auto& v) { return v[2]; };
        if (name == "pi") return [] (auto&) { return kPi; };
        using One = double (*) (double);
        static const std::map<std::string, One> ones {
            { "sin", [] (double a) { return std::sin (a); } }, { "cos", [] (double a) { return std::cos (a); } }, { "tan", [] (double a) { return std::tan (a); } }, { "tanh", [] (double a) { return std::tanh (a); } },
            { "asin", [] (double a) { return std::asin (std::clamp (a, -1.0, 1.0)); } }, { "abs", [] (double a) { return std::abs (a); } }, { "sqrt", [] (double a) { return std::sqrt (std::max (0.0, a)); } }, { "exp", [] (double a) { return std::exp (a); } },
            { "log", [] (double a) { return std::log (std::max (1.0e-9, a)); } }, { "floor", [] (double a) { return std::floor (a); } }, { "round", [] (double a) { return std::round (a); } }, { "sgn", [] (double a) { return a > 0 ? 1.0 : a < 0 ? -1.0 : 0.0; } },
            { "saw", [] (double a) { return saw (a); } }, { "square", [] (double a) { return a - std::floor (a) < 0.5 ? 1.0 : -1.0; } }, { "rand", [] (double) { static thread_local Random r { 0x9e3779b9u }; return r(); } } };
        const auto one = ones.find (name);
        const bool two = name == "min" || name == "max" || name == "pow";
        if (one == ones.end() && ! two) return fail ("Does not know '" + name + "'");
        if (! take ('(')) return fail ("'" + name + "' needs brackets");
        auto a = sum();
        if (two)
        {
            if (! take (',')) return fail ("'" + name + "' needs two values");
            auto b = sum();
            a = name == "min" ? Node ([a, b] (auto& v) { return std::min (a (v), b (v)); }) : name == "max" ? Node ([a, b] (auto& v) { return std::max (a (v), b (v)); }) : Node ([a, b] (auto& v) { return std::pow (a (v), b (v)); });
        }
        else a = [a, f = one->second] (auto& v) { return f (a (v)); };
        return take (')') ? a : fail ("A bracket is not closed");
    }
    const std::string text;
    std::size_t at = 0;
    int depth = 0;
};
}

std::string cyclesFromFormula (const std::string& text, int frames, std::vector<float>& cycles)
{
    const Formula formula (text);
    if (! formula.error.empty()) return formula.error;
    std::vector<float> made;
    frames = std::clamp (frames, 1, Wavetable::maxFrames);
    float peak = 0;
    for (int k = 0; k < frames; ++k)
        for (int i = 0; i < Wavetable::size; ++i)
        {
            const double w = static_cast<double> (i) / Wavetable::size, v = formula.result ({ w * 2 - 1, w, frames > 1 ? static_cast<double> (k) / (frames - 1) : 0.0 });
            made.push_back (std::isfinite (v) ? static_cast<float> (std::clamp (v, -1000.0, 1000.0)) : 0.0f);
            peak = std::max (peak, std::abs (made.back()));
        }
    if (peak < 1.0e-5f) return "The result is silence";
    if (peak > 1.0f) for (auto& v : made) v /= peak;
    cycles = std::move (made);
    return {};
}
} // namespace son
