// Service "tuners" (module dvb): tuners that live TV does not use, lent out
// for background work — the epg module reads other transponders' EIT with
// them, as neutrino's sectionsd and enigma2's background EPG scan do.
//
// Live TV always wins: a zap may take a lent tuner back at any time. The
// dvb module then publishes "tuned" with that tuner's number ("tuner"); the
// borrower stops reading its demux and calls release().
//
// Recordings are the exception: a tuner leased with leaseRecording() stays
// on its transponder until releaseRecording(). Live TV shares it when it
// wants the same transponder and takes another tuner otherwise (or none:
// "no-tuner").
//
// Picture in picture holds a tuner like a recording, with the lowest
// priority of the three: leasePip.
#pragma once
#include "evo/services/channels.h"

#include <string>

namespace evo {
namespace services {

struct TunerLease {
	/** tuner number as in /api/tuners, -1 = none */
	int tuner = -1;
	int adapter = 0;
	/** demux the lent tuner feeds (one of its own, not live TV's) */
	int demux = 0;
};

class Tuners {
public:
	virtual ~Tuners() = default;
	/** tunes a tuner live TV does not use to `tp`; false + reason when
	 *  none is free or fits, or it gets no lock */
	virtual bool lease(const Transponder &tp, TunerLease &out, std::string &error) = 0;
	/** the tuner is free again (a no-op when live TV took it back) */
	virtual void release(const TunerLease &l) = 0;
	/** a tuner for a recording of `tp`: one already on `tp` (live TV, another
	 *  recording) or a free one, on a demux of its own (1 + tuner) */
	virtual bool leaseRecording(const Transponder &tp, TunerLease &out, std::string &error) = 0;
	virtual void releaseRecording(const TunerLease &l) = 0;
	/** a tuner for picture in picture (module pip): like a recording's, but
	 *  it never takes the live tuner or a recording's, and live TV or a
	 *  recording take it back when nothing else receives their transponder
	 *  — then event "pip-lost" {tuner}, the borrower stops; release() is a
	 *  no-op afterwards */
	virtual bool leasePip(const Transponder &tp, TunerLease &out, std::string &error) = 0;
	virtual void releasePip(const TunerLease &l) = 0;
};

} // namespace services
} // namespace evo
