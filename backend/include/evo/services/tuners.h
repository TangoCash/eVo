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
//
// Tuner sharing (module tunershare): another box in the LAN borrows a tuner
// with leaseShared — below everything this box does itself (live TV, a
// recording, picture in picture take it back: event "share-lost" {tuner}),
// above the epg module's background reading. Remote tuners (other boxes'
// tuners this box uses, service "remote-tuners") are never lent on.
#pragma once
#include "evo/services/channels.h"

#include <string>
#include <vector>

namespace evo {
namespace services {

struct TunerLease {
	/** tuner number as in /api/tuners, -1 = none */
	int tuner = -1;
	int adapter = 0;
	/** demux the lent tuner feeds (one of its own, not live TV's) */
	int demux = 0;
};

/** what a tuner can receive and whether it is free, for the announce of
 *  tuner sharing */
struct TunerInfo {
	int tuner = -1;
	std::string name;
	/** "DVB-S2", "DVB-C", "DVB-T2" */
	std::vector<std::string> types;
	/** satellites its LNBs are set up for (tenths of a degree, east positive) */
	std::vector<int> satellites;
	/** idle, live, epg, recording, pip, scan, shared, off */
	std::string state;
	/** a tuner of another box (never offered on) */
	bool remote = false;
};

class Tuners {
public:
	virtual ~Tuners() = default;
	/** tunes a tuner live TV does not use to `tp`; false + reason when
	 *  none is free or fits, or it gets no lock */
	virtual bool lease(const Transponder &tp, TunerLease &out, std::string &error) = 0;
	/** the transponders satellites.xml names for a position (tenths of a
	 *  degree, east positive); without onid and tsid */
	virtual std::vector<Transponder> knownTransponders(int position) = 0;
	/** the tuner is free again (a no-op when live TV took it back) */
	virtual void release(const TunerLease &l) = 0;
	/** a tuner for a recording of `tp`: one already on `tp` (live TV, another
	 *  recording) or a free one, on a demux of its own (from dvb's pool; a
	 *  tuner's recordings and PiP share it) */
	virtual bool leaseRecording(const Transponder &tp, TunerLease &out, std::string &error) = 0;
	virtual void releaseRecording(const TunerLease &l) = 0;
	/** a tuner for picture in picture (module pip): like a recording's, but
	 *  it never takes the live tuner or a recording's, and live TV or a
	 *  recording take it back when nothing else receives their transponder
	 *  — then event "pip-lost" {tuner}, the borrower stops; release() is a
	 *  no-op afterwards */
	virtual bool leasePip(const Transponder &tp, TunerLease &out, std::string &error) = 0;
	virtual void releasePip(const TunerLease &l) = 0;
	/** the box's own tuners and remote ones */
	virtual std::vector<TunerInfo> tunerInfo() = 0;
	/** a tuner for another box (module tunershare): one of `allowed` (in
	 *  that order) that is idle or read by the epg module, tuned to `tp`, on
	 *  a demux of its own (from the pool); taken back by live TV, a recording or
	 *  picture in picture — event "share-lost" {tuner}, releaseShared is a
	 *  no-op afterwards */
	virtual bool leaseShared(const Transponder &tp, const std::vector<int> &allowed, TunerLease &out, std::string &error) = 0;
	virtual void releaseShared(const TunerLease &l) = 0;
};

} // namespace services
} // namespace evo
