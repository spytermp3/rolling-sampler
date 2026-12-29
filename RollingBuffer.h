#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <vector>

// Single-writer ring buffer holding the most recent stereo audio.
// The audio thread calls write(); another thread calls read().
// The ring is longer than the longest read, so a reader has `slack` samples of
// head start before the writer can reach the region being copied.
class RollingBuffer
{
public:
    // Not thread safe: only call while neither write() nor read() is running.
    void resize (int historySamples, int slackSamples)
    {
        history = historySamples;
        size = historySamples + slackSamples;
        for (auto& c : data)
            c.assign ((size_t) size, 0.0f);
        total.store (0);
    }

    void write (const float* left, const float* right, int num)
    {
        if (size == 0)
            return;

        auto t = total.load (std::memory_order_relaxed);

        for (int done = 0; done < num;)
        {
            const int pos = (int) (t % size);
            const int n = std::min (num - done, size - pos);
            std::copy_n (left + done, n, data[0].begin() + pos);
            std::copy_n (right + done, n, data[1].begin() + pos);
            done += n;
            t += n;
        }

        total.store (t, std::memory_order_release);
    }

    // Number of samples written since the last resize().
    int64_t written() const      { return total.load (std::memory_order_acquire); }
    int capacity() const         { return history; }

    // Copies samples [start, start + num) in absolute sample positions.
    // Returns false if any of them are not (or are no longer) available.
    bool read (int64_t start, int num, float* left, float* right) const
    {
        if (start < 0 || num <= 0 || num > history || start + num > written() || written() - start > size)
            return false;

        for (int done = 0; done < num;)
        {
            const int pos = (int) ((start + done) % size);
            const int n = std::min (num - done, size - pos);
            std::copy_n (data[0].begin() + pos, n, left + done);
            std::copy_n (data[1].begin() + pos, n, right + done);
            done += n;
        }

        return written() - start <= size; // false if the writer lapped us mid-copy
    }

private:
    std::vector<float> data[2];
    std::atomic<int64_t> total { 0 };
    int history = 0, size = 0;
};
