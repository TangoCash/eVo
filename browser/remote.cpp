#include "remote.h"

#include <QDir>
#include <QFileInfo>
#include <QTimer>

#include <cerrno>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace evo {

namespace {

bool hasKeys(int fd)
{
	unsigned long ev = 0;
	if (::ioctl(fd, EVIOCGBIT(0, sizeof(ev)), &ev) < 0)
		return false;
	return ev & (1UL << EV_KEY);
}

} // namespace

Remote::Remote(QObject *parent) : QObject(parent)
{
	watcher_.addPath(QStringLiteral("/dev/input"));
	// mdev creates the node before its permissions and the driver are
	// ready: look again a moment later
	connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, [this] { QTimer::singleShot(300, this, &Remote::scan); });
	scan();
}

Remote::~Remote()
{
	for (const QString &p : devices_.keys())
		drop(p);
}

void Remote::scan()
{
	const QStringList now = QDir(QStringLiteral("/dev/input")).entryList({QStringLiteral("event*")}, QDir::System);
	for (const QString &p : devices_.keys())
		if (!now.contains(QFileInfo(p).fileName()))
			drop(p);
	for (const QString &n : now) {
		QString p = QStringLiteral("/dev/input/") + n;
		if (!devices_.contains(p))
			open(p);
	}
}

void Remote::open(const QString &path)
{
	int fd = ::open(path.toLocal8Bit().constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) {
		qWarning("%s: %s", qPrintable(path), strerror(errno));
		return;
	}
	if (!hasKeys(fd)) { // mice, accelerometers, …
		::close(fd);
		return;
	}
	char name[128] = {};
	::ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
	// the keys are evo's while it runs: nothing else acts on them twice
	// event times on the monotonic clock, comparable with performance.now()
	// offsets in the page
	int clk = CLOCK_MONOTONIC;
	::ioctl(fd, EVIOCSCLOCKID, &clk);
	if (::ioctl(fd, EVIOCGRAB, 1) < 0)
		qWarning("%s: cannot grab: %s", qPrintable(path), strerror(errno));
	Device d;
	d.fd = fd;
	d.name = QString::fromLocal8Bit(name);
	d.notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
	connect(d.notifier, &QSocketNotifier::activated, this, [this, path] { read(path); });
	devices_.insert(path, d);
	qInfo("input: %s \"%s\"", qPrintable(path), qPrintable(d.name));
}

void Remote::drop(const QString &path)
{
	auto it = devices_.find(path);
	if (it == devices_.end())
		return;
	delete it->notifier;
	::ioctl(it->fd, EVIOCGRAB, 0);
	::close(it->fd);
	devices_.erase(it);
}

void Remote::read(const QString &path)
{
	auto it = devices_.find(path);
	if (it == devices_.end())
		return;
	struct input_event ev[32];
	for (;;) {
		ssize_t n = ::read(it->fd, ev, sizeof(ev));
		if (n < 0) {
			if (errno == EINTR)
				continue;
			if (errno != EAGAIN) { // ENODEV: unplugged
				QString name = it->name;
				drop(path);
				qInfo("input: %s \"%s\" gone", qPrintable(path), qPrintable(name));
			}
			return;
		}
		if (n == 0)
			return;
		QString device = it->name;
		for (size_t i = 0; i < size_t(n) / sizeof(ev[0]); i++)
			if (ev[i].type == EV_KEY)
				emit key(ev[i].code, ev[i].value, device, ev[i].time.tv_sec * 1000.0 + ev[i].time.tv_usec / 1000.0);
		if (size_t(n) < sizeof(ev))
			return;
		it = devices_.find(path); // a slot may have dropped it
		if (it == devices_.end())
			return;
	}
}

} // namespace evo
