#include "PlaybackRateTimeline.h"
#include <cassert>
#include <cstdlib>
#include <iostream>
#include <limits>

int main()
{
    using T = PlaybackRateTimeline;
    constexpr T::Time sec = 10000000;
    T timeline;
    assert(timeline.ToMedia(-sec) == -sec);
    assert(timeline.ToMedia(3 * sec) == 3 * sec);
    assert(timeline.Schedule(2 * sec, 2 * sec, 1.1));
    assert(timeline.ToMedia(2 * sec) == 2 * sec);
    assert(timeline.ToMedia(3 * sec) == 31 * sec / 10);
    assert(timeline.Schedule(4 * sec, 42 * sec / 10, 0.9));
    assert(timeline.ToMedia(4 * sec) == 42 * sec / 10);
    assert(timeline.ToMedia(5 * sec) == 51 * sec / 10);
    assert(timeline.Schedule(6 * sec, 6 * sec, 1.0));
    for (T::Time x = -sec; x < 10 * sec; x += 10001) {
        assert(std::llabs(timeline.ToPhysical(timeline.ToMedia(x)) - x) <= 1);
        assert(timeline.ToMedia(x + 10001) >= timeline.ToMedia(x));
    }
    // Small and larger errors must be corrected without a clock jump.
    timeline.Reset();
    assert(timeline.Schedule(sec, sec + 100000, 1.2));
    assert(timeline.ToMedia(sec) == sec);
    assert(timeline.ToMedia(2 * sec) == 2 * sec + sec / 5 + 100000);
    auto mid = timeline.ToMedia(sec + sec / 2);
    assert(timeline.Schedule(sec + sec / 2, mid, 0.8));
    assert(timeline.ToMedia(sec + sec / 2) == mid);
    assert(timeline.ToMedia(2 * sec + sec / 2) == mid + 8 * sec / 10);
    timeline.Reset();
    assert(timeline.Schedule(sec, sec + sec / 4, 1.0));
    assert(timeline.ToMedia(sec) == sec);
    assert(timeline.ToMedia(20 * sec) == 20 * sec + sec / 4);
    assert(timeline.Schedule(20 * sec, 20 * sec, 1.0));
    assert(timeline.ToMedia(40 * sec) == 40 * sec);
    // Rejected input must not change the existing map.
    assert(!timeline.Schedule(-1, 0, 1.0));
    assert(!timeline.Schedule(sec, sec, 0.0));
    assert(!timeline.Schedule(sec, sec, std::numeric_limits<double>::quiet_NaN()));
    auto previous = timeline.ToMedia(41 * sec);
    assert(!timeline.Schedule(41 * sec, 141 * sec, 1.0));
    assert(timeline.ToMedia(41 * sec) == previous);
    timeline.Reset();
    assert(timeline.Schedule(0, 0, 1.5));
    assert(timeline.ToMedia(sec) == 15 * sec / 10);
    // Several hours of rapid changes; pruning cannot affect queued time.
    timeline.Reset();
    for (int i = 1; i <= 100000; ++i) {
        const T::Time now = i * (sec / 5);
        const auto media = timeline.ToMedia(now);
        const double rate = 0.5 + (i % 16) * 0.1;
        assert(timeline.Schedule(now, media, rate));
        assert(timeline.ToMedia(now) == media);
        const auto future = timeline.ToMedia(now + sec);
        timeline.PruneBefore(now - 60 * sec);
        assert(timeline.ToMedia(now + sec) == future);
        assert(std::llabs(timeline.ToPhysical(future) - now - sec) <= 1);
        assert(timeline.SegmentCount() <= 302);
    }
    assert(!timeline.Schedule(0, 0, 1.0));
    timeline.Reset();
    assert(timeline.ToMedia(7 * sec) == 7 * sec);
    std::cout << "PlaybackRateTimeline tests passed (100000 transitions)\n";
}
