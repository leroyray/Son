#include "Effects.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <utility>

namespace son
{
namespace
{
constexpr double kTau = 2.0 * std::numbers::pi;

float dbToGain (float db) noexcept { return std::pow (10.0f, db * 0.05f); }
float gainToDb (float g) noexcept { return 20.0f * std::log10 (std::max (g, 1.0e-6f)); }
float onePole (double hz, double rate) noexcept { return static_cast<float> (1.0 - std::exp (-kTau * hz / rate)); }

// ---- State variable filter (trapezoidal), stable while its settings move ----

struct SvfShape { float g = 0, k = 1, m0 = 1, m1 = 0, m2 = 0, a1 = 1, a2 = 0, a3 = 0; };
enum class Curve { lowpass, bandpass, highpass, bell, lowShelf, highShelf };

SvfShape svfShape (Curve curve, double hz, double q, double gainDb, double rate) noexcept
{
    const double A = std::pow (10.0, gainDb / 40.0);
    double g = std::tan (std::numbers::pi * std::clamp (hz, 5.0, rate * 0.49) / rate), k = 1.0 / q, m0 = 0, m1 = 0, m2 = 0;
    switch (curve)
    {
        case Curve::lowpass:   m2 = 1; break;
        case Curve::bandpass:  m1 = k; break;
        case Curve::highpass:  m0 = 1; m1 = -k; m2 = -1; break;
        case Curve::bell:      k = 1.0 / (q * A); m0 = 1; m1 = k * (A * A - 1); break;
        case Curve::lowShelf:  g /= std::sqrt (A); m0 = 1; m1 = k * (A - 1); m2 = A * A - 1; break;
        case Curve::highShelf: g *= std::sqrt (A); m0 = A * A; m1 = k * (1 - A) * A; m2 = 1 - A * A; break;
    }
    const double a1 = 1.0 / (1.0 + g * (g + k));
    const auto f = [] (double v) { return static_cast<float> (v); };
    return { f (g), f (k), f (m0), f (m1), f (m2), f (a1), f (g * a1), f (g * g * a1) };
}

struct Svf
{
    float ic1 = 0, ic2 = 0;
    float operator() (const SvfShape& s, float in) noexcept
    {
        const float v3 = in - ic2, v1 = s.a1 * ic1 + s.a2 * v3, v2 = ic2 + s.a2 * ic1 + s.a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        return s.m0 * in + s.m1 * v1 + s.m2 * v2;
    }
};

/** The low cut, the seven bands, the high cut. */
struct EqShapes { std::array<SvfShape, kEqBands.size() + 2> s; };
EqShapes equalizerShapes (const EffectValues& v, double rate) noexcept
{
    const auto x = [&v] (int i) { return static_cast<double> (v[static_cast<std::size_t> (i)]); };
    constexpr double butterworth = 0.70710678;
    EqShapes shapes;
    shapes.s.front() = svfShape (Curve::highpass, x (eq::lowCut), butterworth, 0, rate);
    shapes.s.back() = svfShape (Curve::lowpass, x (eq::highCut), butterworth, 0, rate);
    for (std::size_t i = 0; i < kEqBands.size(); ++i)
    {
        const auto& b = kEqBands[i];
        shapes.s[i + 1] = svfShape (i == 0 ? Curve::lowShelf : i + 1 == kEqBands.size() ? Curve::highShelf : Curve::bell, x (b.hz), b.q >= 0 ? x (b.q) : butterworth, x (b.gain), rate);
    }
    return shapes;
}
// At the ends of their range the cuts are off, not merely far away.
bool lowCutOn (float hz) noexcept { return hz > 20.5f; }
bool highCutOn (float hz) noexcept { return hz < 19900.0f; }

/** Blend that glides to 0 or 1 in about 10 ms. */
struct Blend
{
    float value = 0, before = 0;
    void towards (float target, int n, double rate) noexcept
    {
        before = value;
        value += (target - value) * static_cast<float> (1.0 - std::exp (-n / (0.005 * rate)));
        if (std::abs (target - value) < 1.0e-4f) value = target;
    }
    [[nodiscard]] float at (int i, int n) const noexcept { return before + (value - before) * static_cast<float> (i + 1) / static_cast<float> (n); }
};

/** Delay memory read between samples. The size is a power of two. */
class Ring
{
public:
    Ring() : Ring (16.0) {}
    explicit Ring (double samples)
    {
        std::size_t size = 16;
        while (static_cast<double> (size) < samples + 8.0) size *= 2;
        data.resize (size);
    }
    void push (float v) noexcept { data[write++ & (data.size() - 1)] = v; }
    [[nodiscard]] float whole (std::size_t delay) const noexcept { return data[(write - delay) & (data.size() - 1)]; }
    /** 1 = the value pushed last. */
    [[nodiscard]] float linear (float delay) const noexcept
    {
        delay = std::clamp (delay, 1.0f, longest());
        const auto i = static_cast<std::size_t> (delay);
        const float f = delay - static_cast<float> (i);
        return whole (i) * (1.0f - f) + whole (i + 1) * f;
    }
    [[nodiscard]] float cubic (float delay) const noexcept
    {
        delay = std::clamp (delay, 2.0f, longest());
        const auto i = static_cast<std::size_t> (delay);
        const float f = delay - static_cast<float> (i);
        const float y0 = whole (i - 1), y1 = whole (i), y2 = whole (i + 1), y3 = whole (i + 2);
        const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + y1;
    }
    [[nodiscard]] float longest() const noexcept { return static_cast<float> (data.size() - 4); }

private:
    std::vector<float> data;
    std::size_t write = 0;
};

struct Lfo
{
    double phase = 0;
    void advance (double hz, double rate) noexcept { phase += hz / rate; phase -= std::floor (phase); }
    [[nodiscard]] float sine (double offset = 0) const noexcept { return static_cast<float> (std::sin ((phase + offset) * kTau)); }
    /** In step with the sine: 0 at the start, then up. */
    [[nodiscard]] float triangle (double offset = 0) const noexcept
    {
        double p = phase + offset + 0.25;
        p -= std::floor (p);
        return static_cast<float> (1.0 - 4.0 * std::abs (p - 0.5));
    }
    [[nodiscard]] float between (float share, double offset = 0) const noexcept { const float s = sine (offset); return share <= 0 ? s : s + (triangle (offset) - s) * share; }
};

/** Takes the lows out before an effect, to be put back untouched. Off at the low end of its range. */
struct LowKeeper
{
    std::array<float, 2> low {};
    float amount = 0, coefficient = 0;
    void prepare (float hz, double rate) noexcept { amount = std::clamp ((hz - 20.0f) / 20.0f, 0.0f, 1.0f); coefficient = onePole (hz, rate); }
    float take (std::size_t side, float x) noexcept { low[side] += (x - low[side]) * coefficient; return low[side] * amount; }
};

// ---- Equalizer, filter, stereo ---------------------------------------------

class Equalizer final : public EffectProcessor
{
public:
    explicit Equalizer (double r) : rate (r) {}
    void process (const GlidingValues& v, const PlayInfo&, const float*, const float*, float* left, float* right, int n) noexcept override
    {
        if (! ready || v.from != v.to || v.to != shapedFor) { shapes = equalizerShapes (v.to, rate); shapedFor = v.to; }
        const float wantLow = lowCutOn (v[eq::lowCut]) ? 1.0f : 0.0f, wantHigh = highCutOn (v[eq::highCut]) ? 1.0f : 0.0f;
        if (! ready) { low.value = wantLow; high.value = wantHigh; ready = true; }
        low.towards (wantLow, n, rate);
        high.towards (wantHigh, n, rate);
        // A flat band changes nothing, so it is left out.
        std::array<bool, kEqBands.size()> used {};
        for (std::size_t i = 0; i < used.size(); ++i)
        {
            const auto gain = static_cast<std::size_t> (kEqBands[i].gain);
            used[i] = v.from[gain] != 0.0f || v.to[gain] != 0.0f;
            if (! used[i]) for (auto& f : filters) f[i + 1] = {};
        }
        const auto level = [] (float db) { return std::pow (10.0f, db / 20.0f); };
        const float from = level (v.from[eq::output]), step = (level (v.to[eq::output]) - from) / static_cast<float> (n);
        for (int side = 0; side < 2; ++side)
        {
            auto* x = side == 0 ? left : right;
            auto& f = filters[static_cast<std::size_t> (side)];
            for (int i = 0; i < n; ++i)
            {
                float y = x[i];
                y += (f[0] (shapes.s[0], y) - y) * low.at (i, n);
                for (std::size_t band = 0; band < used.size(); ++band) if (used[band]) y = f[band + 1] (shapes.s[band + 1], y);
                y += (f.back() (shapes.s.back(), y) - y) * high.at (i, n);
                x[i] = y * (from + step * static_cast<float> (i + 1));
            }
        }
    }

private:
    double rate;
    EqShapes shapes;
    EffectValues shapedFor {};
    std::array<std::array<Svf, kEqBands.size() + 2>, 2> filters {};
    Blend low, high;
    bool ready = false;
};

class Filter final : public EffectProcessor
{
public:
    explicit Filter (double r) : rate (r) {}
    void process (const GlidingValues& v, const PlayInfo&, const float*, const float*, float* left, float* right, int n) noexcept override
    {
        const int mode = v.choice (filt::mode);
        for (std::size_t i = 0; i < 3; ++i)
        {
            const float target = static_cast<int> (i) == mode ? 1.0f : 0.0f;
            if (! ready) weights[i].value = target;
            weights[i].towards (target, n, rate);
        }
        ready = true;
        constexpr int step = 16;
        for (int start = 0; start < n; start += step)
        {
            const int count = std::min (step, n - start);
            const double cutoff = v.at (filt::cutoff, start + count - 1, n) * std::exp2 (lfo.sine() * v[filt::lfoDepth] * 4.0f);
            lfo.advance (v[filt::lfoRate] * count, rate);
            const float q = 0.5f * std::pow (30.0f, v[filt::resonance]);
            auto s = svfShape (Curve::lowpass, std::clamp (cutoff, 20.0, 20000.0), q, 0, rate);
            for (int i = start; i < start + count; ++i)
            {
                const float low = weights[0].at (i, n), band = weights[1].at (i, n), high = weights[2].at (i, n);
                s.m0 = high;
                s.m1 = s.k * (band - high);
                s.m2 = low - high;
                left[i] = filters[0] (s, left[i]); right[i] = filters[1] (s, right[i]);
            }
        }
    }

private:
    double rate;
    std::array<Svf, 2> filters {};
    std::array<Blend, 3> weights {};
    Lfo lfo;
    bool ready = false;
};

class Stereo final : public EffectProcessor
{
public:
    explicit Stereo (double r) : rate (r) {}
    void process (const GlidingValues& v, const PlayInfo&, const float*, const float*, float* left, float* right, int n) noexcept override
    {
        const auto shape = svfShape (Curve::highpass, v[image::monoBelow], 0.70710678, 0, rate);
        const float target = v[image::monoBelow] > 20.5f ? 1.0f : 0.0f;
        if (! ready) { mono.value = target; ready = true; }
        mono.towards (target, n, rate);
        for (int i = 0; i < n; ++i)
        {
            const float mid = 0.5f * (left[i] + right[i]);
            float side = 0.5f * (left[i] - right[i]);
            side += (filter (shape, side) - side) * mono.at (i, n);
            side *= v.at (image::width, i, n);
            left[i] = mid + side;
            right[i] = mid - side;
        }
    }

private:
    double rate;
    Svf filter;
    Blend mono;
    bool ready = false;
};

// ---- Dynamics ---------------------------------------------------------------

class Compressor final : public EffectProcessor
{
public:
    explicit Compressor (double r) : rate (r) {}
    void process (const GlidingValues& v, const PlayInfo&, const float* keyLeft, const float* keyRight, float* left, float* right, int n) noexcept override
    {
        const auto coefficient = [this] (float ms) { return static_cast<float> (1.0 - std::exp (-1000.0 / (std::max (0.02f, ms) * rate))); };
        const float attack = coefficient (v[comp::attack]), release = coefficient (v[comp::release]);
        const float slope = 1.0f - 1.0f / std::max (1.0f, v[comp::ratio]), knee = v[comp::knee], threshold = v[comp::threshold];
        const float averaging = coefficient (15.0f);
        const bool average = v.choice (comp::detector) == 1;
        float most = 0;
        for (int i = 0; i < n; ++i)
        {
            float loud = std::max (std::abs (keyLeft[i]), std::abs (keyRight[i]));
            square += (loud * loud - square) * averaging;
            if (average) loud = std::sqrt (std::max (0.0f, square) * 2.0f);     // a sine reads the same either way
            const float over = gainToDb (loud) - threshold;
            float want = 0;                                         // dB to take away
            if (over >= knee * 0.5f) want = slope * over;
            else if (over > -knee * 0.5f) want = slope * (over + knee * 0.5f) * (over + knee * 0.5f) / (2.0f * knee);
            current += (want - current) * (want > current ? attack : release);
            most = std::max (most, current);
            const float gain = dbToGain (v.at (comp::makeup, i, n) - current);
            left[i] *= gain;
            right[i] *= gain;
        }
        reduction.store (most, std::memory_order_relaxed);
    }

private:
    double rate;
    float current = 0, square = 0;
};

/** Looks ahead, so the gain is already down when a peak arrives. Output never passes the ceiling. */
class Limiter final : public EffectProcessor
{
public:
    explicit Limiter (double r) : rate (r) { gains.fill (1.0f); }
    int latency() const noexcept override { return kLimiterLookahead; }
    void process (const GlidingValues& v, const PlayInfo&, const float*, const float*, float* left, float* right, int n) noexcept override
    {
        const auto release = static_cast<float> (1.0 - std::exp (-1000.0 / (std::max (1.0f, v[lim::release]) * rate)));
        float least = 1.0f;
        for (int i = 0; i < n; ++i)
        {
            const float drive = dbToGain (v.at (lim::gain, i, n)), ceiling = dbToGain (v.at (lim::ceiling, i, n));
            const float l = left[i] * drive, r = right[i] * drive, peak = std::max (std::abs (l), std::abs (r));
            const float need = peak > ceiling ? ceiling / peak : 1.0f;

            // Smallest gain needed inside the window, from a queue whose values only rise.
            while (count > 0 && queue[head].time + window <= time) { head = (head + 1) % window; --count; }
            while (count > 0 && queue[(head + count - 1) % window].gain >= need) --count;
            queue[(head + count++) % window] = { time, need };
            const float lowest = queue[head].gain;
            held = lowest < held ? lowest : held + (lowest - held) * release;

            // The average of the window reaches that gain exactly when the peak leaves the delay.
            const auto slot = time % window;
            sum += held - gains[slot];
            gains[slot] = held;
            const auto gain = static_cast<float> (std::min (1.0, sum / static_cast<double> (window)));
            delayLeft[slot] = l;
            delayRight[slot] = r;
            ++time;
            // The delay is one longer than the look-ahead, so the next slot holds the sample from 64 ago.
            const auto old = time % window;
            left[i] = std::clamp (delayLeft[old] * gain, -ceiling, ceiling);
            right[i] = std::clamp (delayRight[old] * gain, -ceiling, ceiling);
            least = std::min (least, gain);
        }
        reduction.store (-gainToDb (least), std::memory_order_relaxed);
    }

private:
    static constexpr std::size_t window = kLimiterLookahead + 1;
    struct Entry { std::size_t time = 0; float gain = 1; };
    double rate, sum = static_cast<double> (window);
    std::array<Entry, window> queue {};
    std::array<float, window> gains {}, delayLeft {}, delayRight {};
    std::size_t head = 0, count = 0, time = 0;
    float held = 1.0f;
};

// ---- Distortion ---------------------------------------------------------------

/** Waveshaping through the shape's integral, which removes most aliasing without oversampling. */
template <typename Shape>
double shaped (const Shape& s, double x, double& previous) noexcept
{
    const double before = previous, change = x - before;
    previous = x;
    return std::abs (change) < 1.0e-5 ? s.value (0.5 * (x + before)) : (s.integral (x) - s.integral (before)) / change;
}
struct Soft
{
    static double value (double x) noexcept { return std::tanh (x); }
    static double integral (double x) noexcept { const double a = std::abs (x); return a + std::log1p (std::exp (-2.0 * a)); }
};
struct Hard
{
    static double value (double x) noexcept { return std::clamp (x, -1.0, 1.0); }
    static double integral (double x) noexcept { const double a = std::abs (x); return a < 1.0 ? 0.5 * x * x : a - 0.5; }
};
struct Fold
{
    static double value (double x) noexcept { return std::sin (x); }
    static double integral (double x) noexcept { return -std::cos (x); }
};

/** Straight up to a threshold, then bends towards full scale. */
struct Bend
{
    double from = 0.7;
    [[nodiscard]] double value (double x) const noexcept
    {
        const double a = std::abs (x), room = 1.0 - from;
        return a <= from ? x : std::copysign (from + room * std::tanh ((a - from) / room), x);
    }
    [[nodiscard]] double integral (double x) const noexcept
    {
        const double a = std::abs (x), room = 1.0 - from;
        if (a <= from) return 0.5 * x * x;
        const double u = (a - from) / room;
        return 0.5 * from * from + from * (a - from) + room * room * (u + std::log1p (std::exp (-2.0 * u)) - std::numbers::ln2);
    }
    /** Shapes only what the bend takes away, so that quiet sound passes untouched, treble included. */
    float operator() (float x, double& previous) const noexcept
    {
        struct Taken
        {
            const Bend& bend;
            double value (double y) const noexcept { return bend.value (y) - y; }
            double integral (double y) const noexcept { return bend.integral (y) - 0.5 * y * y; }
        };
        return static_cast<float> (std::clamp (x + shaped (Taken { *this }, x, previous), -1.0, 1.0));
    }
};
double bendFrom (float decibels) noexcept { return std::min (0.995, static_cast<double> (dbToGain (decibels))); }

class SoftClipper final : public EffectProcessor
{
public:
    void process (const GlidingValues& v, const PlayInfo&, const float*, const float*, float* left, float* right, int n) noexcept override
    {
        for (int i = 0; i < n; ++i)
        {
            const Bend bend { bendFrom (v.at (clipp::threshold, i, n)) };
            const float post = dbToGain (v.at (clipp::post, i, n));
            left[i] = bend (left[i], last[0]) * post;
            right[i] = bend (right[i], last[1]) * post;
        }
    }

private:
    std::array<double, 2> last {};
};

class Distortion final : public EffectProcessor
{
public:
    static constexpr double kMostBias = 0.8;
    static double atRest (int shape, double bias) noexcept { return shape == 0 ? Soft::value (bias) : shape == 1 ? Hard::value (bias) : Fold::value (bias); }
    explicit Distortion (double r) : rate (r), blocker (svfShape (Curve::highpass, 8.0, 0.70710678, 0, r)) {}
    void process (const GlidingValues& v, const PlayInfo&, const float*, const float*, float* left, float* right, int n) noexcept override
    {
        const auto tone = svfShape (Curve::lowpass, v[dist::tone], 0.70710678, 0, rate);
        const int wanted = v.choice (dist::shape);
        if (shape < 0) { shape = wanted; last.fill (kMostBias * v[dist::asymmetry]); }
        const bool uneven = v.from[dist::asymmetry] != 0.0f || v.to[dist::asymmetry] != 0.0f;
        if (wanted != shape && fade.value == 0.0f) next = wanted;       // one change at a time
        const bool changing = next >= 0;
        if (changing) fade.towards (1.0f, n, rate);
        for (int i = 0; i < n; ++i)
        {
            const float drive = dbToGain (v.at (dist::drive, i, n)), output = dbToGain (v.at (dist::output, i, n));
            for (std::size_t side = 0; side < 2; ++side)
            {
                auto& x = side == 0 ? left[i] : right[i];
                const double bias = uneven ? kMostBias * v.at (dist::asymmetry, i, n) : 0.0, in = static_cast<double> (x) * drive + bias;
                double before = last[side], y = apply (shape, in, last[side]) - atRest (shape, bias);
                if (changing) y += (apply (next, in, before) - atRest (next, bias) - y) * fade.at (i, n);
                if (uneven) y = blockers[side] (blocker, static_cast<float> (y));
                x = filters[side] (tone, static_cast<float> (y)) * output;
            }
        }
        if (changing && fade.value == 1.0f) { shape = next; next = -1; fade = {}; }
    }

private:
    static double apply (int shape, double in, double& previous) noexcept
    {
        return shape == 0 ? shaped (Soft(), in, previous) : shape == 1 ? shaped (Hard(), in, previous) : shaped (Fold(), in, previous);
    }
    double rate;
    SvfShape blocker;
    int shape = -1, next = -1;
    Blend fade;
    std::array<double, 2> last {};
    std::array<Svf, 2> filters {}, blockers {};
};

class Saturation final : public EffectProcessor
{
public:
    explicit Saturation (double r) : blocker (svfShape (Curve::highpass, 8.0, 0.70710678, 0, r)) {}
    void process (const GlidingValues& v, const PlayInfo&, const float*, const float*, float* left, float* right, int n) noexcept override
    {
        if (! ready) { last.fill (0.8 * v[sat::warmth]); ready = true; }
        for (int i = 0; i < n; ++i)
        {
            const float drive = dbToGain (v.at (sat::drive, i, n)), output = dbToGain (v.at (sat::output, i, n));
            const double bias = 0.8 * v.at (sat::warmth, i, n), offset = std::tanh (bias);
            for (std::size_t side = 0; side < 2; ++side)
            {
                auto& x = side == 0 ? left[i] : right[i];
                const double y = shaped (Soft(), static_cast<double> (x) * drive + bias, last[side]) - offset;
                x = filters[side] (blocker, static_cast<float> (y)) * output;    // uneven shaping leaves an offset to remove
            }
        }
    }

private:
    SvfShape blocker;
    bool ready = false;
    std::array<double, 2> last {};
    std::array<Svf, 2> filters {};
};

class Bitcrusher final : public EffectProcessor
{
public:
    explicit Bitcrusher (double r) : rate (r) {}
    void process (const GlidingValues& v, const PlayInfo&, const float*, const float*, float* left, float* right, int n) noexcept override
    {
        const float levels = std::exp2 (v[crush::bits] - 1.0f);
        const double step = v[crush::rate] >= 47999.0f ? 1.0 : std::min (1.0, v[crush::rate] / rate);
        for (int i = 0; i < n; ++i)
        {
            if ((phase += step) >= 1.0)
            {
                phase -= std::floor (phase);
                heldLeft = std::round (left[i] * levels) / levels;
                heldRight = std::round (right[i] * levels) / levels;
            }
            left[i] = heldLeft;
            right[i] = heldRight;
        }
    }

private:
    double rate, phase = 1;
    float heldLeft = 0, heldRight = 0;
};

// ---- Modulation -----------------------------------------------------------------

/** One to three voices: short delays, each moved by an LFO of its own. */
class Chorus final : public EffectProcessor
{
public:
    explicit Chorus (double r) : rate (r), lines { Ring (0.08 * r), Ring (0.08 * r) } { lfos[1].phase = 0.33; lfos[2].phase = 0.67; }
    void process (const GlidingValues& v, const PlayInfo&, const float*, const float*, float* left, float* right, int n) noexcept override
    {
        const auto ms = static_cast<float> (rate * 0.001);
        const float shape = static_cast<float> (v.choice (chor::wave));
        for (std::size_t k = 0; k < 3; ++k)
        {
            const float target = static_cast<int> (k) <= v.choice (chor::voices) ? 1.0f : 0.0f;
            if (! ready) voices[k].value = target;
            voices[k].towards (target, n, rate);
        }
        if (! ready) wave.value = shape;
        wave.towards (shape, n, rate);
        ready = true;
        lows.prepare (v[chor::cross], rate);
        for (int i = 0; i < n; ++i)
        {
            const float depth = v.at (mod::depth, i, n) * ms, base = v.at (mod::delay, i, n) * ms, bend = wave.at (i, n);
            float power = 0;
            for (auto& b : voices) power += b.at (i, n) * b.at (i, n);
            const float level = 1.0f / std::sqrt (std::max (1.0f, power));
            for (std::size_t side = 0; side < 2; ++side)
            {
                auto& x = side == 0 ? left[i] : right[i];
                const float low = lows.take (side, x);
                lines[side].push (x - low);
                float sum = 0;
                for (std::size_t k = 0; k < 3; ++k)
                    if (const float share = voices[k].at (i, n); share > 0)
                        sum += share * lines[side].cubic (2.0f + base + depth * (0.5f + 0.5f * lfos[k].between (bend, side == 0 ? 0.0 : 0.5 * v[mod::stereo])));
                x = sum * level + low;
            }
            lfos[0].advance (v[mod::rate], rate);
            lfos[1].advance (v[chor::rate2], rate);
            lfos[2].advance (v[chor::rate3], rate);
        }
    }

private:
    double rate;
    std::array<Ring, 2> lines;
    std::array<Lfo, 3> lfos;
    std::array<Blend, 3> voices;
    Blend wave;
    LowKeeper lows;
    bool ready = false;
};

class Flanger final : public EffectProcessor
{
public:
    explicit Flanger (double r) : rate (r), lines { Ring (0.08 * r), Ring (0.08 * r) } {}
    void process (const GlidingValues& v, const PlayInfo&, const float*, const float*, float* left, float* right, int n) noexcept override
    {
        const auto ms = static_cast<float> (rate * 0.001);
        const float sign = v.choice (flang::invert) == 1 ? -1.0f : 1.0f;
        if (! ready) { polarity.value = sign; ready = true; }
        polarity.towards (sign, n, rate);
        lows.prepare (v[flang::cross], rate);
        for (int i = 0; i < n; ++i)
        {
            const float depth = v.at (mod::depth, i, n) * ms, base = v.at (mod::delay, i, n) * ms, amount = v.at (flang::feedback, i, n);
            const float open = 1.0f - 0.95f * v.at (flang::damping, i, n), shape = v.at (flang::shape, i, n);
            for (std::size_t side = 0; side < 2; ++side)
            {
                auto& x = side == 0 ? left[i] : right[i];
                const float low = lows.take (side, x);
                lines[side].push (x - low + last[side] * amount);
                const float out = lines[side].cubic (2.0f + base + depth * (0.5f + 0.5f * lfo.between (shape, side == 0 ? 0.0 : 0.5 * v[mod::stereo])));
                last[side] = open >= 1.0f ? out : last[side] + (out - last[side]) * open;
                x = out * polarity.at (i, n) + low;
            }
            lfo.advance (v[mod::rate], rate);
        }
    }

private:
    double rate;
    std::array<Ring, 2> lines;
    std::array<float, 2> last {};
    Lfo lfo;
    Blend polarity;
    LowKeeper lows;
    bool ready = false;
};

class Phaser final : public EffectProcessor
{
public:
    explicit Phaser (double r) : rate (r) {}
    void process (const GlidingValues& v, const PlayInfo&, const float*, const float*, float* left, float* right, int n) noexcept override
    {
        const int wanted = (v.choice (phase::stages) + 1) * 2;
        if (count == 0) count = wanted;
        if (wanted != count && fade.value == 0.0f) next = wanted;
        const bool changing = next > 0;
        if (changing) fade.towards (1.0f, n, rate);
        const int longest = std::max (count, next);
        for (int i = 0; i < n; ++i)
        {
            const float level = dbToGain (v.at (phase::output, i, n));
            const float amount = v.at (phase::feedback, i, n), centre = v.at (phase::centre, i, n), depth = v.at (phase::depth, i, n);
            for (std::size_t side = 0; side < 2; ++side)
            {
                const double hz = std::clamp (centre * std::exp2 (2.0 * depth * lfo.sine (side == 0 ? 0.0 : 0.5 * v[phase::stereo])), 20.0, rate * 0.45);
                const double t = std::tan (std::numbers::pi * hz / rate);
                const auto a = static_cast<float> ((t - 1.0) / (t + 1.0));
                auto& x = side == 0 ? left[i] : right[i];
                float y = x + last[side] * amount;
                float now = 0, later = 0;
                for (int k = 0; k < longest; ++k)
                {
                    auto& s = stages[side][static_cast<std::size_t> (k)];
                    const float out = a * y + s;
                    s = y - a * out;
                    y = out;
                    if (k + 1 == count) now = y;
                    if (k + 1 == next) later = y;
                }
                if (changing) now += (later - now) * fade.at (i, n);
                last[side] = now;
                x = now * level;
            }
            lfo.advance (v[phase::rate], rate);
        }
        if (changing && fade.value == 1.0f) { count = next; next = 0; fade = {}; }
    }

private:
    double rate;
    std::array<std::array<float, 12>, 2> stages {};
    int count = 0, next = 0;
    Blend fade;
    std::array<float, 2> last {};
    Lfo lfo;
};

// ---- Delay and reverb --------------------------------------------------------------

class Delay final : public EffectProcessor
{
public:
    explicit Delay (double r) : rate (r), lines { Ring (kMaxDelaySeconds * r), Ring (kMaxDelaySeconds * r) }
    {
        for (auto& side : smear) for (auto& d : side) d = Ring (0.06 * r);
    }
    void process (const GlidingValues& v, const PlayInfo& info, const float*, const float*, float* left, float* right, int n) noexcept override
    {
        const auto target = static_cast<float> (std::round (std::min (delaySeconds (v.to, info.bpm), kMaxDelaySeconds) * rate));
        if (length < 0) { length = target; spread = v[echo::spread]; mono.value = v.choice (echo::input) == 1 ? 1.0f : 0.0f; }
        const auto glide = static_cast<float> (1.0 - std::exp (-1.0 / (std::max (0.001, 0.001 * v[echo::smoothing]) * rate)));   // time changes bend the pitch, like tape
        const float low = onePole (v[echo::lowCut], rate), high = onePole (std::min (static_cast<double> (v[echo::highCut]), rate * 0.45), rate);
        const bool cross = v.choice (echo::pingPong) == 1, jumps = v.choice (echo::keepPitch) == 1;
        mono.towards (v.choice (echo::input) == 1 ? 1.0f : 0.0f, n, rate);
        const auto used = [&v] (int i) { return v.from[static_cast<std::size_t> (i)] != 0.0f || v.to[static_cast<std::size_t> (i)] != 0.0f; };
        const bool moves = used (echo::modDepth), smears = used (echo::diffusion), drives = used (echo::drive), tilts = used (echo::tone);
        const bool crushes = v[echo::bits] < 15.95f, holds = v[echo::rate] < 47900.0f, narrows = v.from[echo::width] != 1.0f || v.to[echo::width] != 1.0f;
        const float levels = std::exp2 (v[echo::bits] - 1.0f), tiltAt = onePole (1000.0, rate);
        const double step = std::min (1.0, v[echo::rate] / rate);
        const auto ms = static_cast<float> (0.001 * rate);
        for (int i = 0; i < n; ++i)
        {
            if (next < 0 && target != length)
            {
                if (jumps) next = target;                   // fade from one place to the other, at the same pitch
                else length = std::abs (target - length) < 0.01f ? target : length + (target - length) * glide;
            }
            if (next >= 0) jump += 1.0f / (30.0f * ms);
            const float sway = moves ? v.at (echo::modDepth, i, n) * ms * lfo.sine() : 0.0f, apart = 1.0f + v.at (echo::offset, i, n);
            bool sample = true;
            if (holds) { sample = (clock += step) >= 1.0; if (sample) clock -= std::floor (clock); }
            std::array<float, 2> tap;
            for (std::size_t s = 0; s < 2; ++s)
            {
                const float ratio = s == 0 ? 1.0f : apart;
                float x = lines[s].cubic (length * ratio + sway);
                if (next >= 0) x += (lines[s].cubic (next * ratio + sway) - x) * std::min (1.0f, jump);
                bright[s] += (x - bright[s]) * high;
                rumble[s] += (bright[s] - rumble[s]) * low;
                x = bright[s] - rumble[s];
                if (smears) x += (smeared (s, x, ms) - x) * v.at (echo::diffusion, i, n);
                if (holds) x = held[s] = sample ? x : held[s];
                if (crushes) x = std::trunc (x * levels) / levels;          // towards zero, so that echoes still die away
                tap[s] = x;
            }
            if (smears) spread += (v[echo::spread] - spread) * 0.0005f;
            const float amount = v.at (echo::feedback, i, n), one = mono.at (i, n);
            std::array<float, 2> back = tap;
            if (drives) for (auto& x : back) x = driven (v.at (echo::drive, i, n), v.at (echo::symmetry, i, n), v.choice (echo::clip) == 1, x);
            const float middle = 0.5f * (left[i] + right[i]);
            const float inLeft = cross ? middle : left[i] + (middle - left[i]) * one, inRight = cross ? 0.0f : right[i] + (middle - right[i]) * one;
            lines[0].push (inLeft + back[cross ? 1 : 0] * amount);
            lines[1].push (cross ? back[0] : inRight + back[1] * amount);
            if (tilts)
            {
                const float tilt = 9.0f * v.at (echo::tone, i, n), up = dbToGain (tilt), down = dbToGain (-tilt);
                for (std::size_t s = 0; s < 2; ++s) { dark[s] += (tap[s] - dark[s]) * tiltAt; tap[s] = dark[s] * down + (tap[s] - dark[s]) * up; }
            }
            if (narrows)
            {
                const float mid = 0.5f * (tap[0] + tap[1]), side = 0.5f * (tap[0] - tap[1]) * v.at (echo::width, i, n);
                tap = { mid + side, mid - side };
            }
            left[i] = tap[0];
            right[i] = tap[1];
            lfo.advance (v[echo::modRate], rate);
            if (jump >= 1.0f) { length = next; next = -1; jump = 0; }
        }
    }

private:
    /** Never louder than what goes in, so the feedback stays under control. */
    static float driven (float decibels, float symmetry, bool limit, float x) noexcept
    {
        const float drive = dbToGain (decibels), bias = 0.8f * symmetry, in = x * drive + bias;
        const float y = (limit ? std::clamp (in, -1.0f, 1.0f) - bias : std::tanh (in) - std::tanh (bias)) / drive;
        return x + (y - x) * std::min (1.0f, decibels / 3.0f);
    }
    float smeared (std::size_t s, float x, float ms) noexcept
    {
        constexpr std::array times { 5.3f, 11.9f, 19.7f };
        for (std::size_t k = 0; k < times.size(); ++k)
        {
            const float old = smear[s][k].linear ((0.15f + 1.85f * spread) * times[k] * (s == 0 ? 1.0f : 1.07f) * ms), fed = x + old * 0.6f;
            smear[s][k].push (fed);
            x = old - fed * 0.6f;
        }
        return x;
    }
    double rate, clock = 1;
    std::array<Ring, 2> lines;
    std::array<std::array<Ring, 3>, 2> smear;
    std::array<float, 2> bright {}, rumble {}, dark {}, held {};
    float length = -1, next = -1, jump = 0, spread = 0.5f;
    Lfo lfo;
    Blend mono;
};

/** Feedback delay network: eight lines mixed by a Hadamard matrix, fed through diffusers. */
class Reverb final : public EffectProcessor
{
public:
    explicit Reverb (double r) : rate (r), pre { Ring (0.33 * r), Ring (0.33 * r) }
    {
        for (std::size_t i = 0; i < lines.size(); ++i) lines[i] = Ring (kLengths[i] * 0.00155 * r + 32.0);
        for (std::size_t s = 0; s < 2; ++s)
            for (std::size_t i = 0; i < 4; ++i)
            {
                diffuserLength[s][i] = static_cast<std::size_t> (kDiffusers[i] * 0.001 * r) + s * 23;
                diffusers[s][i] = Ring (static_cast<double> (diffuserLength[s][i]) + 1.0);
            }
    }
    void process (const GlidingValues& v, const PlayInfo&, const float*, const float*, float* left, float* right, int n) noexcept override
    {
        const auto scale = (0.25f + 1.25f * v[verb::size]) * static_cast<float> (0.001 * rate);
        std::array<float, 8> gain;
        float energy = 0;
        for (std::size_t k = 0; k < 8; ++k)
        {
            gain[k] = std::pow (10.0f, -3.0f * static_cast<float> (kLengths[k]) * scale / static_cast<float> (rate) / std::max (0.05f, v[verb::decay]));
            energy += gain[k] * gain[k] / 8.0f;
        }
        const float level = std::sqrt (1.0f - energy) * 1.1f;       // long decays pile up, so feed them less
        const float damping = ! highCutOn (v[verb::damping]) ? 1.0f : onePole (std::min (static_cast<double> (v[verb::damping]), rate * 0.45), rate), low = onePole (v[verb::lowCut], rate);
        const auto glide = static_cast<float> (1.0 - std::exp (-1.0 / (0.1 * rate)));
        const std::array want { v.choice (verb::source) == 2 ? 0.0f : 1.0f, v.choice (verb::source) == 1 ? 0.0f : 1.0f };
        if (! ready) { for (std::size_t k = 0; k < 8; ++k) lengths[k] = static_cast<float> (kLengths[k]) * scale; for (std::size_t k = 0; k < 2; ++k) source[k].value = want[k]; ready = true; }
        for (std::size_t k = 0; k < 2; ++k) source[k].towards (want[k], n, rate);
        const bool splits = source[0].before != 1.0f || source[0].value != 1.0f || source[1].before != 1.0f || source[1].value != 1.0f;
        const float open = std::clamp ((20000.0f - v[verb::highCut]) / 1000.0f, 0.0f, 1.0f), high = onePole (std::min (static_cast<double> (v[verb::highCut]), rate * 0.45), rate);
        const bool shelf = v.from[verb::bass] != 1.0f || v.to[verb::bass] != 1.0f, reflects = v.from[verb::early] != 0.0f || v.to[verb::early] != 0.0f;
        const float below = onePole (v[verb::cross], rate);
        std::array<float, 8> bassGain;
        for (std::size_t k = 0; k < 8; ++k) bassGain[k] = std::pow (gain[k], 1.0f / std::max (0.1f, v[verb::bass]));

        for (int i = 0; i < n; ++i)
        {
            const float wait = 1.0f + v.at (verb::preDelay, i, n) * static_cast<float> (0.001 * rate);
            std::array<float, 2> in { left[i], right[i] }, first {};
            if (splits)
            {
                const float mid = 0.5f * (in[0] + in[1]) * source[0].at (i, n), side = 0.5f * (in[0] - in[1]) * source[1].at (i, n);
                in = { mid + side, mid - side };
            }
            const float smooth = 0.6f * v.at (verb::diffusion, i, n), room = lengths[0] / static_cast<float> (kLengths[0]);
            for (std::size_t s = 0; s < 2; ++s)
            {
                rumble[s] += (in[s] - rumble[s]) * low;
                in[s] -= rumble[s];
                bright[s] += (in[s] - bright[s]) * high;
                if (open > 0) in[s] += (bright[s] - in[s]) * open;
                pre[s].push (in[s]);
                in[s] = pre[s].linear (wait);
                if (reflects) for (std::size_t k = 0; k < kEarly[s].size(); ++k) first[s] += pre[s].linear (wait + kEarly[s][k] * room) * (k % 2 == 0 ? 0.6f : -0.6f) / (1.0f + 0.35f * static_cast<float> (k));
                for (std::size_t k = 0; k < 4; ++k)
                {
                    const float old = diffusers[s][k].whole (diffuserLength[s][k]), fed = in[s] + old * smooth;
                    diffusers[s][k].push (fed);
                    in[s] = old - fed * smooth;
                }
            }
            lfo.advance (v[verb::modRate], rate);
            const float sway = 16.0f * v.at (verb::modDepth, i, n), wander = lfo.sine() * sway + sway + 1.0f;
            std::array<float, 8> x;
            for (std::size_t k = 0; k < 8; ++k)
            {
                lengths[k] += (static_cast<float> (kLengths[k]) * scale - lengths[k]) * glide;
                const float out = lines[k].linear (lengths[k] + (k % 2 == 0 ? wander : 2.0f * (sway + 1.0f) - wander));
                damped[k] += (out - damped[k]) * damping;
                boom[k] += (damped[k] - boom[k]) * below;
                x[k] = shelf ? boom[k] * bassGain[k] + (damped[k] - boom[k]) * gain[k] : damped[k] * gain[k];
            }
            const float mid = 0.5f * (x[0] + x[1] + x[2] - x[3] + x[4] - x[5] - x[6] + x[7]) * level;
            const float side = 0.5f * (x[0] - x[1] + x[2] + x[3] - x[4] - x[5] + x[6] + x[7]) * level * v.at (verb::width, i, n);
            for (std::size_t span = 4; span > 0; span /= 2)        // fast Hadamard transform
                for (std::size_t base = 0; base < 8; base += span * 2)
                    for (std::size_t k = base; k < base + span; ++k)
                    {
                        const float a = x[k], b = x[k + span];
                        x[k] = a + b;
                        x[k + span] = a - b;
                    }
            for (std::size_t k = 0; k < 8; ++k) lines[k].push (x[k] * 0.35355339f + in[k % 2]);
            const float early = v.at (verb::early, i, n);
            left[i] = mid + side + first[0] * early;
            right[i] = mid - side + first[1] * early;
        }
    }

private:
    static constexpr std::array<std::array<float, 6>, 2> kEarly { { { 7.1f, 13.3f, 22.9f, 31.7f, 45.1f, 58.3f }, { 8.9f, 15.7f, 20.3f, 35.9f, 41.3f, 62.9f } } };   // ms at a size of 0.6
    static constexpr std::array<double, 8> kLengths { 29.7, 37.1, 41.1, 47.9, 53.3, 61.7, 71.9, 79.3 };   // ms, no common factors
    static constexpr std::array<double, 4> kDiffusers { 4.31, 3.17, 9.73, 7.39 };
    double rate;
    std::array<Ring, 2> pre;
    std::array<Ring, 8> lines {};
    std::array<std::array<Ring, 4>, 2> diffusers {};
    std::array<std::array<std::size_t, 4>, 2> diffuserLength {};
    std::array<float, 8> lengths {}, damped {}, boom {};
    std::array<float, 2> rumble {}, bright {};
    std::array<Blend, 2> source;                    // middle, sides
    Lfo lfo;
    bool ready = false;
};

// ---- The distortion rack ---------------------------------------------------------------

class DistortionRack final : public EffectProcessor
{
public:
    explicit DistortionRack (double r) : rate (r), blocker (svfShape (Curve::highpass, 8.0, 0.70710678, 0, r)), lines { Ring (0.06 * r), Ring (0.06 * r) } {}
    void process (const GlidingValues& v, const PlayInfo&, const float*, const float*, float* left, float* right, int n) noexcept override
    {
        // Another order or type of module cannot glide: the sound dips for a few milliseconds while it changes.
        const Setup wanted { v.choice (rack::place1), v.choice (rack::place2), v.choice (rack::place3), v.choice (rack::place4), v.choice (rack::distType), v.choice (rack::filtType), v.choice (rack::speakType) };
        const float safe = v.choice (rack::clip) == 1 ? 1.0f : 0.0f;
        if (! ready)
        {
            setup = wanted;
            clip.value = safe;
            for (std::size_t m = 0; m < 4; ++m) on[m].value = v.choice (rack::common (static_cast<RackModule> (m + 1), rack::on)) == 1 ? 1.0f : 0.0f;
            ready = true;
        }
        if (wanted != setup && open == 0.0f) { setup = wanted; clear(); }
        std::array<bool, 5> done {};
        for (int p = 0; p < kRackPlaces; ++p)
        {
            const auto k = static_cast<std::size_t> (std::clamp (setup[static_cast<std::size_t> (p)], 0, 4));
            if (k == 0 || std::exchange (done[k], true)) continue;
            const auto module = static_cast<RackModule> (k);
            const int in = rack::common (module, rack::in), mix = rack::common (module, rack::mix), out = rack::common (module, rack::out);
            auto& lit = on[k - 1];
            lit.towards (v.choice (rack::common (module, rack::on)) == 1 ? 1.0f : 0.0f, n, rate);
            std::array<float, 64> wetLeft, wetRight;
            static_assert (kMaxSegment <= 64);
            for (int i = 0; i < n; ++i)
            {
                const auto at = static_cast<std::size_t> (i);
                const float gain = dbToGain (v.at (in, i, n));
                wetLeft[at] = left[i] * gain;
                wetRight[at] = right[i] * gain;
            }
            switch (module)
            {
                case RackModule::none:       break;
                case RackModule::distortion: distort (v, wetLeft.data(), wetRight.data(), n); break;
                case RackModule::filter:     filter (v, wetLeft.data(), wetRight.data(), n); break;
                case RackModule::chorus:     sway (v, wetLeft.data(), wetRight.data(), n); break;
                case RackModule::speaker:    speak (v, wetLeft.data(), wetRight.data(), n); break;
            }
            for (int i = 0; i < n; ++i)
            {
                const auto at = static_cast<std::size_t> (i);
                const float share = v.at (mix, i, n) * lit.at (i, n), gain = dbToGain (v.at (out, i, n));
                left[i] += (wetLeft[at] * gain - left[i]) * share;
                right[i] += (wetRight[at] * gain - right[i]) * share;
            }
        }
        clip.towards (safe, n, rate);
        const float target = wanted == setup ? 1.0f : 0.0f;
        const auto most = static_cast<float> (1.0 / (0.004 * rate));
        const Bend bend { 0.7 };
        for (int i = 0; i < n; ++i)
        {
            open = std::clamp (target, open - most, open + most);
            for (std::size_t s = 0; s < 2; ++s)
            {
                auto& x = s == 0 ? left[i] : right[i];
                const float safeX = bend (x, clipped[s]);
                x += (safeX - x) * clip.at (i, n);
                x *= open;
            }
        }
    }

private:
    using Setup = std::array<int, 7>;
    static double bias (float asymmetry) noexcept { return 0.8 * asymmetry; }
    /** A tube is a soft shape off its centre, a fuzz a hard one with much more of everything. */
    static double apply (int type, double in, double& previous) noexcept
    {
        return type == 0 || type == 3 ? shaped (Soft(), in, previous) : type == 2 ? shaped (Fold(), in, previous) : shaped (Hard(), in, previous);
    }
    void clear() noexcept
    {
        for (auto* set : { &tone, &block, &first, &second }) set->fill ({});
        for (auto& side : cabinet) side.fill ({});
        echo.fill (0);
        colour.fill (0);
        struck = false;
    }
    void distort (const GlidingValues& v, float* left, float* right, int n) noexcept
    {
        const auto cut = svfShape (Curve::lowpass, v[rack::distTone], 0.70710678, 0, rate);
        const int type = setup[4];
        const double extra = type == 3 ? 0.45 : 0.0, boost = type == 4 ? 4.0 : 1.0;
        for (int i = 0; i < n; ++i)
        {
            const double drive = boost * dbToGain (v.at (rack::distDrive, i, n)), centre = bias (v.at (rack::distAsymmetry, i, n)) + extra;
            const double rest = type == 0 || type == 3 ? Soft::value (centre) : type == 2 ? Fold::value (centre) : Hard::value (centre);
            for (std::size_t s = 0; s < 2; ++s)
            {
                auto& x = s == 0 ? left[i] : right[i];
                const double in = x * drive + centre;
                if (! struck) last.fill (centre);
                struck = true;
                x = tone[s] (cut, block[s] (blocker, static_cast<float> (apply (type, in, last[s]) - rest)));
            }
        }
    }
    void filter (const GlidingValues& v, float* left, float* right, int n) noexcept
    {
        constexpr std::array curves { Curve::lowpass, Curve::lowpass, Curve::bandpass, Curve::highpass };
        const int type = std::clamp (setup[5], 0, 3);
        const double q = 0.5 * std::pow (30.0, v[rack::filtResonance]);
        for (int start = 0; start < n; start += 16)
        {
            const int count = std::min (16, n - start);
            const auto shape = svfShape (curves[static_cast<std::size_t> (type)], v.at (rack::filtCutoff, start + count - 1, n), q, 0, rate);
            const auto steeper = svfShape (Curve::lowpass, v.at (rack::filtCutoff, start + count - 1, n), 0.70710678, 0, rate);
            for (int i = start; i < start + count; ++i)
                for (std::size_t s = 0; s < 2; ++s)
                {
                    auto& x = s == 0 ? left[i] : right[i];
                    x = first[s] (shape, x);
                    if (type == 1) x = second[s] (steeper, x);
                }
        }
    }
    void sway (const GlidingValues& v, float* left, float* right, int n) noexcept
    {
        const auto ms = static_cast<float> (0.001 * rate);
        const float bright = highCutOn (v[rack::chorColour]) ? onePole (std::min (static_cast<double> (v[rack::chorColour]), rate * 0.45), rate) : 1.0f;
        for (int i = 0; i < n; ++i)
        {
            const float base = 2.0f + v.at (rack::chorDelay, i, n) * ms, depth = v.at (rack::chorDepth, i, n) * ms, amount = v.at (rack::chorFeedback, i, n);
            for (std::size_t s = 0; s < 2; ++s)
            {
                auto& x = s == 0 ? left[i] : right[i];
                lines[s].push (x + echo[s] * amount);
                echo[s] = lines[s].cubic (base + depth * (0.5f + 0.5f * lfo.sine (s == 0 ? 0.0 : 0.25)));
                x = colour[s] += (echo[s] - colour[s]) * bright;
            }
            lfo.advance (v[rack::chorSpeed], rate);
        }
    }
    void speak (const GlidingValues& v, float* left, float* right, int n) noexcept
    {
        struct Box { double low, high, bodyHz, bodyDb, biteHz, biteDb; };
        constexpr std::array<Box, 5> boxes { { { 85, 5200, 180, 3, 2600, 5 }, { 65, 4300, 115, 5, 3000, 4 }, { 35, 2800, 80, 5, 900, 3 }, { 320, 4000, 700, 2, 1500, 8 }, { 420, 3100, 900, 3, 1900, 6 } } };
        const auto& b = boxes[static_cast<std::size_t> (std::clamp (setup[6], 0, 4))];
        const std::array shapes { svfShape (Curve::highpass, b.low, 0.8, 0, rate), svfShape (Curve::bell, b.bodyHz, 1.0, b.bodyDb, rate),
                                  svfShape (Curve::bell, b.biteHz, 1.2, b.biteDb, rate), svfShape (Curve::lowpass, b.high, 0.54, 0, rate), svfShape (Curve::lowpass, b.high, 1.31, 0, rate) };
        const auto widen = [] (float& l, float& r, float width) { const float mid = 0.5f * (l + r), side = 0.5f * (l - r) * width; l = mid + side; r = mid - side; };
        for (int i = 0; i < n; ++i)
        {
            widen (left[i], right[i], v.at (rack::speakIn, i, n));
            for (std::size_t s = 0; s < 2; ++s) for (std::size_t k = 0; k < shapes.size(); ++k) { auto& x = s == 0 ? left[i] : right[i]; x = cabinet[s][k] (shapes[k], x); }
            widen (left[i], right[i], v.at (rack::speakOut, i, n));
        }
    }

    double rate;
    SvfShape blocker;
    Setup setup {};
    float open = 1;
    bool ready = false, struck = false;
    Blend clip;
    std::array<Blend, 4> on;
    std::array<double, 2> last {}, clipped {};
    std::array<Svf, 2> tone {}, block {}, first {}, second {};
    std::array<std::array<Svf, 5>, 2> cabinet {};
    std::array<Ring, 2> lines;
    std::array<float, 2> echo {}, colour {};
    Lfo lfo;
};
}

double delaySeconds (const EffectValues& v, double bpm) noexcept
{
    // Lengths in quarter notes, matching the choices in EffectInfo.
    constexpr std::array beats { 0.0, 0.125, 1.0 / 6.0, 0.25, 1.0 / 3.0, 0.375, 0.5, 0.75, 2.0 / 3.0, 1.0, 1.5, 2.0 };
    const auto sync = static_cast<std::size_t> (std::clamp (static_cast<int> (v[echo::sync] + 0.5f), 0, static_cast<int> (beats.size()) - 1));
    return sync == 0 ? v[echo::time] * 0.001 : beats[sync] * 60.0 / bpm;
}

float transferCurve (EffectType type, const EffectValues& v, float in) noexcept
{
    const auto x = [&v] (int i) { return v[static_cast<std::size_t> (i)]; };
    switch (type)
    {
        case EffectType::compressor:
        {
            const float over = in - x (comp::threshold), knee = x (comp::knee), slope = 1.0f - 1.0f / std::max (1.0f, x (comp::ratio));
            const float taken = over >= knee * 0.5f ? slope * over : over > -knee * 0.5f ? slope * (over + knee * 0.5f) * (over + knee * 0.5f) / (2.0f * knee) : 0.0f;
            return in - taken + x (comp::makeup);
        }
        case EffectType::limiter: return std::min (in + x (lim::gain), x (lim::ceiling));
        case EffectType::clipper: return static_cast<float> (Bend { bendFrom (x (clipp::threshold)) }.value (in)) * dbToGain (x (clipp::post));
        case EffectType::saturation:
        {
            const double bias = 0.8 * x (sat::warmth);
            return static_cast<float> (std::tanh (in * dbToGain (x (sat::drive)) + bias) - std::tanh (bias)) * dbToGain (x (sat::output));
        }
        case EffectType::distortion:
        {
            const int shape = static_cast<int> (x (dist::shape) + 0.5f);
            const double bias = Distortion::kMostBias * x (dist::asymmetry);
            return static_cast<float> (Distortion::atRest (shape, in * dbToGain (x (dist::drive)) + bias) - Distortion::atRest (shape, bias)) * dbToGain (x (dist::output));
        }
        default: return in;
    }
}

std::unique_ptr<EffectProcessor> makeEffect (EffectType type, double rate)
{
    switch (type)
    {
        case EffectType::none:
        case EffectType::plugin:     break;             // plugins come from the host
        case EffectType::equalizer:  return std::make_unique<Equalizer> (rate);
        case EffectType::compressor: return std::make_unique<Compressor> (rate);
        case EffectType::limiter:    return std::make_unique<Limiter> (rate);
        case EffectType::filter:     return std::make_unique<Filter> (rate);
        case EffectType::distortion: return std::make_unique<Distortion> (rate);
        case EffectType::saturation: return std::make_unique<Saturation> (rate);
        case EffectType::bitcrusher: return std::make_unique<Bitcrusher> (rate);
        case EffectType::chorus:     return std::make_unique<Chorus> (rate);
        case EffectType::flanger:    return std::make_unique<Flanger> (rate);
        case EffectType::phaser:     return std::make_unique<Phaser> (rate);
        case EffectType::delay:      return std::make_unique<Delay> (rate);
        case EffectType::reverb:     return std::make_unique<Reverb> (rate);
        case EffectType::stereo:     return std::make_unique<Stereo> (rate);
        case EffectType::clipper:    return std::make_unique<SoftClipper>();
        case EffectType::rack:       return std::make_unique<DistortionRack> (rate);
    }
    return nullptr;
}

float equalizerGainDb (const EffectValues& v, double hz, double rate) noexcept
{
    const auto shapes = equalizerShapes (v, rate);
    double total = v[eq::output];
    for (std::size_t i = 0; i < shapes.s.size(); ++i)
    {
        if ((i == 0 && ! lowCutOn (v[eq::lowCut])) || (i + 1 == shapes.s.size() && ! highCutOn (v[eq::highCut]))) continue;
        const auto& s = shapes.s[i];
        const std::complex<double> w (0.0, std::tan (std::numbers::pi * std::min (hz, rate * 0.499) / rate) / s.g);
        const auto low = 1.0 / (1.0 + static_cast<double> (s.k) * w + w * w), band = w * low;
        total += 20.0 * std::log10 (std::max (1.0e-9, std::abs (static_cast<double> (s.m0) + static_cast<double> (s.m1) * band + static_cast<double> (s.m2) * low)));
    }
    return static_cast<float> (total);
}
} // namespace son
