// sample rate conversion for files loaded into softcut's buffers: a windowed sinc, so that
// a file plays at its own speed when the engine runs at another rate
#pragma once

#include <algorithm>
#include <cmath>
#include <sndfile.hh>
#include <vector>

namespace crone {

class Resampler {
  public:
    Resampler(double inRate, double outRate)
        : step(inRate / outRate), cutoff(0.95 * std::min(1.0, outRate / inRate)), table(Zeros * Res + 2, 0.f) {
        for (int i = 0; i <= Zeros * Res; ++i) {
            double x = (double)i / Res; // in zero crossings
            double sinc = i == 0 ? 1.0 : std::sin(Pi * x) / (Pi * x);
            double edge = x / Zeros;
            table[i] = (float)(sinc * bessel(Beta * std::sqrt(1.0 - edge * edge)) / bessel(Beta));
        }
    }

    // input frames to go forward for each output frame
    double step;

    // the signal at input position t (in input frames)
    float at(const std::vector<float> &x, double t) const {
        double reach = Zeros / cutoff;
        long lo = std::max(0L, (long)std::ceil(t - reach));
        long hi = std::min((long)x.size() - 1, (long)std::floor(t + reach));
        double sum = 0;
        for (long k = lo; k <= hi; ++k) {
            double p = std::fabs(t - k) * cutoff * Res;
            int i = (int)p;
            if (i >= Zeros * Res) {
                continue;
            }
            sum += x[k] * (table[i] + (p - i) * (table[i + 1] - table[i]));
        }
        return (float)(sum * cutoff);
    }

  private:
    static constexpr int Zeros = 24; // each side
    static constexpr int Res = 512;  // table points between zero crossings
    static constexpr double Beta = 8.6;
    static constexpr double Pi = 3.14159265358979323846;

    // modified Bessel function of the first kind, order 0 (for the Kaiser window)
    static double bessel(double x) {
        double sum = 1, term = 1;
        for (int k = 1; k < 32; ++k) {
            term *= (x / 2) / k;
            sum += term * term;
        }
        return sum;
    }

    double cutoff;
    std::vector<float> table;
};

// reads file channels chans[i] into dst[i], converted from the file's rate to engineRate.
// times are in seconds, a negative dur means all that fits.
inline void readResampled(SndfileHandle &file, int engineRate, float *const *dst, const int *chans, int count,
                          size_t bufFrames, float startSrc, float startDst, float dur, float preserve, float mix) {
    Resampler rs(file.samplerate(), engineRate);
    const long fileFrames = (long)file.frames();
    const long srcStart = std::min(std::max(0L, (long)(startSrc * (double)file.samplerate())), fileFrames - 1);
    const size_t dstStart = std::min((size_t)std::max(0.f, startDst * engineRate), bufFrames - 1);

    size_t frames = (size_t)((fileFrames - srcStart) / rs.step);
    if (dur >= 0.f) {
        frames = std::min(frames, (size_t)(dur * engineRate));
    }
    frames = std::min(frames, bufFrames - dstStart);
    if (frames == 0) {
        return;
    }

    // the part of the file needed, one vector per channel wanted
    const long want = std::min((long)std::ceil(frames * rs.step) + 64, fileFrames - srcStart);
    std::vector<std::vector<float>> in(count);
    if (file.seek(srcStart, SF_SEEK_SET) == -1) {
        return;
    }
    const int numChan = file.channels();
    std::vector<float> block(1024 * numChan);
    for (long done = 0; done < want;) {
        long n = (long)file.readf(block.data(), std::min(1024L, want - done));
        if (n <= 0) {
            break;
        }
        for (int c = 0; c < count; ++c) {
            for (long f = 0; f < n; ++f) {
                in[c].push_back(block[f * numChan + chans[c]]);
            }
        }
        done += n;
    }

    for (int c = 0; c < count; ++c) {
        float *out = dst[c] + dstStart;
        for (size_t i = 0; i < frames; ++i) {
            out[i] = out[i] * preserve + rs.at(in[c], i * rs.step) * mix;
        }
    }
}

} // namespace crone
