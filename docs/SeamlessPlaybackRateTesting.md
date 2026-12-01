# Continuous playback-rate changes: release-candidate validation

The no-flush path is available when the graph uses the MPC Audio Renderer
reference clock and is actively rendering decoded PCM, with requested and
baseline graph rates between 0.5x and 2.0x. Unsupported graphs and speeds use
the existing DirectShow SetRate path. The effective speed follows the queued
PCM transition; the UI displays the requested speed immediately.

The standalone timing-map regression tests run before Windows packaging:
```
g++ -std=c++17 -O2 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all -Isrc/filters/renderer/MpcAudioRenderer tests/PlaybackRateTimelineTests.cpp -o rate-timeline-tests
./rate-timeline-tests
```

## Windows runtime acceptance matrix (not automated by the clock tests)

Run with both shared and exclusive WASAPI, normal audio decoding and
representative MKV/MP4 files (44.1 and 48 kHz, stereo and multichannel).
Use a known A/V sync clip with visible timecode and matching audio cues.

| Scenario | Expected outcome |
|---|---|
| 1.0x to 1.1x to 1.5x and back | No graph stop/seek or audible gap; pitch retained |
| Rapid alternating speed commands | No crash, hang, lost audio or unbounded clock history |
| 0.5x and 2.0x, then reset | Stable playback and correct speed |
| Pause/resume at a non-default speed | Correct rate and A/V position on resume |
| Seek forward/backward at a non-default speed | Correct new segment, no stale timing map |
| Audio-track and output-device changes | Normal graph-rate recovery when needed, no permanent silence |
| Subtitles, seekbar, end of stream and repeat | Correct timing and position |
| At least 30 minutes at a non-default speed | No accumulating A/V drift |
| Bitstream, DVD, other audio clocks, unsupported rates | Existing supported behavior, no dynamic-rate path |
| Close/reopen files while rate changes are pending | Clean shutdown and new graph starts normally |

The portable clock tests prove the timing-map invariants only. The Windows
package build and real playback matrix must also pass before merging or
submitting this change upstream.
