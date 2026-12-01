#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <new>
#include <vector>

// Maps physical output time to graph stream time, in 100 ns units.
// The caller serializes access and discards history after it is presented.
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
        m_segments.resize(1);
        m_segments.front() = {0, 0, 1.0};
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

    // Only prune history which can no longer be used by pending samples.
    // Keep the segment covering the cutoff so the remaining map is unchanged.
    void PruneBefore(Time physical)
    {
        const auto it = std::upper_bound(m_segments.begin(), m_segments.end(), physical,
            [](Time t, const Segment& s) { return t < s.physical; });
        if (it != m_segments.begin()) {
            m_segments.erase(m_segments.begin(), std::prev(it));
        }
    }

    std::size_t SegmentCount() const { return m_segments.size(); }

    // Replace future corrections without changing already presented time.
    // Correct the full accumulated tempo error continuously, not just the
    // portion that fits in a fixed one-second correction window.
    bool Schedule(Time physical, Time media, double rate)
    {
        if (physical < 0 || physical < m_segments.front().physical
                || !std::isfinite(rate) || rate < 0.25 || rate > 4.0) {
            return false;
        }
        const auto current = ToMedia(physical);
        const auto error = static_cast<double>(media) - static_cast<double>(current);
        constexpr Time second = 10000000;
        const double maxCorrection = rate * 0.02;
        const double secondsNeeded = std::abs(error) / maxCorrection / second;
        // A very large timestamp discontinuity needs a normal graph restart,
        // not a long, potentially visible clock correction.
        if (secondsNeeded > 60.0) {
            return false;
        }
        const Time window = std::max(second, static_cast<Time>(std::ceil(std::abs(error) / maxCorrection)));
        const auto first = std::lower_bound(m_segments.begin(), m_segments.end(), physical,
            [](const Segment& s, Time t) { return s.physical < t; });
        const auto index = static_cast<std::size_t>(first - m_segments.begin());
        // Reserve before erasing: allocation failure must leave the map intact.
        try {
            m_segments.reserve(index + 2);
        } catch (const std::bad_alloc&) {
            return false;
        }
        m_segments.erase(m_segments.begin() + index, m_segments.end());
        if (std::abs(error) <= 10000) {
            m_segments.push_back({physical, current, rate});
        } else {
            const double adjusted = rate + error / window;
            m_segments.push_back({physical, current, adjusted});
            m_segments.push_back({physical + window,
                current + Scale(window, adjusted), rate});
        }
        return true;
    }
};
