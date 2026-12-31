#pragma once

// =============================================================================
// TrussC FFT
// Fast Fourier Transform (Cooley-Tukey radix-2 algorithm)
//
// Usage:
//   vector<complex<float>> data(1024);
//   // ... set samples to data ...
//   trussc::fft(data);                    // FFT
//   trussc::ifft(data);                   // Inverse FFT
//
//   // For real signals
//   vector<float> signal(1024);
//   auto spectrum = trussc::fftReal(signal);
//   auto magnitudes = trussc::fftMagnitude(spectrum);
//
//   // Window function
//   trussc::applyWindow(signal, trussc::WindowType::Hanning);
// =============================================================================

#include <vector>
#include <complex>
#include <cmath>
#include <algorithm>

#include "../utils/tcLog.h"
#include "../../tcMath.h"

namespace trussc {

// ---------------------------------------------------------------------------
// Window function types
// ---------------------------------------------------------------------------
enum class WindowType {
    Rect,  // Rectangular window (no window)
    Hanning,    // Hanning window
    Hamming,    // Hamming window
    Blackman    // Blackman window
};

// ---------------------------------------------------------------------------
// Window functions
// ---------------------------------------------------------------------------

// Get window function value
inline float windowFunction(WindowType type, int i, int n) {
    float t = (float)i / (n - 1);
    switch (type) {
        case WindowType::Rect:
            return 1.0f;
        case WindowType::Hanning:
            return 0.5f * (1.0f - std::cos(TAU * t));
        case WindowType::Hamming:
            return 0.54f - 0.46f * std::cos(TAU * t);
        case WindowType::Blackman:
            return 0.42f - 0.5f * std::cos(TAU * t)
                        + 0.08f * std::cos(2.0f * TAU * t);
        default:
            return 1.0f;
    }
}

namespace internal {
// Per-thread caches retain the most recently used size. Storage lives in a
// .cpp so hot reload does not create mutable header-inline state.
// A null pointer after thread-local teardown selects the original calculation.
const std::vector<float>* windowWeights(int n, WindowType type);
const std::vector<std::complex<float>>* fftTwiddles(int n);
} // namespace internal

// Apply window function to signal
inline void applyWindow(std::vector<float>& signal, WindowType type) {
    int n = static_cast<int>(signal.size());
    const auto* weights = internal::windowWeights(n, type);
    for (int i = 0; i < n; i++) {
        signal[i] *= weights ? (*weights)[i] : windowFunction(type, i, n);
    }
}

inline void applyWindow(std::vector<std::complex<float>>& signal, WindowType type) {
    int n = static_cast<int>(signal.size());
    const auto* weights = internal::windowWeights(n, type);
    for (int i = 0; i < n; i++) {
        signal[i] *= weights ? (*weights)[i] : windowFunction(type, i, n);
    }
}

// ---------------------------------------------------------------------------
// Utilities
// ---------------------------------------------------------------------------

// Check if power of 2
inline bool isPowerOfTwo(int n) {
    return n > 0 && (n & (n - 1)) == 0;
}

// Smallest power of 2 >= n
inline int nextPowerOfTwo(int n) {
    int p = 1;
    while (p < n) p *= 2;
    return p;
}

namespace internal {

// Bit reverse
inline int bitReverse(int x, int bits) {
    int result = 0;
    for (int i = 0; i < bits; i++) {
        result = (result << 1) | (x & 1);
        x >>= 1;
    }
    return result;
}

// Get bit count
inline int getBits(int n) {
    int bits = 0;
    while ((1 << bits) < n) bits++;
    return bits;
}

} // namespace internal

// ---------------------------------------------------------------------------
// FFT (Cooley-Tukey radix-2 decimation-in-time)
// ---------------------------------------------------------------------------

// In-place FFT
inline void fft(std::vector<std::complex<float>>& data) {
    int n = static_cast<int>(data.size());
    if (n <= 1) return;

    // Error if not power of 2
    if (!isPowerOfTwo(n)) {
        logError() << "FFT: size must be power of 2 (got " << n << ")";
        return;
    }

    int bits = internal::getBits(n);

    // Bit reverse permutation
    for (int i = 0; i < n; i++) {
        int j = internal::bitReverse(i, bits);
        if (i < j) {
            std::swap(data[i], data[j]);
        }
    }

    const auto* twiddles = internal::fftTwiddles(n);
    if (!twiddles) {
        // Exit callbacks can run after the thread-local cache is destroyed.
        for (int len = 2; len <= n; len *= 2) {
            float angle = -TAU / len;
            std::complex<float> wn(std::cos(angle), std::sin(angle));

            for (int i = 0; i < n; i += len) {
                std::complex<float> w(1.0f, 0.0f);
                for (int j = 0; j < len / 2; j++) {
                    std::complex<float> u = data[i + j];
                    std::complex<float> t = w * data[i + j + len / 2];
                    data[i + j] = u + t;
                    data[i + j + len / 2] = u - t;
                    w *= wn;
                }
            }
        }
        return;
    }
    // Butterfly operation
    for (int len = 2; len <= n; len *= 2) {
        const auto* stage = twiddles->data() + len / 2 - 1;

        for (int i = 0; i < n; i += len) {
            for (int j = 0; j < len / 2; j++) {
                std::complex<float> u = data[i + j];
                std::complex<float> t = stage[j] * data[i + j + len / 2];
                data[i + j] = u + t;
                data[i + j + len / 2] = u - t;
            }
        }
    }
}

// In-place inverse FFT
inline void ifft(std::vector<std::complex<float>>& data) {
    int n = static_cast<int>(data.size());
    if (n <= 1) return;

    // Take conjugate
    for (auto& x : data) {
        x = std::conj(x);
    }

    // FFT
    fft(data);

    // Take conjugate and normalize
    for (auto& x : data) {
        x = std::conj(x) / (float)n;
    }
}

// ---------------------------------------------------------------------------
// Convenience functions for real signals
// ---------------------------------------------------------------------------

// Real signal -> complex array
inline std::vector<std::complex<float>> toComplex(const std::vector<float>& real) {
    std::vector<std::complex<float>> result(real.size());
    for (size_t i = 0; i < real.size(); i++) {
        result[i] = std::complex<float>(real[i], 0.0f);
    }
    return result;
}

// FFT of real signal
inline std::vector<std::complex<float>> fftReal(const std::vector<float>& signal) {
    auto data = toComplex(signal);
    fft(data);
    return data;
}

// FFT of real signal (with window function)
inline std::vector<std::complex<float>> fftReal(const std::vector<float>& signal, WindowType window) {
    std::vector<float> windowed = signal;
    applyWindow(windowed, window);
    return fftReal(windowed);
}

// ---------------------------------------------------------------------------
// Spectrum analysis
// ---------------------------------------------------------------------------

// Get magnitude (amplitude)
inline std::vector<float> fftMagnitude(const std::vector<std::complex<float>>& spectrum) {
    std::vector<float> mag(spectrum.size());
    for (size_t i = 0; i < spectrum.size(); i++) {
        mag[i] = std::abs(spectrum[i]);
    }
    return mag;
}

// Get magnitude (dB)
inline std::vector<float> fftMagnitudeDb(const std::vector<std::complex<float>>& spectrum, float minDb = -100.0f) {
    std::vector<float> db(spectrum.size());
    for (size_t i = 0; i < spectrum.size(); i++) {
        float mag = std::abs(spectrum[i]);
        if (mag > 0) {
            db[i] = 20.0f * std::log10(mag);
            if (db[i] < minDb) db[i] = minDb;
        } else {
            db[i] = minDb;
        }
    }
    return db;
}

// Get phase
inline std::vector<float> fftPhase(const std::vector<std::complex<float>>& spectrum) {
    std::vector<float> phase(spectrum.size());
    for (size_t i = 0; i < spectrum.size(); i++) {
        phase[i] = std::arg(spectrum[i]);
    }
    return phase;
}

// Power spectrum (magnitude squared)
inline std::vector<float> fftPower(const std::vector<std::complex<float>>& spectrum) {
    std::vector<float> power(spectrum.size());
    for (size_t i = 0; i < spectrum.size(); i++) {
        power[i] = std::norm(spectrum[i]);  // |z|^2
    }
    return power;
}

// Get frequency from bin index
inline float binToFrequency(int bin, int fftSize, int sampleRate) {
    return (float)bin * sampleRate / fftSize;
}

// Get bin index from frequency
inline int frequencyToBin(float freq, int fftSize, int sampleRate) {
    return (int)(freq * fftSize / sampleRate + 0.5f);
}

} // namespace trussc

namespace tc = trussc;
