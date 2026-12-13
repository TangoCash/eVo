#include "view.h"

#include <QFile>
#include <QWebEnginePage>
#include <QWebEngineProfile>

#include <ctime>

namespace evo {

namespace {

// shown while evod does not answer (boot, restart): the eVo splash, as the
// interface's index.html shows it while it loads. splash.css and the font
// come from the installed interface, read here and put into the page: a
// font from a file:// URL is blocked (fonts need CORS), the text stayed
// invisible (font-display: block).
const char *kUiDir = "/usr/share/evo/ui/";

QByteArray readFile(const QString &path)
{
	QFile f(path);
	return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QString waitingPage()
{
	static QString page;
	if (!page.isEmpty())
		return page;
	QString dir = QString::fromLatin1(kUiDir);
	QString css = QString::fromUtf8(readFile(dir + QStringLiteral("splash.css")));
	QByteArray font = readFile(dir + QStringLiteral("fonts/inter-latin-wght-normal.woff2"));
	if (!font.isEmpty())
		css.replace(QStringLiteral("url(fonts/inter-latin-wght-normal.woff2)"),
			    QStringLiteral("url(data:font/woff2;base64,") + QString::fromLatin1(font.toBase64()) + QStringLiteral(")"));
	page = QStringLiteral("<!doctype html><html class=\"splash-page\"><head><meta charset=\"utf-8\"><style>") + css +
	       QStringLiteral("</style></head><body><div class=\"splash\"><div class=\"splash__mark\">e<span>V</span>o</div>"
			      "<div class=\"splash__bar\"></div></div></body></html>");
	return page;
}

} // namespace

// the page's console in evo-browser's output (the interface logs key
// latency there with ?keylog)
class Page : public QWebEnginePage {
public:
	using QWebEnginePage::QWebEnginePage;

protected:
	void javaScriptConsoleMessage(JavaScriptConsoleMessageLevel level, const QString &message, int line, const QString &source) override
	{
		const char *l = level == ErrorMessageLevel ? "error" : level == WarningMessageLevel ? "warn" : "info";
		qInfo("js %s: %s (%s:%d)", l, qPrintable(message), qPrintable(QUrl(source).fileName()), line);
	}
};

View::View(const QUrl &url, QWidget *parent) : QWebEngineView(parent), url_(url)
{
	setPage(new Page(QWebEngineProfile::defaultProfile(), this));
	page()->setBackgroundColor(Qt::transparent);
	setContextMenuPolicy(Qt::NoContextMenu);

	retry_.setSingleShot(true);
	connect(&retry_, &QTimer::timeout, this, [this] { load(url_); });

	connect(this, &QWebEngineView::loadFinished, this, [this](bool ok) {
		if (waiting_) { // the waiting page: now (again) the interface
			waiting_ = false;
			retry_.start(firstTry_ ? 300 : 2000);
			firstTry_ = false;
			return;
		}
		ready_ = ok;
		if (!ok)
			retry();
	});
	connect(page(), &QWebEnginePage::renderProcessTerminated, this,
		[this](QWebEnginePage::RenderProcessTerminationStatus, int code) {
			qWarning("renderer gone (%d), loading again", code);
			ready_ = false;
			retry();
		});
	// the splash at once, the interface right after: until it is loaded
	// (and while evod starts) the screen shows the splash
	waiting_ = true;
	setHtml(waitingPage());
}

void View::retry()
{
	waiting_ = true;
	setHtml(waitingPage());
}

void View::sendKey(int code, int value, const QString &device, double timeMs)
{
	if (!ready_)
		return;
	QString dev = device;
	dev.replace(QLatin1Char('\\'), QLatin1String("\\\\")).replace(QLatin1Char('\''), QLatin1String("\\'"));
	// age: how long ago the kernel saw it, so the page can tell its own
	// latency (performance.now() runs on another clock)
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	double age = now.tv_sec * 1000.0 + now.tv_nsec / 1e6 - timeMs;
	page()->runJavaScript(QStringLiteral("window.dispatchEvent(new CustomEvent('evo-key',"
					     "{detail:{code:%1,value:%2,device:'%3',age:%4}}))")
				      .arg(code)
				      .arg(value)
				      .arg(dev)
				      .arg(age, 0, 'f', 1));
}

} // namespace evo
