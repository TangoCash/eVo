// Matching programme titles to TMDB / TheTVDB entries: titles normalised
// for comparison and search, season/episode from a subtitle.
#pragma once
#include <string>

namespace evo {
namespace meta {

/** for the search: "(HD)", " HD", "(2019)" (→ year), "Folge 12",
 *  "[Wdh.]" and the like taken off */
std::string searchTitle(const std::string &title, int *year = nullptr);

/** for comparing: lower case, letters and digits only (umlauts kept),
 *  "&" as "und", articles at the start dropped */
std::string compareKey(const std::string &title);

/** "S03E05", "Staffel 3, Folge 5", "Staffel 3 Episode 5", "3x05"; only
 *  "Folge 5" / "Episode 5" / "(5)" gives the episode (season 0 = unknown) */
bool seasonEpisode(const std::string &text, int &season, int &episode);

} // namespace meta
} // namespace evo
