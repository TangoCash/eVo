/* evo-grab: a PNG of what the receiver shows, on its own — no neutrino, no
 * evod needed. Layers, bottom up:
 *
 *   video    the decoder's picture: a read() of /dev/dvb/adapter0/video0
 *            (and video1, picture in picture, while /proc/stb/vmpeg/1/visible)
 *            gives a 1920x1080 BGR24 snapshot (Broadcom; as libstb-hal's
 *            libarmbox cVideo::GetScreenImage), put where the video plane
 *            shows it (/proc/stb/vmpeg/0/dst_*, in 720x576 units)
 *   fb0      the framebuffer (neutrino's OSD), the page shown, BGRA
 *   browsers pages on an EGL plane, which nothing outside the browser can
 *            read: asked over their FIFOs (evo-browser, openhbbtvbrowser),
 *            "HBBS" + width + height + BGRA rows each
 *
 * scaled to the output size and written as an RGB PNG (zlib only).
 *
 *   evo-grab [-o file.png|-] [-s WxH] [-V] [-F] [-B] [-q]
 *     -o  output, default /tmp/screen.png; - for stdout
 *     -s  size, default 1280x720
 *     -V / -F / -B  leave out the video / the framebuffer / the browsers
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

#define VIDEO_W 1920
#define VIDEO_H 1080

static int quiet;
#define note(...) do { if (!quiet) fprintf(stderr, __VA_ARGS__); } while (0)

/* the picture being built: RGB, w x h */
struct canvas {
	int w, h;
	uint8_t *rgb;
};

static long ms_now(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* --- sampling ----------------------------------------------------------- */

/* bilinear source position for destination pixel d of n over a source of
   length s: integer part and 8 bit fraction */
static void spos(int d, int n, int s, int *i, int *f)
{
	long p = ((2L * d + 1) * s * 256) / (2L * n) - 128; /* centres aligned */
	if (p < 0)
		p = 0;
	if (p > (long)(s - 1) * 256)
		p = (long)(s - 1) * 256;
	*i = (int)(p >> 8);
	*f = (int)(p & 255);
}

/* the video, BGR24 sw x sh, scaled into the rectangle x,y,w,h */
static void put_video(struct canvas *c, const uint8_t *src, int sw, int sh, int rx, int ry, int rw, int rh)
{
	for (int y = 0; y < rh; y++) {
		int dy = ry + y;
		if (dy < 0 || dy >= c->h)
			continue;
		int sy, fy;
		spos(y, rh, sh, &sy, &fy);
		int sy1 = sy + 1 < sh ? sy + 1 : sy;
		const uint8_t *r0 = src + (size_t)sy * sw * 3, *r1 = src + (size_t)sy1 * sw * 3;
		uint8_t *d = c->rgb + ((size_t)dy * c->w) * 3;
		for (int x = 0; x < rw; x++) {
			int dx = rx + x;
			if (dx < 0 || dx >= c->w)
				continue;
			int sx, fx;
			spos(x, rw, sw, &sx, &fx);
			int sx1 = sx + 1 < sw ? sx + 1 : sx;
			for (int k = 0; k < 3; k++) {
				int a = r0[sx * 3 + k] * (256 - fx) + r0[sx1 * 3 + k] * fx;
				int b = r1[sx * 3 + k] * (256 - fx) + r1[sx1 * 3 + k] * fx;
				/* BGR -> RGB */
				d[dx * 3 + 2 - k] = (uint8_t)((a * (256 - fy) + b * fy) >> 16);
			}
		}
	}
}

/* a BGRA layer (straight alpha, rows of stride bytes) over the whole canvas */
static void put_layer(struct canvas *c, const uint8_t *src, int sw, int sh, size_t stride)
{
	for (int y = 0; y < c->h; y++) {
		int sy, fy;
		spos(y, c->h, sh, &sy, &fy);
		int sy1 = sy + 1 < sh ? sy + 1 : sy;
		const uint8_t *r0 = src + (size_t)sy * stride, *r1 = src + (size_t)sy1 * stride;
		uint8_t *d = c->rgb + (size_t)y * c->w * 3;
		for (int x = 0; x < c->w; x++, d += 3) {
			int sx, fx;
			spos(x, c->w, sw, &sx, &fx);
			int sx1 = sx + 1 < sw ? sx + 1 : sx;
			const uint8_t *p00 = r0 + sx * 4, *p01 = r0 + sx1 * 4, *p10 = r1 + sx * 4, *p11 = r1 + sx1 * 4;
			if (!(p00[3] | p01[3] | p10[3] | p11[3]))
				continue;
			/* weights of the four, sum 65536 */
			int w00 = (256 - fx) * (256 - fy), w01 = fx * (256 - fy), w10 = (256 - fx) * fy, w11 = fx * fy;
			/* alpha-weighted, so transparent neighbours lend no colour */
			long a = (long)p00[3] * w00 + (long)p01[3] * w01 + (long)p10[3] * w10 + (long)p11[3] * w11;
			if (!a)
				continue;
			for (int k = 0; k < 3; k++) {
				long v = (long)p00[k] * p00[3] * w00 + (long)p01[k] * p01[3] * w01 + (long)p10[k] * p10[3] * w10 +
					 (long)p11[k] * p11[3] * w11;
				int col = (int)(v / a);
				int al = (int)(a >> 16); /* 0..255 */
				d[2 - k] = (uint8_t)((col * al + d[2 - k] * (255 - al) + 127) / 255);
			}
		}
	}
}

/* --- sources ------------------------------------------------------------ */

static int read_hex(const char *path, int *v)
{
	FILE *f = fopen(path, "r");
	if (!f)
		return -1;
	unsigned x;
	int ok = fscanf(f, "%x", &x) == 1;
	fclose(f);
	if (ok)
		*v = (int)x;
	return ok ? 0 : -1;
}

/* decoder `dec`'s picture where its plane shows it; decoder 1 (picture in
 * picture) only while it is visible */
static void grab_video(struct canvas *c, int dec)
{
	char path[64];
	if (dec > 0) {
		int vis = 0;
		snprintf(path, sizeof(path), "/proc/stb/vmpeg/%d/visible", dec);
		if (read_hex(path, &vis) < 0 || !vis)
			return;
	}
	snprintf(path, sizeof(path), "/dev/dvb/adapter0/video%d", dec);
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		note("video%d: %s\n", dec, strerror(errno));
		return;
	}
	size_t len = (size_t)VIDEO_W * VIDEO_H * 3;
	uint8_t *buf = malloc(len);
	ssize_t n = buf ? read(fd, buf, len) : -1;
	close(fd);
	if (n != (ssize_t)len) {
		note("video%d: no picture (%zd of %zu bytes)\n", dec, n, len);
		free(buf);
		return;
	}
	/* where the plane shows it: 720x576 units, 0 or nothing = full screen */
	int l = 0, t = 0, w = 720, h = 576;
	static const char *k[] = {"dst_left", "dst_top", "dst_width", "dst_height"};
	int *v[] = {&l, &t, &w, &h};
	for (int i = 0; i < 4; i++) {
		snprintf(path, sizeof(path), "/proc/stb/vmpeg/%d/%s", dec, k[i]);
		read_hex(path, v[i]);
	}
	if (w <= 0 || h <= 0)
		l = t = 0, w = 720, h = 576;
	int rx = l * c->w / 720, ry = t * c->h / 576, rw = w * c->w / 720, rh = h * c->h / 576;
	put_video(c, buf, VIDEO_W, VIDEO_H, rx, ry, rw, rh);
	note("video%d: %dx%d at %d,%d %dx%d\n", dec, VIDEO_W, VIDEO_H, rx, ry, rw, rh);
	free(buf);
}

static void grab_fb(struct canvas *c)
{
	int fd = open("/dev/fb0", O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		note("fb0: %s\n", strerror(errno));
		return;
	}
	struct fb_var_screeninfo var;
	struct fb_fix_screeninfo fix;
	if (ioctl(fd, FBIOGET_VSCREENINFO, &var) < 0 || ioctl(fd, FBIOGET_FSCREENINFO, &fix) < 0 ||
	    var.bits_per_pixel != 32) {
		note("fb0: not a 32 bit framebuffer\n");
		close(fd);
		return;
	}
	uint8_t *mem = mmap(NULL, fix.smem_len, PROT_READ, MAP_SHARED, fd, 0);
	close(fd);
	if (mem == MAP_FAILED) {
		note("fb0: mmap: %s\n", strerror(errno));
		return;
	}
	/* the page on screen (double buffering pans between pages) */
	size_t off = (size_t)var.yoffset * fix.line_length + (size_t)var.xoffset * 4;
	if (off + (size_t)var.yres * fix.line_length <= fix.smem_len) {
		put_layer(c, mem + off, var.xres, var.yres, fix.line_length);
		note("fb0: %ux%u (y offset %u)\n", var.xres, var.yres, var.yoffset);
	}
	munmap(mem, fix.smem_len);
}

/* a browser's page over its FIFO; nothing when the browser is not running */
static void grab_browser(struct canvas *c, const char *name)
{
	char fifo[64], screen[64];
	snprintf(fifo, sizeof(fifo), "/tmp/%s.cmd", name);
	snprintf(screen, sizeof(screen), "/tmp/%s.screen", name);
	struct stat st;
	if (stat(fifo, &st) < 0 || !S_ISFIFO(st.st_mode))
		return;
	unlink(screen);
	/* non-blocking: without a reader the open fails at once */
	int fd = open(fifo, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) {
		note("%s: not running\n", name);
		return;
	}
	int sent = write(fd, "screenshot\n", 11) == 11;
	close(fd);
	if (!sent)
		return;
	long t0 = ms_now();
	while (access(screen, R_OK) != 0) {
		if (ms_now() - t0 > 3000) {
			note("%s: no answer\n", name);
			return;
		}
		usleep(20 * 1000);
	}
	FILE *f = fopen(screen, "rb");
	if (!f)
		return;
	uint32_t head[3];
	if (fread(head, sizeof(head), 1, f) == 1 && head[0] == 0x53424248 && head[1] > 0 && head[2] > 0 &&
	    head[1] <= 4096 && head[2] <= 4096) {
		size_t len = (size_t)head[1] * head[2] * 4;
		uint8_t *page = malloc(len);
		if (page && fread(page, len, 1, f) == 1) {
			put_layer(c, page, (int)head[1], (int)head[2], (size_t)head[1] * 4);
			note("%s: %ux%u in %ld ms\n", name, head[1], head[2], ms_now() - t0);
		}
		free(page);
	}
	fclose(f);
}

/* --- PNG ---------------------------------------------------------------- */

static void be32(uint8_t *p, uint32_t v)
{
	p[0] = v >> 24, p[1] = v >> 16, p[2] = v >> 8, p[3] = v;
}

static int chunk(FILE *f, const char *type, const uint8_t *data, uint32_t len)
{
	uint8_t hdr[8];
	be32(hdr, len);
	memcpy(hdr + 4, type, 4);
	uLong crc = crc32(0, (const Bytef *)type, 4);
	if (len)
		crc = crc32(crc, data, len);
	uint8_t tail[4];
	be32(tail, (uint32_t)crc);
	return fwrite(hdr, 8, 1, f) == 1 && (!len || fwrite(data, len, 1, f) == 1) && fwrite(tail, 4, 1, f) == 1 ? 0 : -1;
}

static int write_png(const struct canvas *c, FILE *f)
{
	/* every row with the Sub filter: neighbouring pixels differ little */
	size_t row = (size_t)c->w * 3 + 1, rawlen = row * c->h;
	uint8_t *raw = malloc(rawlen);
	uLongf zlen = compressBound(rawlen);
	uint8_t *z = malloc(zlen);
	if (!raw || !z) {
		free(raw), free(z);
		return -1;
	}
	for (int y = 0; y < c->h; y++) {
		uint8_t *r = raw + y * row;
		const uint8_t *s = c->rgb + (size_t)y * c->w * 3;
		r[0] = 1;
		for (size_t i = 0; i < (size_t)c->w * 3; i++)
			r[1 + i] = (uint8_t)(s[i] - (i >= 3 ? s[i - 3] : 0));
	}
	int ret = -1;
	if (compress2(z, &zlen, raw, rawlen, 6) == Z_OK) {
		static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
		uint8_t ihdr[13];
		be32(ihdr, c->w), be32(ihdr + 4, c->h);
		ihdr[8] = 8, ihdr[9] = 2, ihdr[10] = ihdr[11] = ihdr[12] = 0; /* 8 bit RGB */
		if (fwrite(sig, 8, 1, f) == 1 && !chunk(f, "IHDR", ihdr, 13) && !chunk(f, "IDAT", z, (uint32_t)zlen) &&
		    !chunk(f, "IEND", NULL, 0))
			ret = 0;
	}
	free(raw), free(z);
	return ret;
}

int main(int argc, char **argv)
{
	const char *out = "/tmp/screen.png";
	int w = 1280, h = 720, video = 1, fb = 1, browsers = 1, opt;
	while ((opt = getopt(argc, argv, "o:s:VFBqh")) != -1) {
		switch (opt) {
		case 'o': out = optarg; break;
		case 's':
			if (sscanf(optarg, "%dx%d", &w, &h) != 2 || w < 16 || h < 16 || w > 4096 || h > 4096) {
				fprintf(stderr, "evo-grab: bad size %s\n", optarg);
				return 2;
			}
			break;
		case 'V': video = 0; break;
		case 'F': fb = 0; break;
		case 'B': browsers = 0; break;
		case 'q': quiet = 1; break;
		default:
			fprintf(stderr, "usage: evo-grab [-o file.png|-] [-s WxH] [-V no video] [-F no framebuffer] [-B no browsers] [-q]\n");
			return opt == 'h' ? 0 : 2;
		}
	}
	long t0 = ms_now();
	struct canvas c = {w, h, calloc((size_t)w * h, 3)}; /* black where nothing shows */
	if (!c.rgb)
		return 1;
	if (video) {
		grab_video(&c, 0);
		grab_video(&c, 1); /* picture in picture over it */
	}
	if (fb)
		grab_fb(&c);
	if (browsers) {
		grab_browser(&c, "openhbbtvbrowser");
		grab_browser(&c, "evo-browser");
	}
	FILE *f = strcmp(out, "-") ? fopen(out, "wb") : stdout;
	if (!f) {
		fprintf(stderr, "evo-grab: %s: %s\n", out, strerror(errno));
		return 1;
	}
	int ret = write_png(&c, f);
	if (f != stdout && fclose(f) != 0)
		ret = -1;
	if (ret)
		fprintf(stderr, "evo-grab: writing %s failed\n", out);
	else
		note("%s: %dx%d in %ld ms\n", out, w, h, ms_now() - t0);
	free(c.rgb);
	return ret ? 1 : 0;
}
