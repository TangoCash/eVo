# Film and series info: the metadata module

- Posters, backdrops, ratings, cast and episode data from TMDB (films and
  series) and TheTVDB (series), for programmes, recordings and media
  files.
- Titles are cleaned up ("(HD)", "Folge 12", years), season and episode
  read from the subtitle; an uncertain match is marked, a match picked by
  the user is kept.
- INFO three times in live TV shows it for the programme on air; the
  guide and the recordings show it in their details.
- API keys (and TheTVDB's PIN) are stored as secrets; neutrino's TMDB key
  is taken over.
- Answers and images are cached for 7 to 90 days, where the
  [storage](storage.md) module keeps them. Once a day expired answers and
  images no longer used are deleted.
- Every place that shows the data names its source.
