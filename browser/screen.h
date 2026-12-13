// Screenshots of the page. It is shown on an EGL plane nothing outside the
// browser can read, so a FIFO takes requests: "screenshot" on
// /tmp/evo-browser.cmd writes the window with its transparency to
// /tmp/evo-browser.screen — the format of openhbbtvbrowser's
// (package/openhbbtvbrowser/patches/0009): "HBBS", width, height (32 bit
// little endian each), then BGRA rows, not premultiplied. evo-grab
// (source/evo/grab) lays it over the video and the framebuffer.
#pragma once

#include <QObject>

class QWidget;

namespace evo {

class Screen : public QObject {
	Q_OBJECT
public:
	explicit Screen(QWidget *window, QObject *parent = nullptr);
	~Screen() override;

private:
	void read();
	void save();
	QWidget *window_;
	int fd_ = -1;
};

} // namespace evo
