#include "match.h"

#include <cctype>
#include <regex>

namespace evo {
namespace meta {

namespace {

std::string trim(const std::string &s)
{
	size_t a = s.find_first_not_of(" \t-:,."), b = s.find_last_not_of(" \t-:,.");
	return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

} // namespace

std::string searchTitle(const std::string &title, int *year)
{
	std::string t = title;
	std::smatch m;
	static const std::regex yearRe(R"(\s*\((19|20)(\d\d)\)\s*)");
	if (std::regex_search(t, m, yearRe)) {
		if (year)
			*year = std::stoi(m[1].str() + m[2].str());
		t = m.prefix().str() + " " + m.suffix().str();
	}
	static const std::regex junk(R"(\s*(\((HD|UHD|4K|OmU|OV|Wdh\.?|Wiederholung)\)|\[[^\]]*\]|\bHD\b$|\bUHD\b$))", std::regex::icase);
	t = std::regex_replace(t, junk, "");
	static const std::regex folge(R"(\s*[-,:]?\s*(Folge|Episode|Teil)\s+\d+.*$)", std::regex::icase);
	t = std::regex_replace(t, folge, "");
	return trim(t);
}

std::string compareKey(const std::string &title)
{
	std::string o;
	for (size_t i = 0; i < title.size(); i++) {
		unsigned char c = (unsigned char)title[i];
		if (c >= 0x80) {
			o += (char)c; // UTF-8 (umlauts) as they are
			continue;
		}
		if (c == '&') {
			o += "und";
			continue;
		}
		if (isalnum(c))
			o += (char)tolower(c);
	}
	for (const char *a : {"der", "die", "das", "the"}) {
		std::string p = a;
		// only when the title starts with the article as a word
		std::string lowerTitle;
		for (char c : title)
			lowerTitle += (char)tolower((unsigned char)c);
		if (lowerTitle.rfind(p + " ", 0) == 0 && o.rfind(p, 0) == 0 && o.size() > p.size())
			return o.substr(p.size());
	}
	return o;
}

bool seasonEpisode(const std::string &text, int &season, int &episode)
{
	std::smatch m;
	static const std::regex sxe(R"(\bS(\d{1,2})\s*E(\d{1,3})\b)", std::regex::icase);
	static const std::regex staffel(R"(Staffel\s+(\d{1,2})\s*[,/]?\s*(Folge|Episode|Ep\.?)\s+(\d{1,3}))", std::regex::icase);
	static const std::regex nxm(R"(\b(\d{1,2})x(\d{2,3})\b)");
	static const std::regex folge(R"((Folge|Episode)\s+(\d{1,4}))", std::regex::icase);
	static const std::regex paren(R"(^\s*\((\d{1,4})\)|\((\d{1,4})\)\s*$)");
	if (std::regex_search(text, m, sxe)) {
		season = std::stoi(m[1]);
		episode = std::stoi(m[2]);
		return true;
	}
	if (std::regex_search(text, m, staffel)) {
		season = std::stoi(m[1]);
		episode = std::stoi(m[3]);
		return true;
	}
	if (std::regex_search(text, m, nxm)) {
		season = std::stoi(m[1]);
		episode = std::stoi(m[2]);
		return true;
	}
	if (std::regex_search(text, m, folge)) {
		season = 0;
		episode = std::stoi(m[2]);
		return true;
	}
	if (std::regex_search(text, m, paren)) {
		season = 0;
		episode = std::stoi(m[1].matched ? m[1].str() : m[2].str());
		return true;
	}
	return false;
}

} // namespace meta
} // namespace evo
