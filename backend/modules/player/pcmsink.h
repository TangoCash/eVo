// Decoded PCM of libeplayer3 to ALSA, for boxes whose audio decoder takes
// no PCM over the DVB API (HiSilicon hd6x: it stops taking data after
// about 5 s, flac, Vorbis, Opus, WAV played no further).
#pragma once

namespace evo {
namespace player {

/** hand libeplayer3 the ALSA sink when the box needs it (HiSilicon, or
 *  EVO_PCM_SINK=alsa; EVO_PCM_SINK=dvb never); true when it is set */
bool installPcmSink();

/** libeplayer3's look at the decoded PCM it writes (eplayer3_pcm_tap);
 *  nullptr: none. Interleaved native S16, pts 90 kHz of the first frame */
using PcmTapFn = void (*)(const unsigned char *data, unsigned len, long long pts, int rate, int channels);
void setPcmTap(PcmTapFn fn);

} // namespace player
} // namespace evo
