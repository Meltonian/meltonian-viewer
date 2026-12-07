Meltonian Viewer branding
=========================
overlay\   is copied over the Firestorm source by build.bat before every build
           (theme, icons, installer icons). Same folder layout as phoenix-firestorm.

  Theme:   overlay\indra\newview\skins\firestorm\themes\meltonian_water\
           colors.xml  - the palette (ocean blue emphasis, seafoam links,
                         deep-sea slate greys)
           textures\   - Firestorm's orange widgets recoloured to water blues
  Icons:   overlay\indra\newview\icons\private-os\  (program + taskbar icon)
           overlay\indra\newview\installers\windows\ (installer icon)

To use your own logo: replace the firestorm_*.png / firestorm_icon.ico files
(keep the names and sizes), or replace meltonian_logo_1024.png and ask Claude
to regenerate them. tools\ holds the scripts that made the placeholder art.
