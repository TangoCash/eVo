#include "lcd.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <linux/fb.h>
#include <png.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H

namespace evo {
namespace lcd {

namespace {

// from neutrino's driver headers, as graphlcd's vuplus4k.h has them
constexpr int kAscMode = 21 | 0x1000; // LCD_IOCTL_ASC_MODE
constexpr int kModeBin = 1;           // LCD_MODE_BIN

const char *const kFonts[] = {
	"/usr/share/evo/ui/fonts/roboto-regular.ttf",
	"/usr/share/fonts/ubuntu-r-webfont.ttf",
	"/usr/share/fonts/neutrino.ttf",
};

/** the driver writes its numbers in hex */
int procHex(const char *path)
{
	unsigned v = 0;
	if (FILE *f = fopen(path, "r")) {
		if (fscanf(f, "%x", &v) != 1)
			v = 0;
		fclose(f);
	}
	return (int)v;
}

/** the character at i, which moves behind it; bad bytes give U+FFFD */
uint32_t next(const std::string &s, size_t &i)
{
	const unsigned char c = s[i++];
	if (c < 0x80)
		return c;
	const int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : -1;
	if (more < 0)
		return 0xfffd;
	uint32_t u = c & (0x3f >> more);
	for (int n = 0; n < more; n++) {
		if (i >= s.size() || ((unsigned char)s[i] & 0xc0) != 0x80)
			return 0xfffd;
		u = u << 6 | ((unsigned char)s[i++] & 0x3f);
	}
	return u;
}

} // namespace

Lcd::~Lcd()
{
	if (face_)
		FT_Done_Face(face_);
	if (ft_)
		FT_Done_FreeType(ft_);
	if (fb_)
		munmap(fb_, fbSize_);
	if (fd_ >= 0)
		::close(fd_);
}

bool Lcd::loadFont()
{
	if (FT_Init_FreeType(&ft_))
		return false;
	for (const char *f : kFonts)
		if (!FT_New_Face(ft_, f, 0, &face_))
			break;
	return face_ != nullptr;
}

bool Lcd::openFramebuffer(const std::string &device)
{
	const int fd = ::open(device.c_str(), O_RDWR | O_CLOEXEC);
	if (fd < 0)
		return false;
	fb_var_screeninfo v;
	fb_fix_screeninfo f;
	memset(&v, 0, sizeof v);
	memset(&f, 0, sizeof f);
	// its size and format as the driver has them; larger ones are no front display
	const bool ok = !ioctl(fd, FBIOGET_VSCREENINFO, &v) && !ioctl(fd, FBIOGET_FSCREENINFO, &f) &&
			(v.bits_per_pixel == 16 || v.bits_per_pixel == 32) && v.xres >= 200 && v.yres >= 120 && v.xres <= 800 && v.yres <= 480;
	const size_t bytes = v.bits_per_pixel / 8, start = (size_t)v.yoffset * f.line_length + v.xoffset * bytes;
	const size_t size = ((size_t)v.yoffset + v.yres) * f.line_length;
	if (!ok || f.line_length < (v.xoffset + v.xres) * bytes || (f.smem_len && size > f.smem_len) || (!face_ && !loadFont())) {
		::close(fd);
		return false;
	}
	void *map = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (map == MAP_FAILED) {
		::close(fd);
		return false;
	}
	fd_ = fd;
	fb_ = (uint8_t *)map;
	fbSize_ = size;
	fbStart_ = start;
	fbLine_ = (int)f.line_length;
	fbBytes_ = (int)bytes;
	auto channel = [](const fb_bitfield &b) {
		Channel c;
		c.offset = (int)b.offset;
		c.length = (int)std::min<uint32_t>(b.length, 8);
		return c;
	};
	red_ = channel(v.red);
	green_ = channel(v.green);
	blue_ = channel(v.blue);
	alpha_ = channel(v.transp);
	w_ = (int)v.xres;
	h_ = (int)v.yres;
	px_.assign((size_t)w_ * h_, 0xff000000);
	return true;
}

void Lcd::writeFramebuffer()
{
	auto put = [](uint32_t c, int shift, const Channel &to) { return (c >> shift & 0xff) >> (8 - to.length) << to.offset; };
	for (int y = 0; y < h_; y++) {
		uint8_t *line = fb_ + fbStart_ + (size_t)y * fbLine_;
		for (int x = 0; x < w_; x++) {
			const uint32_t c = px_[(size_t)y * w_ + x];
			const uint32_t raw = put(c, 24, alpha_) | put(c, 16, red_) | put(c, 8, green_) | put(c, 0, blue_);
			if (fbBytes_ == 2)
				((uint16_t *)line)[x] = (uint16_t)raw;
			else
				((uint32_t *)line)[x] = raw;
		}
	}
}

bool Lcd::open(const std::string &device)
{
	w_ = procHex("/proc/stb/lcd/xres");
	h_ = procHex("/proc/stb/lcd/yres");
	if (procHex("/proc/stb/lcd/bpp") != 32 || w_ < 200 || h_ < 120 || w_ > 2000 || h_ > 2000)
		return false;
	if (!face_ && !loadFont())
		return false;
	fd_ = ::open(device.c_str(), O_RDWR | O_CLOEXEC);
	if (fd_ < 0)
		return false;
	int mode = kModeBin;
	(void)ioctl(fd_, kAscMode, &mode);
	px_.assign((size_t)w_ * h_, 0xff000000);
	return true;
}

void Lcd::clear(Color c)
{
	std::fill(px_.begin(), px_.end(), c | 0xff000000);
}

void Lcd::blend(int x, int y, Color c, unsigned alpha)
{
	if (x < 0 || y < 0 || x >= w_ || y >= h_ || !alpha)
		return;
	uint32_t &d = px_[(size_t)y * w_ + x];
	auto mix = [&](int shift) {
		const unsigned a = c >> shift & 0xff, b = d >> shift & 0xff;
		return ((a * alpha + b * (255 - alpha) + 127) / 255) << shift;
	};
	d = 0xff000000 | mix(16) | mix(8) | mix(0);
}

void Lcd::rect(int x, int y, int w, int h, Color c, int radius)
{
	const unsigned alpha = c >> 24;
	radius = std::min(radius, std::min(w, h) / 2);
	for (int j = 0; j < h; j++)
		for (int i = 0; i < w; i++) {
			const int dx = std::max({radius - i, i - (w - 1 - radius), 0}), dy = std::max({radius - j, j - (h - 1 - radius), 0});
			if (dx * dx + dy * dy <= radius * radius)
				blend(x + i, y + j, c, alpha);
		}
}

int Lcd::glyphs(int x, int y, int size, Color c, const std::string &s, bool bold, bool draw)
{
	if (size < 6 || FT_Set_Pixel_Sizes(face_, 0, size))
		return 0;
	const int from = x;
	FT_UInt before = 0;
	for (size_t i = 0; i < s.size();) {
		const uint32_t u = next(s, i);
		// control characters (DVB's emphasis marks too) take no room
		if (u < 0x20 || (u >= 0x80 && u < 0xa0))
			continue;
		const FT_UInt g = FT_Get_Char_Index(face_, u);
		FT_Vector k = {0, 0};
		if (before && g)
			FT_Get_Kerning(face_, before, g, FT_KERNING_DEFAULT, &k);
		before = g;
		x += k.x >> 6;
		if (FT_Load_Glyph(face_, g, FT_LOAD_DEFAULT | FT_LOAD_NO_BITMAP))
			continue;
		FT_GlyphSlot slot = face_->glyph;
		const int extra = bold ? std::max(1, size / 28) : 0;
		if (draw) {
			if (extra && slot->format == FT_GLYPH_FORMAT_OUTLINE)
				FT_Outline_Embolden(&slot->outline, extra << 6);
			if (!FT_Render_Glyph(slot, FT_RENDER_MODE_NORMAL)) {
				const FT_Bitmap &b = slot->bitmap;
				for (unsigned r = 0; r < b.rows; r++)
					for (unsigned q = 0; q < b.width; q++)
						blend(x + slot->bitmap_left + (int)q, y - slot->bitmap_top + (int)r, c, b.buffer[(int)r * b.pitch + (int)q]);
			}
		}
		x += (slot->advance.x >> 6) + extra;
	}
	return x - from;
}

int Lcd::text(int x, int y, int size, Color c, const std::string &s, bool bold)
{
	return glyphs(x, y, size, c, s, bold, true);
}

int Lcd::textWidth(int size, const std::string &s, bool bold)
{
	return glyphs(0, 0, size, 0, s, bold, false);
}

std::string Lcd::fit(int size, const std::string &s, int width, bool bold)
{
	if (textWidth(size, s, bold) <= width)
		return s;
	std::string best;
	for (size_t i = 0; i < s.size();) {
		next(s, i);
		std::string t = s.substr(0, i);
		while (!t.empty() && t.back() == ' ')
			t.pop_back();
		t += "…";
		if (textWidth(size, t, bold) > width)
			break;
		best = t;
	}
	return best;
}

std::vector<std::string> Lcd::wrap(int size, const std::string &s, int width, int lines, bool bold)
{
	std::vector<std::string> out;
	size_t from = 0;
	while (from < s.size() && (int)out.size() < lines) {
		if ((int)out.size() == lines - 1) {
			out.push_back(fit(size, s.substr(from), width, bold));
			break;
		}
		size_t end = std::string::npos;
		for (size_t sp = s.find(' ', from);; sp = s.find(' ', sp + 1)) {
			const size_t e = sp == std::string::npos ? s.size() : sp;
			if (textWidth(size, s.substr(from, e - from), bold) > width)
				break;
			end = e;
			if (sp == std::string::npos)
				break;
		}
		if (end == std::string::npos) { // a word wider than the line
			out.push_back(fit(size, s.substr(from), width, bold));
			break;
		}
		out.push_back(s.substr(from, end - from));
		from = end + 1;
	}
	return out;
}

void Lcd::image(const Image &im, int x, int y, int w, int h, bool right)
{
	if (im.width < 1 || im.height < 1 || w < 1 || h < 1)
		return;
	int dw = w, dh = (int)((int64_t)im.height * w / im.width);
	if (dh > h) {
		dh = h;
		dw = (int)((int64_t)im.width * h / im.height);
	}
	if (dw < 1 || dh < 1)
		return;
	if (right)
		x += w - dw;
	y += (h - dh) / 2;
	// the mean of the pixels a target pixel covers (one of them when enlarged)
	for (int j = 0; j < dh; j++) {
		const int y0 = (int)((int64_t)j * im.height / dh), y1 = std::max(y0 + 1, (int)((int64_t)(j + 1) * im.height / dh));
		for (int i = 0; i < dw; i++) {
			const int x0 = (int)((int64_t)i * im.width / dw), x1 = std::max(x0 + 1, (int)((int64_t)(i + 1) * im.width / dw));
			uint64_t a = 0, r = 0, g = 0, b = 0;
			for (int v = y0; v < y1; v++)
				for (int u = x0; u < x1; u++) {
					const uint32_t p = im.px[(size_t)v * im.width + u];
					const unsigned pa = p >> 24;
					a += pa;
					r += pa * (p >> 16 & 0xff);
					g += pa * (p >> 8 & 0xff);
					b += pa * (p & 0xff);
				}
			if (a)
				blend(x + i, y + j, (Color)(r / a << 16 | g / a << 8 | b / a), (unsigned)(a / ((uint64_t)(y1 - y0) * (x1 - x0))));
		}
	}
}

void Lcd::show()
{
	if (px_ == shown_)
		return;
	if (fb_) {
		writeFramebuffer();
		shown_ = px_;
		return;
	}
	// B, G, R, A in memory: 0xAARRGGBB on these little-endian boxes
	const ssize_t size = (ssize_t)(px_.size() * 4);
	if (::write(fd_, px_.data(), size) == size)
		shown_ = px_;
}

std::string Lcd::png() const
{
	png_image im;
	memset(&im, 0, sizeof im);
	im.version = PNG_IMAGE_VERSION;
	im.width = w_;
	im.height = h_;
	im.format = PNG_FORMAT_BGRA;
	png_alloc_size_t size = 0;
	if (shown_.empty() || !png_image_write_to_memory(&im, nullptr, &size, 0, shown_.data(), 0, nullptr))
		return "";
	std::string out(size, 0);
	if (!png_image_write_to_memory(&im, &out[0], &size, 0, shown_.data(), 0, nullptr))
		return "";
	out.resize(size);
	return out;
}

bool Lcd::loadPng(const std::string &file, Image &out)
{
	png_image im;
	memset(&im, 0, sizeof im);
	im.version = PNG_IMAGE_VERSION;
	if (!png_image_begin_read_from_file(&im, file.c_str()))
		return false;
	if (im.width > 4000 || im.height > 4000) {
		png_image_free(&im);
		return false;
	}
	im.format = PNG_FORMAT_BGRA;
	out.width = (int)im.width;
	out.height = (int)im.height;
	out.px.assign((size_t)im.width * im.height, 0);
	return png_image_finish_read(&im, nullptr, out.px.data(), 0, nullptr) != 0;
}

} // namespace lcd
} // namespace evo
