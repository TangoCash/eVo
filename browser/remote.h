// The input devices (/dev/input/event*): each one grabbed (EVIOCGRAB, so no
// other process acts on its keys) and its key events passed on as they are
// — Linux key code, 0 release / 1 press / 2 auto-repeat, device name and the
// kernel's time of the event (ms, CLOCK_MONOTONIC when the driver sets it,
// for latency measurements in the page). What a
// key means is the interface's business (ui/src/nav/keys.ts).
//
// Devices that come later (USB keyboards, a second remote) are picked up
// when /dev/input changes; a device that goes away is dropped.
#pragma once

#include <QFileSystemWatcher>
#include <QMap>
#include <QObject>
#include <QSocketNotifier>
#include <QString>

namespace evo {

class Remote : public QObject {
	Q_OBJECT
public:
	explicit Remote(QObject *parent = nullptr);
	~Remote() override;

signals:
	void key(int code, int value, const QString &device, double timeMs);

private:
	struct Device {
		int fd = -1;
		QString name;
		QSocketNotifier *notifier = nullptr;
	};
	void scan();
	void open(const QString &path);
	void drop(const QString &path);
	void read(const QString &path);

	QMap<QString, Device> devices_;
	QFileSystemWatcher watcher_;
};

} // namespace evo
