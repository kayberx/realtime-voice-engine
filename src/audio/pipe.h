#pragma once
#include "audio/wav.h"
#include <atomic>
struct Frame {
    std::array<qint16, 160> pcm{};
    int valid = 0, turn = 0;
    qint64 sample = 0, number = 0;
    static constexpr int rate = 16000;
    bool audible() const {
        for (int v : pcm)
            if (abs(v) >= 256)
                return true;
        return false;
    }
};
inline Frame frame(const PCM &x, size_t i, int turn) {
    Frame f;
    f.sample = i;
    f.number = i / 160;
    f.turn = turn;
    if (i < x.size()) {
        f.valid = int(std::min(size_t(160), x.size() - i));
        std::copy_n(x.data() + i, f.valid, f.pcm.begin());
    }
    return f;
}
template <class T, size_t N> class Ring {
    std::array<T, N> data{};
    std::atomic<size_t> head = 0, tail = 0;

  public:
    bool push(const T &x) {
        auto i = head.load();
        if (i - tail.load() >= N)
            return false;
        data[i % N] = x;
        head.store(i + 1);
        return true;
    }
    bool pop(T &x) {
        auto i = tail.load();
        if (i == head.load())
            return false;
        x = std::move(data[i % N]);
        tail.store(i + 1);
        return true;
    }
};
struct Pipe {
    Ring<Frame, 32> input, output;
    int dropped = 0, waiting = 0, underflow = 0, stale = 0;
    void submit(const Frame &f) {
        if (!input.push(f))
            ++dropped;
    }
    Frame take(int turn, bool active) {
        Frame f;
        while (output.pop(f)) {
            if (f.turn == turn)
                return f;
            ++stale;
        }
        if (active)
            ++underflow;
        else
            ++waiting;
        return {};
    }
    J stats() const {
        return {{"dropped", dropped}, {"waiting", waiting}, {"underflow", underflow}, {"stale", stale}};
    }
};
