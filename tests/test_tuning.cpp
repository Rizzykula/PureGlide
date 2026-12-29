#include "../src/Tuning.h"
#include <cstdio>
using namespace pg;

static int failures = 0;
#define CHECK(x) do { if (! (x)) { std::printf ("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)
static bool near (float a, float b) { return std::abs (a - b) < 0.02f; }

static std::array<bool, 128> chord (std::initializer_list<int> notes)
{
    std::array<bool, 128> h {};
    for (int n : notes) h[(size_t) n] = true;
    return h;
}

int main()
{
    Table t {}, zero {};
    for (const auto& p : presets())
        for (int i = 0; i < 12; ++i) CHECK (parseRatio (p.ratios[(size_t) i], t[(size_t) i]));

    for (int i = 0; i < 12; ++i) parseRatio (presets()[0].ratios[(size_t) i], t[(size_t) i]);
    CHECK (near (offsetCents (64, 0, t, zero, 1.0f), -13.69f));   // major third
    CHECK (near (offsetCents (67, 0, t, zero, 1.0f), 1.955f));    // fifth
    CHECK (near (offsetCents (63, 0, t, zero, 1.0f), 15.64f));    // minor third
    CHECK (near (offsetCents (60, 0, t, zero, 1.0f), 0.0f));      // root stays put
    CHECK (near (offsetCents (64, 0, t, zero, 0.5f), -6.84f));
    CHECK (near (offsetCents (59, 0, t, zero, 1.0f), -11.73f));   // below the root

    float c = 42;
    CHECK (! parseRatio ("abc", c) && ! parseRatio ("3/0", c) && ! parseRatio ("5/1", c)
           && ! parseRatio ("3/2x", c) && ! parseRatio ("nan", c) && c == 42);
    CHECK (parseRatio ("3:2", c) && near (c, 701.955f));

    RootFinder f;
    CHECK (f.find (chord ({ 60, 64, 67 }), RootMode::Chord, 0) == 0);       // C
    CHECK (f.find (chord ({ 64, 67, 72 }), RootMode::Chord, 0) == 0);       // C/E
    CHECK (f.find (chord ({ 67, 72, 76 }), RootMode::Chord, 0) == 0);       // C/G
    CHECK (f.find (chord ({ 57, 60, 64 }), RootMode::Chord, 0) == 9);       // Am
    CHECK (f.find (chord ({ 62, 65, 69, 72 }), RootMode::Chord, 0) == 2);   // Dm7
    CHECK (f.find (chord ({ 55, 59, 62, 65 }), RootMode::Chord, 0) == 7);   // G7
    CHECK (f.find (chord ({ 64, 67, 72 }), RootMode::Lowest, 0) == 4);
    CHECK (f.find (chord ({}), RootMode::Lowest, 0) == 4);                  // remembered
    CHECK (f.find (chord ({ 60 }), RootMode::FixedKey, 5) == 5);
    f.reset(); f.noteOn (62); f.noteOn (62); f.noteOn (69);
    CHECK (f.find (chord ({ 69 }), RootMode::MostPlayed, 0) == 2);

    Glide g; g.jump (0); g.setTarget (10);
    CHECK (near (g.advance (0.05f, 0.1f, false), 5));
    CHECK (near (g.advance (0.10f, 0.1f, false), 10));
    g.setTarget (0); CHECK (near (g.advance (0.001f, 0.0f, true), 0));

    std::printf (failures ? "%d failure(s)\n" : "all tests passed\n", failures);
    return failures != 0;
}
