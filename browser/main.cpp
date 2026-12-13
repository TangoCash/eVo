// evo-browser: one full-screen, transparent Qt WebEngine window with evo's
// interface (from evod, http://127.0.0.1:8090/), and the input devices
// handed to it raw. No navigation bar, no tabs, no history of its own.
//
// Box specifics as found with openhbbtvbrowser on the hd51
// (package/openhbbtvbrowser/patches): eglfs, chromium without sandbox (runs
// as root), a surface the nxpl backend stretches to the display, the window
// made transparent before it is shown (the backing store is created then).
//
//   evo-browser [--url URL] [--size WxH|auto] [--gpu]
//
// --size auto (the default): from the HDMI video mode, which evod's system
// module sets — 1920x1080 for 1080i/p and 2160p, else 1280x720. evod ends
// the browser when the mode changes the size; start_evo starts it anew.
//
// --gpu (or EVO_BROWSER_GPU=1): chromium rasterises and composites with
// GLES, as Kodi draws on these boxes, instead of on the CPU, with
// chromium's discard-framebuffer workaround for the Broadcom driver. Only
// up to 720 lines: at 1920x1080 the driver's graphics memory does not
// suffice (hd51). Without a budget chromium gets GL_OUT_OF_MEMORY and the
// compositor stops (black screen when Home opens); with
// --force-gpu-mem-available-mb=64 one more compositing layer runs out again
// and gradient text (background-clip: text) is not drawn; CPU raster with
// GLES compositing gets "framebuffer incomplete" by the hundred and shows
// stale 256x256 tiles while moving through Home (32 MB alike). Software
// rendering has no GL error and keys take 6-30 ms as well (one 99 ms), so
// above 720 lines --gpu is ignored.
//
// "screenshot" on the FIFO /tmp/evo-browser.cmd writes the page to
// /tmp/evo-browser.screen (screen.h), for evo-grab.
#include "remote.h"
#include "screen.h"
#include "view.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QWebEngineProfile>
#include <QWebEngineSettings>

#include <cerrno>
#include <csignal>
#include <sys/mount.h>
#include <sys/stat.h>

namespace {

void setDefault(const char *name, const QByteArray &value)
{
	if (qgetenv(name).isNull())
		qputenv(name, value);
}

#ifdef EVO_EMBEDDED
// chromium's shared memory; the images do not always mount it
bool devShm()
{
	struct stat st;
	if (stat("/dev/shm", &st) == 0)
		return true;
	if (errno != ENOENT || mkdir("/dev/shm", 01777) != 0)
		return false;
	return mount("tmpfs", "/dev/shm", "tmpfs", 0, "mode=1777") == 0;
}
#endif

QString option(int argc, char **argv, const char *name, const QString &def)
{
	for (int i = 1; i + 1 < argc; i++)
		if (!qstrcmp(argv[i], name))
			return QString::fromLocal8Bit(argv[i + 1]);
	return def;
}

// the surface for the HDMI video mode (as videomode::uiHeight in evod)
QString sizeForVideoMode()
{
	QFile f(QStringLiteral("/proc/stb/video/videomode"));
	QByteArray mode = f.open(QIODevice::ReadOnly) ? f.readLine().trimmed() : QByteArray();
	return mode.startsWith("1080") || mode.startsWith("2160") ? QStringLiteral("1920x1080") : QStringLiteral("1280x720");
}

} // namespace

int main(int argc, char **argv)
{
	// before QApplication: the platform plugin reads these
	QString size = option(argc, argv, "--size", QStringLiteral("auto"));
	if (size == QLatin1String("auto"))
		size = sizeForVideoMode();
	bool gpu = qgetenv("EVO_BROWSER_GPU") == "1";
	for (int i = 1; i < argc; i++)
		if (!qstrcmp(argv[i], "--gpu"))
			gpu = true;
#ifdef EVO_EMBEDDED
	if (!devShm())
		qWarning("/dev/shm: %s", strerror(errno));
	setDefault("QT_QPA_PLATFORM", "eglfs");
	setDefault("QT_QPA_EGLFS_HIDECURSOR", "1");
	setDefault("QT_QPA_FONTDIR", "/usr/share/fonts");
	// the input devices are evo-browser's (remote.cpp), not Qt's evdev
	setDefault("QT_QPA_EGLFS_DISABLE_INPUT", "1");
	setDefault("QT_QPA_EVDEV_KEYBOARD_PARAMETERS", "grab=0");
	QStringList wh = size.split(QLatin1Char('x'));
	if (wh.size() == 2) {
		setDefault("QT_QPA_EGLFS_WIDTH", wh[0].toLatin1());
		setDefault("QT_QPA_EGLFS_HEIGHT", wh[1].toLatin1());
	}
	setDefault("QTWEBENGINE_DISABLE_SANDBOX", "1");
	QByteArray flags = qgetenv("QTWEBENGINE_CHROMIUM_FLAGS");
	if (gpu && wh.size() == 2 && wh[1].toInt() > 720) {
		qWarning("evo-browser: %s, rendering in software (--gpu only up to 720 lines)", qPrintable(size));
		gpu = false;
	}
	if (gpu)
		// the Broadcom driver is on no list chromium knows: without
		// --ignore-gpu-blocklist it would fall back to software silently.
		// Its glInvalidateFramebuffer crashes (SIGSEGV in libv3ddriver.so,
		// called for glDiscardFramebufferEXT by the compositor, hd51
		// 20250217 driver): chromium's workaround disable_discard_framebuffer
		// leaves the call out
		flags += " --ignore-gpu-blocklist --enable-gpu-rasterization --disable_discard_framebuffer";
	else if (!flags.split(' ').contains("--disable-gpu"))
		flags += " --disable-gpu";
	qputenv("QTWEBENGINE_CHROMIUM_FLAGS", flags.trimmed());
#endif
	// chromium's GPU process renders into textures Qt composites: the
	// contexts have to share (QtWebEngine requires it before QApplication)
	QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
	QCoreApplication::setApplicationName(QStringLiteral("evo-browser"));
	QCoreApplication::setApplicationVersion(QStringLiteral("0.1"));

	QApplication app(argc, argv);

	QCommandLineParser parser;
	parser.setApplicationDescription(QStringLiteral("evo – Oberfläche"));
	parser.addHelpOption();
	parser.addVersionOption();
	parser.addOption({QStringLiteral("url"), QStringLiteral("interface to show"), QStringLiteral("url"), QStringLiteral("http://127.0.0.1:8090/")});
	parser.addOption({QStringLiteral("gpu"), QStringLiteral("render the page with GLES (default: CPU)")});
	parser.addOption({QStringLiteral("size"), QStringLiteral("window size (box: the eglfs surface), auto: from the video mode"), QStringLiteral("WxH|auto"), QStringLiteral("auto")});
	parser.process(app);

	QLockFile lock(QDir::tempPath() + QStringLiteral("/evo-browser.lock"));
	if (!lock.tryLock(100)) {
		qWarning("evo-browser runs already");
		return 1;
	}
	// SIGTERM/SIGINT: leave through the event loop, so the input devices are
	// released and the window is torn down cleanly
	std::signal(SIGTERM, [](int) { QCoreApplication::quit(); });
	std::signal(SIGINT, [](int) { QCoreApplication::quit(); });

	auto *settings = QWebEngineSettings::defaultSettings();
	settings->setAttribute(QWebEngineSettings::ShowScrollBars, false);
	settings->setAttribute(QWebEngineSettings::PlaybackRequiresUserGesture, false);
	settings->setAttribute(QWebEngineSettings::FocusOnNavigationEnabled, true);
	settings->setAttribute(QWebEngineSettings::SpatialNavigationEnabled, false); // the UI moves focus itself
	settings->setAttribute(QWebEngineSettings::LocalContentCanAccessRemoteUrls, true);
	QWebEngineProfile::defaultProfile()->setHttpUserAgent(
		QWebEngineProfile::defaultProfile()->httpUserAgent() + QStringLiteral(" evo-browser/0.1"));
	// the interface comes from evod each time: no disk cache to go stale
	QWebEngineProfile::defaultProfile()->setHttpCacheType(QWebEngineProfile::MemoryHttpCache);

	evo::View view(QUrl(parser.value(QStringLiteral("url"))));
	// transparent before show: on eglfs the surface and backing store are
	// created on show, an opaque one hides the video plane
	view.setAttribute(Qt::WA_TranslucentBackground);
	view.setStyleSheet(QStringLiteral("background: transparent;"));
	view.setWindowFlags(Qt::FramelessWindowHint);
#ifdef EVO_EMBEDDED
	view.showFullScreen();
	evo::Remote remote;
	QObject::connect(&remote, &evo::Remote::key, &view, &evo::View::sendKey);
	evo::Screen screen(&view);
#else
	// desktop: the keyboard reaches the page as ordinary key events
	QStringList wh = size.split(QLatin1Char('x'));
	view.resize(wh.value(0, QStringLiteral("1280")).toInt(), wh.value(1, QStringLiteral("720")).toInt());
	view.show();
#endif
	view.setFocus();
	return app.exec();
}
