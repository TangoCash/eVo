#include "screen.h"

#include <QFile>
#include <QImage>
#include <QPixmap>
#include <QSocketNotifier>
#include <QWidget>
#include <QtEndian>

#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace evo {

namespace {
const char *kFifo = "/tmp/evo-browser.cmd";
const char *kScreen = "/tmp/evo-browser.screen";
} // namespace

Screen::Screen(QWidget *window, QObject *parent) : QObject(parent), window_(window)
{
	::unlink(kFifo);
	if (::mkfifo(kFifo, 0600) < 0) {
		qWarning("screen: mkfifo %s: %s", kFifo, strerror(errno));
		return;
	}
	// read-write: no end of file when a writer goes away
	fd_ = ::open(kFifo, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (fd_ < 0)
		return;
	auto n = new QSocketNotifier(fd_, QSocketNotifier::Read, this);
	connect(n, &QSocketNotifier::activated, this, &Screen::read);
}

Screen::~Screen()
{
	if (fd_ >= 0) {
		::close(fd_);
		// without the FIFO a writer's open fails at once instead of waiting
		::unlink(kFifo);
	}
}

void Screen::read()
{
	char buf[256];
	ssize_t n;
	QByteArray cmds;
	while ((n = ::read(fd_, buf, sizeof(buf))) > 0)
		cmds.append(buf, int(n));
	if (cmds.contains("screenshot"))
		save();
}

void Screen::save()
{
	const QImage img = window_->grab().toImage().convertToFormat(QImage::Format_ARGB32);
	const QString tmp = QString::fromLatin1(kScreen) + QStringLiteral(".tmp");
	QFile f(tmp);
	if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
		return;
	const quint32 head[3] = {qToLittleEndian(quint32(0x53424248)), qToLittleEndian(quint32(img.width())),
				 qToLittleEndian(quint32(img.height()))};
	f.write(reinterpret_cast<const char *>(head), sizeof(head));
	for (int y = 0; y < img.height(); ++y)
		f.write(reinterpret_cast<const char *>(img.constScanLine(y)), img.width() * 4);
	f.close();
	// complete or not at all for the reader
	::rename(QFile::encodeName(tmp).constData(), kScreen);
}

} // namespace evo
