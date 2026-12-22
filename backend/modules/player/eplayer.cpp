#include "eplayer.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#ifdef EVO_EPLAYER3
extern "C" {
#include <common.h>
extern OutputHandler_t OutputHandler;
extern PlaybackHandler_t PlaybackHandler;
extern ContainerHandler_t ContainerHandler;
extern ManagerHandler_t ManagerHandler;
extern int32_t ffmpeg_av_dict_set(const char *key, const char *value, int32_t flags);
extern void progressive_playback_set(int32_t val);
}
// PlaybackHandler_t holds one; the C sources are built with 64 bits
static_assert(sizeof(off_t) == 8, "build with -D_FILE_OFFSET_BITS=64, as libeplayer3");
#endif

namespace {

std::mutex logM;
std::function<void(const std::string &)> logFn;
bool debugOn = getenv("EVO_EPLAYER_DEBUG") != nullptr;

void logLine(const char *fmt, va_list ap)
{
	char b[1024];
	vsnprintf(b, sizeof b, fmt, ap);
	size_t n = strlen(b);
	while (n && (b[n - 1] == '\n' || b[n - 1] == '\r'))
		b[--n] = 0;
	if (!n)
		return;
	std::lock_guard<std::mutex> l(logM);
	if (logFn)
		logFn(b);
	else
		fprintf(stderr, "eplayer3: %s\n", b);
}

} // namespace

/* libstb-hal's log functions, as libeplayer3 calls them */
extern "C" void _hal_info(int, const void *, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	logLine(fmt, ap);
	va_end(ap);
}

extern "C" void _hal_debug(int, const void *, const char *fmt, ...)
{
	if (!debugOn)
		return;
	va_list ap;
	va_start(ap, fmt);
	logLine(fmt, ap);
	va_end(ap);
}

namespace evo {
namespace player {

void EPlayer::setLog(std::function<void(const std::string &)> fn)
{
	std::lock_guard<std::mutex> l(logM);
	logFn = std::move(fn);
}

#ifdef EVO_EPLAYER3

namespace {

Context_t *ctx()
{
	static Context_t c = {&PlaybackHandler, &ContainerHandler, &OutputHandler, &ManagerHandler};
	return &c;
}

/** "A_AAC" → "AAC" */
std::string codecName(const char *enc)
{
	std::string s = enc ? enc : "";
	if (s.rfind("A_", 0) == 0)
		s = s.substr(2);
	if (s == "MPEG/L3" || s == "MP3")
		return "MP3";
	return s;
}

} // namespace

bool EPlayer::available()
{
	return true;
}

bool EPlayer::start(const std::string &url, const std::string &headers, const std::string &drm, bool growing, std::string &error)
{
	if (active_)
		stop();
	if (drm.size() >= PLAYBACK_DRMHANDLER_PARAMETERS_SIZE) {
		error = "DRM-Parameter zu lang";
		return false;
	}
	// a growing file: at its end the read waits for more instead of ending
	// (libeplayer3's buff_ffmpeg.c read wrapper, as neutrino's timeshift)
	progressive_playback_set(growing ? 1 : 0);
	Context_t *p = ctx();
	std::string file = url;
	if (!file.empty() && file[0] == '/')
		file = "file://" + file;
	bool http = file.rfind("file://", 0) != 0;

	// a fresh start: abort state and keys of the last stream do not carry over
	p->playback->abortRequested = 0;
	p->playback->decryptionKeys[0] = 0;
	memcpy(p->playback->drmhandlerParameters, drm.c_str(), drm.size() + 1);
	ffmpeg_av_dict_set("headers", headers.empty() ? nullptr : headers.c_str(), 0);

	p->output->Command(p, OUTPUT_ADD, (void *)"audio");
	p->output->Command(p, OUTPUT_ADD, (void *)"video");
	p->output->Command(p, OUTPUT_ADD, (void *)"subtitle");

	PlayFiles_t files = {(char *)file.c_str(), nullptr, nullptr, nullptr, 0, 0, 0, 0};
	if (p->playback->Command(p, PLAYBACK_OPEN, &files) != 0) {
		error = p->playback->lastOpenErrorMessage[0] ? p->playback->lastOpenErrorMessage
							     : (http ? "Stream nicht erreichbar" : "Datei nicht abspielbar");
		p->output->Command(p, OUTPUT_DEL, (void *)"audio");
		p->output->Command(p, OUTPUT_DEL, (void *)"video");
		p->output->Command(p, OUTPUT_DEL, (void *)"subtitle");
		p->playback->Command(p, PLAYBACK_CLOSE, nullptr);
		return false;
	}
	p->output->Command(p, OUTPUT_OPEN, nullptr);
	if (p->playback->Command(p, PLAYBACK_PLAY, nullptr) != 0) {
		error = "Wiedergabe startet nicht";
		active_ = true;
		stop();
		return false;
	}
	active_ = true;
	audio_ = 0;
	return true;
}

void EPlayer::stop()
{
	if (!active_)
		return;
	Context_t *p = ctx();
	p->playback->Command(p, PLAYBACK_STOP, nullptr);
	p->output->Command(p, OUTPUT_CLOSE, nullptr);
	p->output->Command(p, OUTPUT_DEL, (void *)"audio");
	p->output->Command(p, OUTPUT_DEL, (void *)"video");
	p->output->Command(p, OUTPUT_DEL, (void *)"subtitle");
	p->playback->Command(p, PLAYBACK_CLOSE, nullptr);
	p->playback->abortRequested = 0;
	p->playback->readCount = 0;
	active_ = false;
}

bool EPlayer::ended() const
{
	return active_ && !ctx()->playback->isPlaying;
}

bool EPlayer::pause()
{
	return active_ && ctx()->playback->Command(ctx(), PLAYBACK_PAUSE, nullptr) == 0;
}

bool EPlayer::resume()
{
	return active_ && ctx()->playback->Command(ctx(), PLAYBACK_CONTINUE, nullptr) == 0;
}

bool EPlayer::paused() const
{
	return active_ && ctx()->playback->isPaused;
}

bool EPlayer::seek(int64_t seconds, bool absolute)
{
	if (!active_)
		return false;
	int64_t s = seconds;
	return ctx()->playback->Command(ctx(), absolute ? PLAYBACK_SEEK_ABS : PLAYBACK_SEEK, &s) == 0;
}

bool EPlayer::position(int64_t &posMs, int64_t &durMs) const
{
	posMs = durMs = 0;
	if (!active_)
		return false;
	int64_t pts = 0, len = 0;
	ctx()->playback->Command(ctx(), PLAYBACK_PTS, &pts); // 90 kHz
	ctx()->playback->Command(ctx(), PLAYBACK_LENGTH, &len); // seconds
	if (pts > 0)
		posMs = pts / 90;
	if (len > 0)
		durMs = len * 1000;
	return true;
}

std::vector<Track> EPlayer::audioTracks(int &current) const
{
	std::vector<Track> out;
	current = audio_;
	Context_t *p = ctx();
	if (!active_ || !p->manager || !p->manager->audio)
		return out;
	char **list = nullptr;
	p->manager->audio->Command(p, MANAGER_LIST, &list);
	if (list) {
		for (int i = 0; list[i] && list[i + 1]; i += 2) {
			Track t;
			char lang[64] = "";
			if (sscanf(list[i], "%d %63s", &t.id, lang) >= 1) {
				t.language = lang;
				t.codec = codecName(list[i + 1]);
				out.push_back(t);
			}
			free(list[i]);
			free(list[i + 1]);
		}
		free(list);
	}
	int playing = -1;
	p->manager->audio->Command(p, MANAGER_GET, &playing);
	if (playing >= 0)
		current = playing;
	return out;
}

bool EPlayer::selectAudio(int id)
{
	if (!active_)
		return false;
	int i = id;
	if (ctx()->playback->Command(ctx(), PLAYBACK_SWITCH_AUDIO, &i) != 0)
		return false;
	audio_ = id;
	return true;
}

#else // built without libeplayer3 (host build)

bool EPlayer::available()
{
	return false;
}

bool EPlayer::start(const std::string &, const std::string &, const std::string &, bool, std::string &error)
{
	error = "Ohne libeplayer3 gebaut: keine Datei- und Stream-Wiedergabe";
	return false;
}

void EPlayer::stop() { active_ = false; }
bool EPlayer::ended() const { return false; }
bool EPlayer::pause() { return false; }
bool EPlayer::resume() { return false; }
bool EPlayer::paused() const { return false; }
bool EPlayer::seek(int64_t, bool) { return false; }
bool EPlayer::position(int64_t &posMs, int64_t &durMs) const
{
	posMs = durMs = 0;
	return false;
}
std::vector<Track> EPlayer::audioTracks(int &current) const
{
	current = 0;
	return {};
}
bool EPlayer::selectAudio(int) { return false; }

#endif

} // namespace player
} // namespace evo
