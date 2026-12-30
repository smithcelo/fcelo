#pragma once
#include <algorithm>
#include <functional>
#include <future>
#include <thread>
#include <vector>

// Divide um trabalho em faixas, uma por núcleo. Cada faixa só pode escrever no que é dela.
namespace viga::view {
inline void inBands(int count, const std::function<void(int from, int to)>& work, int least = 64) {
    const int most = std::clamp(static_cast<int>(std::thread::hardware_concurrency()), 1, 8);
    const int bands = std::clamp(count / std::max(least, 1), 1, most);
    std::vector<std::future<void>> running;
    for (int b = 1; b < bands; ++b)
        running.push_back(std::async(std::launch::async, [&, b] { work(count * b / bands, count * (b + 1) / bands); }));
    work(0, count / bands);
    for (auto& r : running) r.get();
}
}
