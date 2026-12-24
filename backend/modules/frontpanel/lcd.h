// The colour display of the Vu+ 4K boxes (Solo, Duo, Ultimo, Uno SE):
// frames of 32-bit BGRA written whole to /dev/dbox/lcd0 (or oled0), its size
// in /proc/stb/lcd, as graphlcd's vuplus4k driver does. A small canvas with
// text (FreeType) and PNG images on top of it.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct FT_LibraryRec_;
struct FT_FaceRec_;

namespace evo {
namespace lcd {

using Color = uint32_t; // 0xAARRGGBB

struct Image {
	int width = 0, height = 0;
	std::vector<uint32_t> px; // 0xAARRGGBB, not premultiplied
};

class Lcd {
public:
	~Lcd();
	/** false without a colour display (or without a font for it) */
	bool open(const std::string &device);
	int width() const { return w_; }
	int height() const { return h_; }

	void clear(Color c);
	void rect(int x, int y, int w, int h, Color c, int radius = 0);
	/** one line, its baseline at y; returns its width */
	int text(int x, int y, int size, Color c, const std::string &utf8, bool bold = false);
	int textWidth(int size, const std::string &utf8, bool bold = false);
	/** cut to `width` with "…" */
	std::string fit(int size, const std::string &utf8, int width, bool bold = false);
	/** broken into at most `lines` lines, the last one cut */
	std::vector<std::string> wrap(int size, const std::string &utf8, int width, int lines, bool bold = false);
	/** scaled into the box, keeping its shape; `right`: at its right edge */
	void image(const Image &i, int x, int y, int w, int h, bool right = false);

	/** writes the canvas when it differs from what is shown */
	void show();
	/** what is shown, as a PNG */
	std::string png() const;

	static bool loadPng(const std::string &file, Image &out);

private:
	int glyphs(int x, int y, int size, Color c, const std::string &s, bool bold, bool draw);
	void blend(int x, int y, Color c, unsigned alpha);

	int fd_ = -1, w_ = 0, h_ = 0;
	std::vector<uint32_t> px_, shown_;
	FT_LibraryRec_ *ft_ = nullptr;
	FT_FaceRec_ *face_ = nullptr;
};

} // namespace lcd
} // namespace evo
