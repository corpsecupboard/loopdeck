#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

enum Fn { LOOP, MULTIPLY, INSERT, REPLACE, REVERSE, HALF, MUTE, UNDO, CLEAR, NEXT, NUM_FN };
enum class Mode { Empty, Record, Play, Dub, Multiply, Insert, Replace };
using Frame = std::array<float, 2>;

struct Track
{
    std::vector<Frame> cur, alt;          // alt holds what Undo brings back
    std::vector<uint32_t> stamp;          // which samples the last punch-in changed
    int len = 0, altLen = 0, cycle = 0, n = 0, start = 0, lastIdx = -1;
    double pos = 0;
    Mode mode = Mode::Empty;
    bool reverse = false, half = false, mute = false, ending = false, punchUndo = false;
    uint32_t layer = 0;
    float ramp = 0;

    void prepare (int maxSamples)
    {
        cur.assign (maxSamples, Frame{}); alt = cur; stamp.assign (maxSamples, 0);
        clear();
    }
    void clear()
    {
        len = altLen = n = 0; pos = 0; lastIdx = -1; layer = 0; ramp = 0;
        std::fill (stamp.begin(), stamp.end(), 0u);
        mode = Mode::Empty; reverse = half = mute = ending = false;
    }
    bool isOn (Fn f) const
    {
        switch (f)
        {
            case LOOP:     return mode == Mode::Record || mode == Mode::Dub;
            case MULTIPLY: return mode == Mode::Multiply && ! ending;
            case INSERT:   return mode == Mode::Insert && ! ending;
            case REPLACE:  return mode == Mode::Replace;
            case REVERSE:  return reverse;
            case HALF:     return half;
            case MUTE:     return mute;
            default:       return false;
        }
    }
    void finishRecord()
    {
        len = cycle = n;
        const int fade = std::min (256, len / 2);   // hide the click at the seam
        for (int i = 0; i < fade; ++i)
            for (int c = 0; c < 2; ++c)
            {
                cur[i][c] *= (float) i / fade;
                cur[len - 1 - i][c] *= (float) i / fade;
            }
        pos = reverse ? len - 1 : 0; altLen = 0; punchUndo = false;
        mode = len > 0 ? Mode::Play : Mode::Empty;
    }
    void beginPunch (Mode m) { mode = m; ++layer; altLen = len; punchUndo = true; lastIdx = -1; }

    // Toggle a function on or off. Press, hold and release logic lives in the processor.
    void trigger (Fn f)
    {
        if (f == CLEAR) { clear(); return; }
        if (f == REVERSE) { reverse = ! reverse; return; }
        if (f == HALF)    { half = ! half; return; }
        if (f == MUTE)    { mute = ! mute; return; }
        if (mode == Mode::Record)
        {
            if (f == UNDO) { clear(); return; }
            finishRecord();
            if (f == LOOP) return;
        }
        if (mode == Mode::Empty) { if (f == LOOP) { n = 0; mode = Mode::Record; } return; }
        if (mode == Mode::Multiply || mode == Mode::Insert)
        {
            if (f == UNDO) { mode = Mode::Play; ending = false; altLen = 0; }  // cancel
            else ending = true;                  // finishes on the next cycle boundary
            return;
        }
        if (f == UNDO)
        {
            mode = Mode::Play;
            if (altLen == 0) return;
            if (punchUndo) { for (int i = 0; i < len; ++i) if (stamp[i] == layer) std::swap (cur[i], alt[i]); }
            else { cur.swap (alt); std::swap (len, altLen); pos = 0; }
            return;                              // press Undo again to redo
        }
        if (f == LOOP)    { if (mode == Mode::Dub) mode = Mode::Play; else beginPunch (Mode::Dub); }
        if (f == REPLACE) { if (mode == Mode::Replace) mode = Mode::Play; else beginPunch (Mode::Replace); }
        if (f == MULTIPLY || f == INSERT)
        {
            mode = f == MULTIPLY ? Mode::Multiply : Mode::Insert;
            start = (int) pos; n = f == MULTIPLY ? start : 0;
            altLen = 0; ending = false; punchUndo = false;
        }
    }

    Frame process (Frame in, float feedback)
    {
        const int max = (int) cur.size();
        Frame out {};
        if (mode == Mode::Record)
        {
            cur[n++] = in;
            if (n >= max) finishRecord();
            return out;
        }
        if (mode == Mode::Empty) return out;

        if (mode == Mode::Multiply)
        {
            const Frame old = cur[n % len];
            for (int c = 0; c < 2; ++c) { alt[n][c] = old[c] * feedback + (ending ? 0.f : in[c]); out[c] = old[c]; }
            pos = ++n % len;
            if ((ending && n % len == 0) || n >= max)
            {
                std::copy (cur.begin(), cur.begin() + start, alt.begin());
                altLen = len; len = n; cur.swap (alt); pos = 0; mode = Mode::Play; ending = false;
            }
        }
        else if (mode == Mode::Insert)
        {
            alt[start + n] = ending ? Frame{} : in;
            ++n;
            const bool full = len + n >= max;
            if ((ending && n % cycle == 0) || full)
            {
                std::copy (cur.begin(), cur.begin() + start, alt.begin());
                std::copy (cur.begin() + start, cur.begin() + len, alt.begin() + start + n);
                altLen = len; len += n; cur.swap (alt); pos = (start + n) % len;
                mode = Mode::Play; ending = false;
            }
        }
        else
        {
            const int i = (int) pos, j = (i + 1) % len;
            const float frac = (float) (pos - i);
            for (int c = 0; c < 2; ++c) out[c] = cur[i][c] + frac * (cur[j][c] - cur[i][c]);

            const float target = (mode == Mode::Dub || mode == Mode::Replace) ? 1.f : 0.f;
            ramp += std::clamp (target - ramp, -0.005f, 0.005f);
            if (ramp > 0 && i != lastIdx)       // write once per sample, even at half speed
            {
                if (stamp[i] != layer) { alt[i] = cur[i]; stamp[i] = layer; }
                const float keep = mode == Mode::Replace ? 1.f - ramp : 1.f - ramp * (1.f - feedback);
                for (int c = 0; c < 2; ++c) cur[i][c] = cur[i][c] * keep + in[c] * ramp;
                lastIdx = i;
            }
            pos += (half ? 0.5 : 1.0) * (reverse ? -1 : 1);
            if (pos >= len) pos -= len;
            if (pos < 0) pos += len;
        }
        if (mute) out = {};
        return out;
    }
};
