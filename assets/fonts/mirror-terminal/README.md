# AVB Terminal Raster source

The unmodified IBM Plex Mono Medium font is bundled under SIL OFL1.1.
Copyright2017 IBM Corp.; Reserved Font Name: Plex. See OFL.txt.
Source: https://github.com/google/fonts/tree/main/ofl/ibmplexmono
Downloaded4 December2026. TTF SHA256: a9b4c49bb299e05b5f6c481e7fb5e78943d2793249a0c8874ab574a2d1ea6755

`tools/generate_terminal_font.py` uses Pillow/FreeType to render40px glyphs into
32x48 cells (baseline38, left4), quantizes coverage to4 bits, and generates
`avbvideo/terminal_font.h`. The derived bitmap is named AVB Terminal Raster.
Only the generated atlas is compiled into the renderer; Pillow and the TTF are
not runtime dependencies. Keep the OFL copyright/license with redistributed
renderer binaries (install under /usr/local/share/avbvideo/licenses/).
The generator is GPL-2.0-or-later; the font and derived atlas remain OFL-1.1.
