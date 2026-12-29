// PureGlide tuning engine. Plain C++17, no framework, real-time safe (no allocation).
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <string>

namespace pg {

enum class RootMode { Chord = 0, Lowest, MostPlayed, FixedKey };

using Table = std::array<float, 12>;   // cents above the root for each semitone interval

struct Preset { const char* name; std::array<const char*, 12> ratios; };

// A ratio field accepts "a/b", "a:b" or a plain number of cents such as "696.58".
inline const std::array<Preset, 5>& presets()
{
    static const std::array<Preset, 5> p {{
        { "5-limit just", { "1/1","16/15","9/8","6/5","5/4","4/3","45/32","3/2","8/5","5/3","9/5","15/8" } },
        { "7-limit just", { "1/1","15/14","8/7","7/6","5/4","4/3","7/5","3/2","8/5","5/3","7/4","15/8" } },
        { "Pythagorean",  { "1/1","256/243","9/8","32/27","81/64","4/3","729/512","3/2","128/81","27/16","16/9","243/128" } },
        { "1/4-comma meantone", { "0","76.05","193.16","310.26","386.31","503.42","579.47","696.58","772.63","889.74","1006.84","1082.89" } },
        { "12-TET", { "0","100","200","300","400","500","600","700","800","900","1000","1100" } },
    }};
    return p;
}

// Returns false and leaves `cents` untouched if the text is not a usable value within 0..1200.
inline bool parseRatio (const std::string& text, float& cents)
{
    const char* s = text.c_str();
    char* end = nullptr;
    const double a = std::strtod (s, &end);
    if (end == s) return false;
    double result = a;
    if (*end == '/' || *end == ':')
    {
        const char* s2 = end + 1;
        const double b = std::strtod (s2, &end);
        if (end == s2 || a <= 0.0 || b <= 0.0) return false;
        result = 1200.0 * std::log2 (a / b);
    }
    while (*end == ' ') ++end;
    if (*end != '\0' || ! std::isfinite (result) || result < -0.001 || result > 1200.001) return false;
    cents = (float) result;
    return true;
}

// Picks a root pitch class (0..11) from the held notes.
class RootFinder
{
public:
    void noteOn (int note)
    {
        for (auto& w : weight) w *= 0.92f;     // older notes slowly count for less
        weight[(size_t) (note % 12)] += 1.0f;
    }

    void reset() { weight.fill (0.0f); last = 0; }

    // held[n] is true if MIDI note n is sounding.
    int find (const std::array<bool, 128>& held, RootMode mode, int key)
    {
        if (mode == RootMode::FixedKey) return last = key;

        int lowest = -1;
        std::array<bool, 12> pc {};
        for (int n = 0; n < 128; ++n)
            if (held[(size_t) n]) { if (lowest < 0) lowest = n; pc[(size_t) (n % 12)] = true; }

        if (lowest < 0) return last;           // nothing held: keep the previous root

        if (mode == RootMode::Lowest) return last = lowest % 12;

        if (mode == RootMode::MostPlayed)
        {
            int best = 0;
            for (int i = 1; i < 12; ++i) if (weight[(size_t) i] > weight[(size_t) best]) best = i;
            return last = best;
        }

        // Chord: score each held pitch class as a candidate root, so inversions resolve correctly.
        static constexpr int score[12] = { 0, -3, 1, 4, 5, 0, -2, 10, 0, 1, 3, 2 };
        int best = lowest % 12, bestScore = -1000;
        for (int r = 0; r < 12; ++r)
        {
            if (! pc[(size_t) r]) continue;
            int s = (r == lowest % 12) ? 3 : 0;
            for (int i = 1; i < 12; ++i) if (pc[(size_t) ((r + i) % 12)]) s += score[i];
            if (s > bestScore) { bestScore = s; best = r; }
        }
        return last = best;
    }

private:
    std::array<float, 12> weight {};
    int last = 0;
};

// Distance in cents from the 12-TET pitch of `note` to its retuned pitch.
inline float offsetCents (int note, int root, const Table& ratios, const Table& detune, float amount)
{
    const int interval = ((note - root) % 12 + 12) % 12;
    return amount * (ratios[(size_t) interval] - 100.0f * (float) interval + detune[(size_t) interval]);
}

// Constant-time slide toward a target.
struct Glide
{
    float current = 0, target = 0, start = 0, progress = 1;

    void jump (float v) { current = target = start = v; progress = 1; }

    void setTarget (float v)
    {
        if (std::abs (v - target) < 1.0e-4f) return;
        start = current; target = v; progress = 0;
    }

    float advance (float seconds, float glideSeconds, bool smooth)
    {
        if (progress < 1.0f)
        {
            progress = glideSeconds <= 0.0f ? 1.0f : std::min (1.0f, progress + seconds / glideSeconds);
            const float t = smooth ? progress * progress * (3.0f - 2.0f * progress) : progress;
            current = start + (target - start) * t;
        }
        return current;
    }
};

} // namespace pg
