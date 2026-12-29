// Turns text, SVG, pictures and OBJ models into line segments that fit inside a unit circle.
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <map>
#include <set>

namespace qla {

struct Segment { float ax, ay, az, bx, by, bz; };
using Shape = std::vector<Segment>;          // y points up
constexpr size_t maxSegments = 4000;

inline Shape fit (Shape s)
{
    if (s.size() > maxSegments)              // thin evenly instead of cutting the end off
    {
        Shape thinned;
        for (size_t i = 0; i < maxSegments; ++i) thinned.push_back (s[i * s.size() / maxSegments]);
        s.swap (thinned);
    }
    if (s.empty()) return s;
    float lo[3] { 1e9f, 1e9f, 1e9f }, hi[3] { -1e9f, -1e9f, -1e9f };
    for (auto& g : s)
        for (auto* p : { &g.ax, &g.bx })
            for (int i = 0; i < 3; ++i) { lo[i] = std::min (lo[i], p[i]); hi[i] = std::max (hi[i], p[i]); }
    const float c[3] { (lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2 };
    float radius = 1e-9f;
    for (auto& g : s)
        for (auto* p : { &g.ax, &g.bx })
        {
            for (int i = 0; i < 3; ++i) p[i] -= c[i];
            radius = std::max (radius, std::sqrt (p[0] * p[0] + p[1] * p[1] + p[2] * p[2]));
        }
    for (auto& g : s)
        for (auto* p : { &g.ax, &g.bx })
            for (int i = 0; i < 3; ++i) p[i] /= radius;
    return s;
}

inline Shape fromPath (const juce::Path& path)     // screen coordinates, y down
{
    Shape s;
    juce::PathFlatteningIterator it (path, {}, std::max (0.01f, path.getBounds().getWidth() / 500.0f));
    while (it.next() && s.size() < 100000)
        s.push_back ({ it.x1, -it.y1, 0, it.x2, -it.y2, 0 });
    return fit (std::move (s));
}

inline Shape fromText (const juce::String& text)
{
    juce::GlyphArrangement glyphs;
    glyphs.addLineOfText (juce::Font (juce::FontOptions (100.0f, juce::Font::bold)), text.substring (0, 24), 0, 0);
    juce::Path path;
    glyphs.createPath (path);
    return fromPath (path);
}

inline Shape builtIn (int which)
{
    juce::Path p;
    switch (which)
    {
        case 0: p.addEllipse (-1, -1, 2, 2); break;
        case 1: p.addRectangle (-1.0f, -1.0f, 2.0f, 2.0f); break;
        case 2: p.addStar ({}, 5, 0.45f, 1.0f); break;
        case 3: p.startNewSubPath (0, 0.9f);
                p.cubicTo (-1.6f, -0.1f, -0.7f, -1.2f, 0, -0.4f);
                p.cubicTo (0.7f, -1.2f, 1.6f, -0.1f, 0, 0.9f); break;
        default:
        {
            Shape cube;
            for (int a = 0; a < 8; ++a)
                for (int bit : { 1, 2, 4 })
                    if ((a & bit) == 0)
                    {
                        auto v = [] (int i, int m) { return (i & m) ? 1.0f : -1.0f; };
                        const int b = a | bit;
                        cube.push_back ({ v (a, 1), v (a, 2), v (a, 4), v (b, 1), v (b, 2), v (b, 4) });
                    }
            return fit (cube);
        }
    }
    return fromPath (p);
}

inline Shape fromObj (const juce::String& content)
{
    std::vector<std::array<float, 3>> points;
    std::set<std::pair<int, int>> seen;
    Shape s;
    for (const auto& line : juce::StringArray::fromLines (content))
    {
        auto t = juce::StringArray::fromTokens (line.trim(), " \t", "");
        t.removeEmptyStrings();
        if (t.size() < 3) continue;
        if (t[0] == "v" && t.size() >= 4)
            points.push_back ({ t[1].getFloatValue(), t[2].getFloatValue(), t[3].getFloatValue() });
        else if (t[0] == "f" || t[0] == "l")
        {
            const int count = t.size() - 1, edges = t[0] == "f" ? count : count - 1;
            auto index = [&] (int i)
            {
                const int n = t[1 + i % count].getIntValue();     // "7/2/3" reads as 7
                return n < 0 ? (int) points.size() + n : n - 1;
            };
            for (int i = 0; i < edges && s.size() < 100000; ++i)
            {
                const int a = index (i), b = index (i + 1);
                if (a < 0 || b < 0 || a >= (int) points.size() || b >= (int) points.size() || a == b) continue;
                if (! seen.insert (std::minmax (a, b)).second) continue;
                const auto& p = points[(size_t) a]; const auto& q = points[(size_t) b];
                s.push_back ({ p[0], p[1], p[2], q[0], q[1], q[2] });
            }
        }
    }
    return fit (std::move (s));
}

// Traces the outlines between dark and light areas. Best with logos, drawings and silhouettes.
inline Shape fromImage (const juce::Image& source)
{
    if (! source.isValid()) return {};
    const float scale = std::min (1.0f, 240.0f / (float) std::max (source.getWidth(), source.getHeight()));
    const auto image = source.rescaled (std::max (1, juce::roundToInt ((float) source.getWidth() * scale)),
                                        std::max (1, juce::roundToInt ((float) source.getHeight() * scale)));
    const int w = image.getWidth() + 2, h = image.getHeight() + 2;
    std::vector<float> light ((size_t) (w * h), 1.0f);       // transparent counts as white
    float lo = 1, hi = 0;
    for (int y = 0; y < image.getHeight(); ++y)
        for (int x = 0; x < image.getWidth(); ++x)
        {
            const auto c = image.getPixelAt (x, y);
            const float a = c.getFloatAlpha();
            const float v = a * (0.299f * c.getFloatRed() + 0.587f * c.getFloatGreen() + 0.114f * c.getFloatBlue()) + 1 - a;
            light[(size_t) ((y + 1) * w + x + 1)] = v;
            lo = std::min (lo, v); hi = std::max (hi, v);
        }
    if (hi - lo < 0.05f) return {};
    const float cut = (lo + hi) / 2;
    std::vector<char> edge ((size_t) (w * h), 0);
    for (int y = 1; y < h - 1; ++y)
        for (int x = 1; x < w - 1; ++x)
        {
            const auto i = (size_t) (y * w + x);
            if (light[i] < cut)
                edge[i] = light[i - 1] >= cut || light[i + 1] >= cut || light[i - (size_t) w] >= cut || light[i + (size_t) w] >= cut;
        }

    Shape s;
    const int dx[] { 1, 0, -1, 0, 1, -1, -1, 1 }, dy[] { 0, 1, 0, -1, 1, 1, -1, -1 };
    for (int start = 0; start < w * h; ++start)
    {
        if (! edge[(size_t) start]) continue;
        std::vector<juce::Point<float>> line;
        for (int at = start; at >= 0;)
        {
            edge[(size_t) at] = 0;
            line.push_back ({ (float) (at % w), (float) (at / w) });
            int next = -1;
            for (int d = 0; d < 8 && next < 0; ++d)
            {
                const int n = at + dy[d] * w + dx[d];
                if (n >= 0 && n < w * h && edge[(size_t) n]) next = n;
            }
            at = next;
        }
        if (line.size() < 6) continue;
        if (line.front().getDistanceFrom (line.back()) < 2.5f) line.push_back (line.front());
        for (size_t i = 0; i + 1 < line.size(); i += 3)        // every third pixel smooths the steps
        {
            const auto a = line[i], b = line[std::min (i + 3, line.size() - 1)];
            s.push_back ({ a.x, -a.y, 0, b.x, -b.y, 0 });
        }
    }
    return fit (std::move (s));
}

inline Shape fromFile (const juce::File& file)
{
    if (file.getSize() > 20 * 1024 * 1024) return {};
    if (file.hasFileExtension ("obj")) return fromObj (file.loadFileAsString());
    if (file.hasFileExtension ("svg"))
    {
        if (auto xml = juce::parseXML (file))
            if (auto drawing = juce::Drawable::createFromSVG (*xml))
                return fromPath (drawing->getOutlineAsPath());
        return {};
    }
    return fromImage (juce::ImageFileFormat::loadFrom (file));
}

} // namespace qla
