#include "PlaybackRateTimeline.h"
#include <cassert>
#include <cstdlib>
#include <iostream>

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
    // An anchor mismatch is corrected continuously over one second.
    timeline.Reset();
    assert(timeline.Schedule(sec, sec + 100000, 1.2));
    assert(timeline.ToMedia(sec) == sec);
    assert(timeline.ToMedia(2 * sec) == 2 * sec + sec / 5 + 100000);
    auto mid = timeline.ToMedia(sec + sec / 2);
    assert(timeline.Schedule(sec + sec / 2, mid, 0.8));
    assert(timeline.ToMedia(sec + sec / 2) == mid);
    assert(timeline.ToMedia(2 * sec + sec / 2) == mid + 8 * sec / 10);
    assert(!timeline.Schedule(-1, 0, 1.0));
    assert(!timeline.Schedule(sec, sec, 0.0));
    timeline.Reset();
    assert(timeline.ToMedia(7 * sec) == 7 * sec);
    assert(timeline.Schedule(0, 0, 1.5));
    assert(timeline.ToMedia(sec) == 15 * sec / 10);
    std::cout << "PlaybackRateTimeline tests passed\n";
}
