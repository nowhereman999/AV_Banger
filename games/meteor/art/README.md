# Meteor sprite artwork

Generated with the built-in image_gen tool, 7 December2026. Original generated
artwork released CC0. No external game artwork, ROM or font is included.
`ship-meteors.png` contains four transparent128x128 cells, ready for bank42.
The full generated source and packing script are retained in the local handoff.

Prompt: Create a production game sprite sheet, transparent RGBA background,
four equally sized square cells in one horizontal row. First cell: realistic
metallic space interceptor, orthographic top view, nose up, broad swept wings,
gunmetal/silver hull panels, dark blue cockpit, subtle cyan thrusters. Remaining
cells: three distinct realistic irregular cratered charcoal/brown rocky asteroids.
Natural lighting from upper left, crisp silhouettes at128x128, transparent padding,
no labels/background/outlines/cartoon style.

Packing: crop each cell, trim transparent padding, fit within116x116, center in
128x128, and append horizontally. Runtime renderer uses the original alpha.

## Impact effects

Built-in image_gen prompt: transparent3x3 atlas with six realistic asteroid-impact
stages, two empty cells, and a narrow vertical white-hot cyan projectile. Fixed
centers/scales and transparent margins; dimensional rocky debris, amber fire,
fading dark smoke/embers; no cartoon outlines, white smoke discs, labels or grids.
The selected source is retained in the handoff. Fixed418px cells scale to128px
without individual trimming, preserving animation centers. Five impact frames
plus an empty terminal frame fill4..9; projectile fills10. Generated artwork CC0.
