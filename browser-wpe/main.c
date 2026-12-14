/* evo-browser-wpe: evo's interface in WPE WebKit, the counterpart of the Qt
 * WebEngine evo-browser (browser/). One transparent web view, rendered by
 * the GPU into a window of the box's driver (wpebackend-stb of the
 * buildsystem: NXPL window on the graphics plane on Broadcom, Mali fbdev
 * window on fb0 on HiSilicon), the video plane below it; the input devices
 * grabbed and handed to the page as 'evo-key' events (as browser/remote.cpp
 * and view.cpp); "screenshot" on the FIFO /tmp/evo-browser.cmd writes
 * /tmp/evo-browser.screen for evo-grab (as browser/screen.cpp).
 *
 *   evo-browser-wpe [--url URL] [--size WxH|auto]   (--gpu is ignored: always)
 *
 * --size auto (the default): from the HDMI video mode, 1920x1080 for
 * 1080i/p and 2160p, else 1280x720 (as the Qt browser). On Mali the
 * backend takes the framebuffer's size instead.
 */
#include <wpe/webkit.h>
#include <wpe-stb/wpe-stb.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <glib-unix.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static WebKitWebView *view;
static GMainLoop *loop;
static const char *url = "http://127.0.0.1:8090/";
static gboolean ready, waiting;
static guint retry_id;

/* ---- page -------------------------------------------------------- */

static void load_ui(void)
{
	waiting = FALSE;
	webkit_web_view_load_uri(view, url);
}

static gboolean retry_cb(gpointer d)
{
	(void)d;
	retry_id = 0;
	load_ui();
	return G_SOURCE_REMOVE;
}

static void retry_later(guint ms)
{
	ready = FALSE;
	if (retry_id)
		g_source_remove(retry_id);
	retry_id = g_timeout_add(ms, retry_cb, NULL);
}

static gboolean on_load_failed(WebKitWebView *v, WebKitLoadEvent e, const char *uri, GError *err, gpointer d)
{
	(void)v; (void)e; (void)d;
	fprintf(stderr, "load %s failed: %s, again in 2 s\n", uri, err ? err->message : "?");
	waiting = TRUE;
	retry_later(2000);
	return TRUE; /* no error page */
}

static void on_load_changed(WebKitWebView *v, WebKitLoadEvent e, gpointer d)
{
	(void)v; (void)d;
	if (e == WEBKIT_LOAD_FINISHED && !waiting) {
		ready = TRUE;
		fprintf(stderr, "interface loaded\n");
	}
}

static void on_process_gone(WebKitWebView *v, WebKitWebProcessTerminationReason r, gpointer d)
{
	(void)v; (void)d;
	fprintf(stderr, "web process gone (%d), loading again\n", r);
	retry_later(500);
}

/* ---- input (browser/remote.cpp) ------------------------------------ */

struct device {
	int fd;
	char name[128];
	guint watch;
	char path[64];
};
static GHashTable *devices; /* path -> struct device */

static void send_key(int code, int value, const char *dev, double ms)
{
	if (!ready)
		return;
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	double age = now.tv_sec * 1000.0 + now.tv_nsec / 1e6 - ms;
	GString *d = g_string_new(NULL);
	for (const char *p = dev; *p; p++) {
		if (*p == '\\' || *p == '\'')
			g_string_append_c(d, '\\');
		g_string_append_c(d, *p);
	}
	char *js = g_strdup_printf("window.dispatchEvent(new CustomEvent('evo-key',{detail:{code:%d,value:%d,device:'%s',age:%.1f}}))",
				   code, value, d->str, age);
	webkit_web_view_evaluate_javascript(view, js, -1, NULL, NULL, NULL, NULL, NULL);
	g_free(js);
	g_string_free(d, TRUE);
}

static void drop(const char *path)
{
	struct device *dv = g_hash_table_lookup(devices, path);
	if (!dv)
		return;
	g_source_remove(dv->watch);
	ioctl(dv->fd, EVIOCGRAB, 0);
	close(dv->fd);
	g_hash_table_remove(devices, path);
}

static gboolean on_input(gint fd, GIOCondition cond, gpointer data)
{
	struct device *dv = data;
	(void)cond;
	struct input_event ev[32];
	for (;;) {
		ssize_t n = read(fd, ev, sizeof(ev));
		if (n < 0) {
			if (errno == EINTR)
				continue;
			if (errno != EAGAIN) {
				fprintf(stderr, "input: %s \"%s\" gone\n", dv->path, dv->name);
				char path[64];
				g_strlcpy(path, dv->path, sizeof(path));
				dv->watch = 0;
				ioctl(dv->fd, EVIOCGRAB, 0);
				close(dv->fd);
				g_hash_table_remove(devices, path);
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		for (size_t i = 0; i < (size_t)n / sizeof(ev[0]); i++)
			if (ev[i].type == EV_KEY)
				send_key(ev[i].code, ev[i].value, dv->name, ev[i].time.tv_sec * 1000.0 + ev[i].time.tv_usec / 1000.0);
		if ((size_t)n < sizeof(ev))
			return G_SOURCE_CONTINUE;
	}
}

static void open_device(const char *path)
{
	int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0)
		return;
	unsigned long evb = 0;
	if (ioctl(fd, EVIOCGBIT(0, sizeof(evb)), &evb) < 0 || !(evb & (1UL << EV_KEY))) {
		close(fd);
		return;
	}
	struct device *dv = g_new0(struct device, 1);
	dv->fd = fd;
	g_strlcpy(dv->path, path, sizeof(dv->path));
	ioctl(fd, EVIOCGNAME(sizeof(dv->name) - 1), dv->name);
	int clk = CLOCK_MONOTONIC;
	ioctl(fd, EVIOCSCLOCKID, &clk);
	if (ioctl(fd, EVIOCGRAB, 1) < 0)
		fprintf(stderr, "%s: cannot grab: %s\n", path, strerror(errno));
	dv->watch = g_unix_fd_add(fd, G_IO_IN | G_IO_ERR | G_IO_HUP, on_input, dv);
	g_hash_table_insert(devices, g_strdup(path), dv);
	fprintf(stderr, "input: %s \"%s\"\n", path, dv->name);
}

static gboolean scan(gpointer d)
{
	(void)d;
	DIR *dir = opendir("/dev/input");
	if (!dir)
		return G_SOURCE_CONTINUE;
	struct dirent *e;
	while ((e = readdir(dir))) {
		if (strncmp(e->d_name, "event", 5))
			continue;
		char path[64];
		snprintf(path, sizeof(path), "/dev/input/%s", e->d_name);
		if (!g_hash_table_contains(devices, path))
			open_device(path);
	}
	closedir(dir);
	return G_SOURCE_CONTINUE;
}

/* ---- screenshot FIFO (browser/screen.cpp) -------------------------- */

static void snapshot_done(GObject *o, GAsyncResult *res, gpointer d)
{
	(void)d;
	GError *err = NULL;
	WebKitImage *img = webkit_web_view_get_snapshot_finish(WEBKIT_WEB_VIEW(o), res, &err);
	if (!img) {
		fprintf(stderr, "screen: %s\n", err ? err->message : "?");
		g_clear_error(&err);
		return;
	}
	int w = webkit_image_get_width(img), h = webkit_image_get_height(img);
	guint stride = webkit_image_get_stride(img);
	GBytes *b = webkit_image_as_bytes(img);
	gsize len;
	const guint8 *px = g_bytes_get_data(b, &len);
	FILE *f = fopen("/tmp/evo-browser.screen.tmp", "wb");
	if (f) {
		guint32 head[3] = {0x53424248, (guint32)w, (guint32)h};
		fwrite(head, sizeof(head), 1, f);
		for (int y = 0; y < h; y++) /* premultiplied BGRA rows */
			fwrite(px + (gsize)y * stride, 4, w, f);
		fclose(f);
		rename("/tmp/evo-browser.screen.tmp", "/tmp/evo-browser.screen");
	}
	g_object_unref(img);
}

static gboolean on_cmd(gint fd, GIOCondition c, gpointer d)
{
	(void)c; (void)d;
	char buf[256];
	ssize_t n = read(fd, buf, sizeof(buf) - 1);
	if (n > 0) {
		buf[n] = 0;
		if (strstr(buf, "screenshot"))
			webkit_web_view_get_snapshot(view, WEBKIT_SNAPSHOT_REGION_VISIBLE, WEBKIT_SNAPSHOT_OPTIONS_TRANSPARENT_BACKGROUND,
						     NULL, snapshot_done, NULL);
	}
	return G_SOURCE_CONTINUE;
}

static void cmd_fifo(void)
{
	const char *p = "/tmp/evo-browser.cmd";
	struct stat st;
	if (stat(p, &st) != 0 && mkfifo(p, 0600) != 0)
		return;
	int fd = open(p, O_RDWR | O_NONBLOCK | O_CLOEXEC); /* no EOF when a writer goes */
	if (fd >= 0)
		g_unix_fd_add(fd, G_IO_IN, on_cmd, NULL);
}

/* ---- the page's console in the output (?keylog) ------------------- */

static void on_console(WebKitUserContentManager *m, JSCValue *v, gpointer d)
{
	(void)m; (void)d;
	char *t = jsc_value_to_string(v);
	fprintf(stderr, "js %s\n", t);
	g_free(t);
}

static const char kConsoleJs[] =
	"(function(){for(const l of ['info','log','warn','error']){const o=console[l];"
	"console[l]=function(...a){try{webkit.messageHandlers.evolog.postMessage(l+': '+a.join(' '))}catch(e){}"
	"return o.apply(console,a)}}})()";

/* ---- main ---------------------------------------------------------- */

static gboolean on_signal(gpointer d)
{
	(void)d;
	g_main_loop_quit(loop);
	return G_SOURCE_REMOVE;
}

static void size_for_video_mode(char *out, size_t n)
{
	char mode[32] = "";
	FILE *f = fopen("/proc/stb/video/videomode", "r");
	if (f) {
		if (!fgets(mode, sizeof(mode), f))
			mode[0] = 0;
		fclose(f);
	}
	g_strlcpy(out, !strncmp(mode, "1080", 4) || !strncmp(mode, "2160", 4) ? "1920x1080" : "1280x720", n);
}

int main(int argc, char **argv)
{
	/* the images' fontconfig has no configuration of its own: the one
	   wpewebkit installs (the fonts in /usr/share/fonts) */
	setenv("FONTCONFIG_FILE", "/etc/fonts/fonts.conf", 0);
	/* https (glib-networking with OpenSSL): the CA bundle of the images,
	   OpenSSL's default /etc/ssl/cert.pem is not there */
	setenv("SSL_CERT_FILE", "/etc/ssl/certs/ca-certificates.crt", 0);
	char size[32] = "auto";
	for (int i = 1; i + 1 < argc; i++) {
		if (!strcmp(argv[i], "--url"))
			url = argv[++i];
		else if (!strcmp(argv[i], "--size"))
			g_strlcpy(size, argv[++i], sizeof(size));
	}
	if (!strcmp(size, "auto"))
		size_for_video_mode(size, sizeof(size));
	unsigned w = 1280, h = 720;
	sscanf(size, "%ux%u", &w, &h);
	fprintf(stderr, "evo-browser-wpe (WPE %u.%u.%u): %s, surface %ux%u\n", webkit_get_major_version(), webkit_get_minor_version(),
		webkit_get_micro_version(), url, w, h);

	wpe_loader_init(WPE_STB_BACKEND_LIBRARY);
	loop = g_main_loop_new(NULL, FALSE);

	WebKitWebViewBackend *backend = webkit_web_view_backend_new(wpe_stb_view_backend_create(w, h), NULL, NULL);
	WebKitNetworkSession *session = webkit_network_session_new_ephemeral(); /* no disk cache to go stale */
	WebKitSettings *settings = webkit_settings_new_with_settings(
		"enable-write-console-messages-to-stdout", FALSE,
		"enable-developer-extras", FALSE,
		"media-playback-requires-user-gesture", FALSE,
		"allow-file-access-from-file-urls", TRUE,
		"enable-page-cache", FALSE,
		NULL);
	const char *ua = webkit_settings_get_user_agent(settings);
	/* the interface tells the box from a desktop browser by "evo-browser"
	   (ui/src/main.tsx) */
	char *nua = g_strdup_printf("%s evo-browser/0.1", ua);
	webkit_settings_set_user_agent(settings, nua);
	g_free(nua);
	WebKitUserContentManager *ucm = webkit_user_content_manager_new();
	webkit_user_content_manager_register_script_message_handler(ucm, "evolog", NULL);
	g_signal_connect(ucm, "script-message-received::evolog", G_CALLBACK(on_console), NULL);
	WebKitUserScript *us = webkit_user_script_new(kConsoleJs, WEBKIT_USER_CONTENT_INJECT_TOP_FRAME,
						     WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, NULL, NULL);
	webkit_user_content_manager_add_script(ucm, us);
	webkit_user_script_unref(us);
	view = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW, "backend", backend, "network-session", session, "settings", settings,
					    "user-content-manager", ucm, NULL));
	WebKitColor transparent = {0, 0, 0, 0};
	webkit_web_view_set_background_color(view, &transparent);
	g_signal_connect(view, "load-failed", G_CALLBACK(on_load_failed), NULL);
	g_signal_connect(view, "load-changed", G_CALLBACK(on_load_changed), NULL);
	g_signal_connect(view, "web-process-terminated", G_CALLBACK(on_process_gone), NULL);

	devices = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	scan(NULL);
	g_timeout_add_seconds(2, scan, NULL); /* hot-plugged devices */
	cmd_fifo();
	g_unix_signal_add(SIGTERM, on_signal, NULL);
	g_unix_signal_add(SIGINT, on_signal, NULL);

	load_ui();
	g_main_loop_run(loop);

	GList *paths = g_hash_table_get_keys(devices);
	for (GList *l = paths; l; l = l->next) {
		char *p = g_strdup(l->data);
		drop(p);
		g_free(p);
	}
	g_list_free(paths);
	g_object_unref(view);
	return 0;
}
