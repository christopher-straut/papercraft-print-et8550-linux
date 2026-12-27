#pragma once

#include <algorithm>
#include <atomic>
#include <functional>
#include <thread>
#include <vector>

/// Runs work for every row from 0 to rows - 1, spread over the processor's cores. Each core gets one
/// block of rows, and each block gets its own state from makeState (a buffer, for example).
template <typename State, typename MakeState, typename Work>
void forEachRowWith(int rows, MakeState makeState, Work work)
{
    int cores = std::max(1u, std::thread::hardware_concurrency());
    int blocks = std::min(rows, cores);
    if (blocks <= 1) {
        State state = makeState();
        for (int y = 0; y < rows; y++) work(y, state);
        return;
    }
    std::vector<std::thread> threads;
    threads.reserve(blocks);
    for (int b = 0; b < blocks; b++) {
        int from = int(int64_t(rows) * b / blocks), to = int(int64_t(rows) * (b + 1) / blocks);
        threads.emplace_back([=, &makeState, &work] {
            State state = makeState();
            for (int y = from; y < to; y++) work(y, state);
        });
    }
    for (std::thread &thread : threads) thread.join();
}

/// Runs work for every row from 0 to rows - 1, spread over the processor's cores.
template <typename Work>
void forEachRow(int rows, Work work)
{
    forEachRowWith<int>(rows, [] { return 0; }, [&](int y, int &) { work(y); });
}

/// Runs work for every index from 0 to count - 1 on at most most threads at once, each thread taking
/// the next index left. Work must not throw.
template <typename Work>
void forEachIndex(int count, int most, Work work)
{
    int threads = std::min({count, most, int(std::max(1u, std::thread::hardware_concurrency()))});
    if (threads <= 1) {
        for (int i = 0; i < count; i++) work(i);
        return;
    }
    std::atomic<int> next{0};
    std::vector<std::thread> running;
    running.reserve(threads);
    for (int t = 0; t < threads; t++)
        running.emplace_back([&] {
            for (int i = next++; i < count; i = next++) work(i);
        });
    for (std::thread &thread : running) thread.join();
}
