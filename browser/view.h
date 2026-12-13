// The page: evo's interface from evod, transparent where the video plane
// shows through. Loads again when evod is not there yet or the renderer
// died; key events reach it as window events 'evo-key'.
#pragma once

#include <QTimer>
#include <QUrl>
#include <QWebEngineView>

namespace evo {

class View : public QWebEngineView {
	Q_OBJECT
public:
	View(const QUrl &url, QWidget *parent = nullptr);

public slots:
	/** a raw input event for the page: Linux key code, 0/1/2, device name,
	 *  event time (ms, CLOCK_MONOTONIC) */
	void sendKey(int code, int value, const QString &device, double timeMs);

private:
	void retry();
	QUrl url_;
	QTimer retry_;
	bool ready_ = false;
	bool waiting_ = false;
	bool firstTry_ = true; // the first load of the interface right after the splash
};

} // namespace evo
