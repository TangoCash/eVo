# Storage: the storage module

- One directory for the TV guide, the channel logos and the film and series
  information: the box's flash or a directory on a hard disk or USB stick,
  e.g. `/media/sda1/evo` with `epg/`, `logos/` and `metadata/` in it.
- Another directory takes the data along; when that fails (medium full or
  not writable), everything stays where it was.
- A medium missing at start: the flash meanwhile.
- Settings → System → Speicherort, on the TV and in the web interface, with
  what each part takes up.
