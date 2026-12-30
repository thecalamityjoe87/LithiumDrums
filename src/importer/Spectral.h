#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <complex>
#include <numbers>
#include <vector>

// The Fourier transform the importer's sound tools share: the modeled strokes
// and the repairs to a library's recordings.

namespace lithium::importer::spectral
{

using Signal = std::vector<double>;
using Spectrum = std::vector<std::complex<double>>;

inline constexpr double pi = std::numbers::pi;

/** Without the checks for NaNs in std::complex's own multiply, which cost
    more than the multiply. */
inline std::complex<double> times (std::complex<double> a, std::complex<double> b)
{
    return { a.real() * b.real() - a.imag() * b.imag(), a.real() * b.imag() + a.imag() * b.real() };
}

/** A radix-2 FFT of one size. The importer only links JUCE's core and audio
    format modules, so it brings its own. Safe to share between threads. */
class Fft
{
public:
    explicit Fft (size_t n) : size (n), twiddles (n / 2)
    {
        for (size_t k = 0; k < n / 2; ++k)
            twiddles[k] = std::polar (1.0, -2.0 * pi * (double) k / (double) n);
    }

    void forward (Spectrum& x) const
    {
        jassert (x.size() == size);

        for (size_t i = 1, j = 0; i < size; ++i)
        {
            auto bit = size >> 1;

            for (; (j & bit) != 0; bit >>= 1)
                j ^= bit;

            j ^= bit;

            if (i < j)
                std::swap (x[i], x[j]);
        }

        for (size_t half = 1; half < size; half <<= 1)
        {
            const auto step = size / (2 * half);

            for (size_t i = 0; i < size; i += 2 * half)
                for (size_t k = 0; k < half; ++k)
                {
                    const auto w = twiddles[k * step], a = x[i + k], c = x[i + k + half];
                    const auto b = times (c, w);
                    x[i + k] = a + b;
                    x[i + k + half] = a - b;
                }
        }
    }

    void inverse (Spectrum& x) const
    {
        forward (x);
        std::reverse (x.begin() + 1, x.end());

        for (auto& v : x)
            v /= (double) size;
    }

    Spectrum spectrumOf (const Signal& s) const
    {
        Spectrum x (size);
        std::copy_n (s.begin(), std::min (size, s.size()), x.begin());
        forward (x);
        return x;
    }

    /** Two signals in one transform, as the real and imaginary parts:
        filters for real signals treat both alike, so a pair goes through
        the whole model for the price of one. */
    Spectrum spectrumOfPair (const Signal& a, const Signal* b) const
    {
        Spectrum x (size);

        for (size_t i = 0; i < std::min (size, a.size()); ++i)
            x[i] = { a[i], b != nullptr ? (*b)[i] : 0.0 };

        forward (x);
        return x;
    }

    const size_t size;

private:
    Spectrum twiddles;
};

} // namespace lithium::importer::spectral
