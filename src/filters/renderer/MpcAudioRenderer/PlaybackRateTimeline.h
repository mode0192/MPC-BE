#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <vector>

// Maps physical output time to the original graph stream time. Both domains
// use DirectShow's 100 ns units. The caller serializes access to the timeline.
class PlaybackRateTimeline
{
public:
    using Time = std::int64_t;

private:
    struct Segment {
        Time physical;
        Time media;
        double rate;
    };
    std::vector<Segment> m_segments{{0, 0, 1.0}};

    static Time Scale(Time time, double rate)
    {
        return static_cast<Time>(std::llround(static_cast<double>(time) * rate));
    }

public:
    void Reset()
    {
        m_segments.assign(1, {0, 0, 1.0});
    }

    Time ToMedia(Time physical) const
    {
        const auto it = std::upper_bound(m_segments.begin(), m_segments.end(), physical,
            [](Time t, const Segment& s) { return t < s.physical; });
        const auto& s = it == m_segments.begin() ? m_segments.front() : *std::prev(it);
        return s.media + Scale(physical - s.physical, s.rate);
    }

    Time ToPhysical(Time media) const
    {
        const auto it = std::upper_bound(m_segments.begin(), m_segments.end(), media,
            [](Time t, const Segment& s) { return t < s.media; });
        const auto& s = it == m_segments.begin() ? m_segments.front() : *std::prev(it);
        return s.physical + Scale(media - s.media, 1.0 / s.rate);
    }

    // Schedule a continuous change at an output boundary, replacing any
    // future (not yet audible) corrections. Small tempo-filter rounding
    // errors are removed gradually rather than jumping the reference clock.
    bool Schedule(Time physical, Time media, double rate)
    {
        if (physical < 0 || !std::isfinite(rate) || rate < 0.25 || rate > 4.0) {
            return false;
        }
        const auto current = ToMedia(physical);
        const auto first = std::lower_bound(m_segments.begin(), m_segments.end(), physical,
            [](const Segment& s, Time t) { return s.physical < t; });
        m_segments.erase(first, m_segments.end());
        if (m_segments.empty() && physical > 0) {
            m_segments.push_back({0, 0, 1.0});
        }

        constexpr Time correctionWindow = 10000000; // 1 second
        const auto error = media - current;
        const double correction = std::clamp(static_cast<double>(error) / correctionWindow,
            -rate * 0.02, rate * 0.02);
        if (std::abs(error) <= 10000 || correction == 0.0) { // <= 1 ms
            m_segments.push_back({physical, current, rate});
        } else {
            const double adjusted = rate + correction;
            m_segments.push_back({physical, current, adjusted});
            m_segments.push_back({physical + correctionWindow,
                current + Scale(correctionWindow, adjusted), rate});
        }
        return true;
    }
};
