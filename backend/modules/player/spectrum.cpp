#include "spectrum.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace evo {
namespace player {

Spectrum::Spectrum(double seconds) : ring_((size_t)(seconds * 48000)) {}

void Spectrum::reset()
{
	std::lock_guard<std::mutex> l(m_);
	validFrom_ = written_;
	anchorPts_ = -1;
	std::fill(level_, level_ + kBands, 0.f);
}

void Spectrum::push(const int16_t *data, size_t frames, int channels, int rate, int64_t pts)
{
	if (!data || !frames || channels <= 0 || rate <= 0)
		return;
	std::lock_guard<std::mutex> l(m_);
	bool valid = pts >= 0 && pts < 0x200000000LL; // libeplayer3's INVALID_PTS_VALUE
	if (rate != rate_) {
		rate_ = rate;
		validFrom_ = written_;
		anchorPts_ = -1;
	} else if (valid && anchorPts_ >= 0) {
		// where this chunk should be on the timeline: a jump starts a new one
		int64_t expect = anchorPts_ + (int64_t)(written_ - anchorIdx_) * 90000 / rate_;
		if (std::llabs(pts - expect) > 45000)
			validFrom_ = written_;
	}
	if (valid) {
		anchorPts_ = pts;
		anchorIdx_ = written_;
	}
	size_t n = ring_.size();
	for (size_t f = 0; f < frames; f++) {
		int s = 0;
		for (int c = 0; c < channels; c++)
			s += data[f * channels + c];
		ring_[(written_ + f) % n] = (float)s / (32768.f * channels);
	}
	written_ += frames;
}

void Spectrum::analyse(const float *mono, int rate, float out[kBands])
{
	static std::vector<float> window;
	if (window.empty()) {
		window.resize(kFft);
		for (int i = 0; i < kFft; i++)
			window[i] = 0.5f - 0.5f * std::cos(2 * (float)M_PI * i / (kFft - 1));
	}
	std::vector<std::complex<float>> x(kFft);
	for (int i = 0; i < kFft; i++)
		x[i] = mono[i] * window[i];
	// iterative radix-2 FFT
	for (int i = 1, j = 0; i < kFft; i++) {
		int bit = kFft >> 1;
		for (; j & bit; bit >>= 1)
			j ^= bit;
		j ^= bit;
		if (i < j)
			std::swap(x[i], x[j]);
	}
	for (int len = 2; len <= kFft; len <<= 1) {
		std::complex<float> w(std::cos(-2 * (float)M_PI / len), std::sin(-2 * (float)M_PI / len));
		for (int i = 0; i < kFft; i += len) {
			std::complex<float> wn(1);
			for (int k = 0; k < len / 2; k++) {
				auto u = x[i + k], v = x[i + k + len / 2] * wn;
				x[i + k] = u + v;
				x[i + k + len / 2] = u - v;
				wn *= w;
			}
		}
	}
	// log spaced bands; a full scale sine with the Hann window has a peak
	// of kFft/4 in its bin
	double lo = 40, hi = std::min(16000.0, rate / 2.0);
	double binHz = (double)rate / kFft;
	for (int b = 0; b < kBands; b++) {
		double f0 = lo * std::pow(hi / lo, (double)b / kBands), f1 = lo * std::pow(hi / lo, (double)(b + 1) / kBands);
		int k0 = std::max(1, (int)std::floor(f0 / binHz)), k1 = std::max(k0, (int)std::ceil(f1 / binHz) - 1);
		k1 = std::min(k1, kFft / 2 - 1);
		float peak = 0;
		for (int k = k0; k <= k1; k++)
			peak = std::max(peak, std::abs(x[k]));
		float db = 20 * std::log10(peak / (kFft / 4.f) + 1e-9f);
		out[b] = std::max(0.f, std::min(100.f, (db + 72) * 100 / 72));
	}
}

bool Spectrum::bands(int64_t pts, std::vector<int> &out)
{
	std::vector<float> mono(kFft);
	int rate;
	{
		std::lock_guard<std::mutex> l(m_);
		if (anchorPts_ < 0 || !rate_)
			return false;
		// the sample heard at pts, the window centred on it
		int64_t idx = (int64_t)anchorIdx_ + (pts - anchorPts_) * rate_ / 90000;
		int64_t first = idx - kFft / 2, end = first + kFft;
		uint64_t oldest = written_ > ring_.size() ? written_ - ring_.size() : 0;
		if (first < (int64_t)std::max(validFrom_, oldest) || end > (int64_t)written_)
			return false;
		for (int i = 0; i < kFft; i++)
			mono[i] = ring_[(size_t)(first + i) % ring_.size()];
		rate = rate_;
	}
	float now[kBands];
	analyse(mono.data(), rate, now);
	std::lock_guard<std::mutex> l(m_);
	out.resize(kBands);
	for (int b = 0; b < kBands; b++) {
		// up at once, down slowly
		level_[b] = std::max(now[b], level_[b] - 4.f);
		out[b] = (int)std::lround(level_[b]);
	}
	return true;
}

} // namespace player
} // namespace evo
