#pragma once
#include <algorithm>
#include <cstdint>
#include <ctime>
#include <vector>

// Exact 1:1 port of glimmerdeep/src/utils/SeededGenerator.ts (Mulberry32)
class SeededRandom {
public:
    explicit SeededRandom(uint32_t seed) {
        state_ = seed;
        if (state_ == 0) state_ = 0x6d2b79f5u;
    }

    double next() {
        state_ += 0x6d2b79f5u;
        uint32_t t = state_;
        t = (t ^ (t >> 15)) * (t | 1u);
        t ^= t + (t ^ (t >> 7)) * (t | 61u);
        return static_cast<double>(t ^ (t >> 14)) / 4294967296.0;
    }

    int integer(int minVal, int maxInclusive) {
        return static_cast<int>(next() * static_cast<double>(maxInclusive - minVal + 1)) + minVal;
    }

    float floating(float minVal, float maxVal) {
        return static_cast<float>(next()) * (maxVal - minVal) + minVal;
    }

    bool chance(double probability) {
        return next() < probability;
    }

    template <typename T>
    const T& pick(const std::vector<T>& arr) {
        size_t idx = static_cast<size_t>(next() * static_cast<double>(arr.size()));
        if (idx >= arr.size()) idx = arr.size() - 1;
        return arr[idx];
    }

    template <typename T, size_t N>
    const T& pick(const T (&arr)[N]) {
        size_t idx = static_cast<size_t>(next() * static_cast<double>(N));
        if (idx >= N) idx = N - 1;
        return arr[idx];
    }

    template <typename T>
    void shuffle(std::vector<T>& arr) {
        if (arr.empty()) return;
        for (int i = static_cast<int>(arr.size()) - 1; i > 0; --i) {
            int j = static_cast<int>(next() * static_cast<double>(i + 1));
            std::swap(arr[i], arr[j]);
        }
    }

private:
    uint32_t state_;
};

// JS multiplies these as doubles (no 32-bit wrap), so large factors such as the daily seed's
// 0x9e3779b9 lose low bits to double rounding; replicate that for exact parity.
inline uint32_t jsMulToU32(uint32_t a, uint32_t k) {
    double p = static_cast<double>(a) * static_cast<double>(k);
    return static_cast<uint32_t>(static_cast<uint64_t>(p));
}

inline uint32_t deriveSeed(uint32_t baseSeed, int a, int b = 0) {
    uint32_t h = baseSeed ^ jsMulToU32(static_cast<uint32_t>(a), 374761393u) ^ jsMulToU32(static_cast<uint32_t>(b), 668265263u);
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

inline uint32_t getDailyDateNum() {
    std::time_t now = std::time(nullptr);
    std::tm* lt = std::localtime(&now);
    int y = lt ? (lt->tm_year + 1900) : 2026;
    int m = lt ? (lt->tm_mon + 1) : 1;
    int d = lt ? lt->tm_mday : 1;
    return static_cast<uint32_t>(y * 10000 + m * 100 + d);
}

inline uint32_t getSeedForDate(uint32_t dateNum, int levelIndex = 0) {
    return deriveSeed(dateNum, levelIndex + 1, static_cast<int>(0x9e3779b9u));
}

inline uint32_t getDailySeed(int levelIndex = 0) {
    return getSeedForDate(getDailyDateNum(), levelIndex);
}
