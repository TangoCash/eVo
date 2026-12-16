#include "spectrum.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace evo {
namespace player {

Spectrum::Spectrum(double seconds) : maxFrames_((size_t)(seconds * 48000 / kHop) + 1) {}

void Spectrum::reset()
{
	std::lock_guard<std::mutex> l(m_);
	frames_.clear();
	order_.clear();
	pending_.clear();
	pendingPts_ = -1;
	std::fill(level_, level_ + kBands, 0.f);
}

void Spectrum::push(const int16_t *data, size_t frames, int channels, int rate, int64_t pts)
{
	if (!data || !frames || channels <= 0 || rate <= 0)
		return;
	bool valid = pts >= 0 && pts < 0x200000000LL; // libeplayer3's INVALID_PTS_VALUE
	std::lock_guard<std::mutex> l(m_);
	if (rate != rate_) {
		rate_ = rate;
		pending_.clear();
		pendingPts_ = -1;
	}
	if (valid) {
		// a gap or a jump: what waits belongs to another place
		int64_t expect = pendingPts_ + (int64_t)pending_.size() * 90000 / rate_;
		if (pendingPts_ < 0 || std::llabs(pts - expect) > 4500) {
			pending_.clear();
			pendingPts_ = pts;
		}
	} else if (pendingPts_ < 0)
		return; // no time to put it at
	for (size_t f = 0; f < frames; f++) {
		int s = 0;
		for (int c = 0; c < channels; c++)
			s += data[f * channels + c];
		pending_.push_back((float)s / (32768.f * channels));
	}
	while (pending_.size() >= (size_t)kFft) {
		float out[kBands];
		analyse(pending_.data(), rate_, out);
		Frame fr;
		for (int b = 0; b < kBands; b++)
			fr.b[b] = (uint8_t)std::lround(out[b]);
		int64_t mid = pendingPts_ + (int64_t)(kFft / 2) * 90000 / rate_;
		if (frames_.emplace(mid, fr).second)
			order_.push_back(mid);
		else
			frames_[mid] = fr;
		while (order_.size() > maxFrames_) {
			frames_.erase(order_.front());
			order_.pop_front();
		}
		pending_.erase(pending_.begin(), pending_.begin() + kHop);
		pendingPts_ += (int64_t)kHop * 90000 / rate_;
	}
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
	std::lock_guard<std::mutex> l(m_);
	auto it = frames_.lower_bound(pts);
	auto best = frames_.end();
	if (it != frames_.end())
		best = it;
	if (it != frames_.begin() && (best == frames_.end() || pts - std::prev(it)->first < best->first - pts))
		best = std::prev(it);
	if (best == frames_.end() || std::llabs(best->first - pts) > 4500)
		return false;
	out.resize(kBands);
	for (int b = 0; b < kBands; b++) {
		// up at once, down slowly
		level_[b] = std::max((float)best->second.b[b], level_[b] - 4.f);
		out[b] = (int)std::lround(level_[b]);
	}
	return true;
}

} // namespace player
} // namespace evo
