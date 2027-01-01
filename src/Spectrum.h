#pragma once
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <complex>
#include <numbers>
#include <string>

// Same 2048-point Blackman analysis and logarithmic bins as Fluidly's Web Audio input.
class Spectrum {
    using Complex = std::complex<float>;
    static constexpr int N = 2048;
    std::array<Complex, N> samples{}, fft{};
    std::array<Complex, N / 2> roots{};
    std::array<float, N> window{};
    std::array<int, N> reverse{};
    std::array<int, 65> edge{};
    int cursor = 0;
public:
    static constexpr int rate = 48000;
    Spectrum() {
        for (int i = 0; i < N; ++i) {
            float a = 2 * std::numbers::pi_v<float> * i / N;
            window[i] = (0.42f - 0.5f * cosf(a) + 0.08f * cosf(2 * a)) / (32768 * N);
            if (i < N / 2) roots[i] = std::polar(1.f, -a);
            reverse[i] = (reverse[i / 2] >> 1) | ((i & 1) * (N / 2));
        }
        for (int i = 0; i <= 64; ++i)
            edge[i] = int(ceil(25.0 * pow(640., i / 64.) * N / rate));
    }
    void push(const short* pcm, unsigned frames) {
        for (unsigned i = 0; i < frames; ++i) {
            samples[cursor] = pcm ? Complex(pcm[2*i], pcm[2*i+1]) : Complex{};
            cursor = (cursor + 1) % N;
        }
    }
    void analyze(std::string *json, std::array<float, 3> *levels) {
        // Pack L and R into one complex transform; separate conjugate pairs afterwards.
        for (int i = 0; i < N; ++i) fft[reverse[i]] = samples[(cursor + i) % N] * window[i];
        for (int span = 2; span <= N; span *= 2) {
            int half = span / 2;
            for (int base = 0; base < N; base += span) {
                for (int k = 0; k < half; ++k) {
                    Complex& a = fft[base + k];
                    Complex& b = fft[base + k + half];
                    Complex t = roots[k * (N / span)] * b;
                    b = a - t;
                    a += t;
                }
            }
        }
        if (json) *json = "{\"bands\":[";
        // Same stereo ranges and RMS scaling as the original browser meters.
        constexpr int edges[] = {0, 20, 46, 64};
        if (levels) levels->fill(0);
        for (int side = 0; side < 2; ++side) {
            for (int i = 0; i < 64; ++i) {
                float peak = 0;
                for (int k = edge[i]; k < std::max(edge[i]+1, edge[i+1]); ++k) {
                    auto mirrored = std::conj(fft[N-k]);
                    peak = std::max(peak, std::norm(side ? fft[k]-mirrored : fft[k]+mirrored));
                }
                float db = 10 * log10f(std::max(1e-12f, peak * .25f));
                float level = db <= -86 ? 0 : std::max(0.f, powf(10.f, (db + 22) / 44) - .035f);
                if (level > .8f) level = 1 - .04f / (level - .6f);
                if (levels) (*levels)[i < edges[1] ? 0 : i < edges[2] ? 1 : 2] += level * level;
                if (json) {
                    char digits[8];
                    auto end = std::to_chars(digits, digits+sizeof digits, int(level*1000+.5f)).ptr;
                    json->append(digits, end);
                    *json += ',';
                }
            }
        }
        if (levels) {
            for (size_t i = 0; i < levels->size(); ++i)
                (*levels)[i] = 3 * std::sqrt((*levels)[i] / (2 * (edges[i+1] - edges[i])));
        }
        if (json) {
            json->back() = ']';
            *json += '}';
        }
    }
};
