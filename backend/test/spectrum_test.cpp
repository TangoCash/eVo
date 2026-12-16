// The spectrum of the decoded PCM (modules/player/spectrum.cpp).
#include "../modules/player/spectrum.h"

#include <cmath>
#include <cstdio>
#include <vector>

using evo::player::Spectrum;

static int failed = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failed++; } } while (0)

// stereo S16 sine, amplitude 0..1, in 1024-frame chunks from pts
static void feed(Spectrum &s, double hz, double amp, int rate, double seconds, int64_t pts, double phase0 = 0)
{
	std::vector<int16_t> b(2 * 1024);
	int total = (int)(seconds * rate);
	for (int done = 0; done < total; done += 1024) {
		for (int i = 0; i < 1024; i++) {
			int16_t v = (int16_t)(32767 * amp * std::sin(phase0 + 2 * M_PI * hz * (done + i) / rate));
			b[2 * i] = b[2 * i + 1] = v;
		}
		s.push(b.data(), 1024, 2, rate, pts + (int64_t)done * 90000 / rate);
	}
}

static int peak(const std::vector<int> &v)
{
	int p = 0;
	for (int i = 1; i < (int)v.size(); i++)
		if (v[i] > v[p])
			p = i;
	return p;
}

// the band of a frequency, as Spectrum lays them out
static int bandOf(double hz, int rate)
{
	double lo = 40, hi = std::min(16000.0, rate / 2.0);
	return (int)std::floor(Spectrum::kBands * std::log(hz / lo) / std::log(hi / lo));
}

int main()
{
	const int64_t t0 = 900000; // 10 s
	{
		Spectrum s;
		std::vector<int> b;
		CHECK(!s.bands(t0, b)); // nothing yet
		feed(s, 1000, 1.0, 48000, 2, t0);
		CHECK(s.bands(t0 + 90000, b));
		CHECK((int)b.size() == Spectrum::kBands);
		CHECK(peak(b) == bandOf(1000, 48000));
		CHECK(b[peak(b)] >= 95);         // full scale
		CHECK(b[0] < 30 && b[31] < 30);  // far from 1 kHz: low
		// before the first sample, after the last: nothing
		CHECK(!s.bands(t0 - 9000, b));
		CHECK(!s.bands(t0 + 2 * 90000 + 9000, b));
	}
	{
		// -24 dB: about a third lower; 44.1 kHz; 100 Hz and 8 kHz
		Spectrum s;
		std::vector<int> b;
		feed(s, 100, 0.063, 44100, 1, t0);
		CHECK(s.bands(t0 + 45000, b));
		CHECK(std::abs(peak(b) - bandOf(100, 44100)) <= 1); // low bands are a bin or two wide
		CHECK(b[peak(b)] > 55 && b[peak(b)] < 75);
		Spectrum s2;
		feed(s2, 8000, 0.5, 44100, 1, t0);
		CHECK(s2.bands(t0 + 45000, b));
		CHECK(peak(b) == bandOf(8000, 44100));
	}
	{
		// silence: all 0; then a tone: the band jumps up, falls slowly after
		Spectrum s;
		std::vector<int> b;
		feed(s, 1000, 0, 48000, 1, t0);
		CHECK(s.bands(t0 + 45000, b));
		CHECK(b[peak(b)] == 0);
		Spectrum t;
		feed(t, 1000, 1.0, 48000, 1, t0);
		feed(t, 1000, 0.0, 48000, 1, t0 + 90000);
		CHECK(t.bands(t0 + 45000, b));
		int k = peak(b), top = b[k];
		CHECK(t.bands(t0 + 90000 + 45000, b)); // silence now
		CHECK(b[k] == top - 4);
	}
	{
		// a jump: each place keeps its own spectra; between them nothing
		Spectrum s;
		std::vector<int> b;
		feed(s, 1000, 1.0, 48000, 1, t0);
		feed(s, 5000, 1.0, 48000, 1, t0 + 30 * 90000);
		CHECK(s.bands(t0 + 30 * 90000 + 45000, b));
		CHECK(peak(b) == bandOf(5000, 48000));
		s.reset();
		feed(s, 1000, 1.0, 48000, 1, t0);
		feed(s, 5000, 1.0, 48000, 1, t0 + 30 * 90000);
		CHECK(s.bands(t0 + 45000, b));
		CHECK(peak(b) == bandOf(1000, 48000));
		CHECK(!s.bands(t0 + 15 * 90000, b));
		s.reset();
		CHECK(!s.bands(t0 + 30 * 90000 + 45000, b));
	}
	{
		// read far ahead (a whole MP3 at once): the start still answers
		Spectrum s;
		std::vector<int> b;
		feed(s, 1000, 1.0, 44100, 60, t0);
		CHECK(s.bands(t0 + 90000, b));
		CHECK(peak(b) == bandOf(1000, 44100));
		CHECK(s.bands(t0 + 59 * 90000, b));
	}

	if (!failed)
		printf("spectrum: all checks passed\n");
	return failed ? 1 : 0;
}
