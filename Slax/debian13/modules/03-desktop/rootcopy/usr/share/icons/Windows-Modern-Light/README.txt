Windows Modern Light for Slax

Based on Windows Modern Cursors v2.0.0 by Nurudin Imsirovic:
https://github.com/NurudinImsirovic/windows-cursors-modern
Source release: windows-modern-cursors-v2.7z, x1 white variant.
License: MIT; see LICENSE.txt.

The CUR/ANI files were converted to Xcursor using win2xcur, preserving the
original 32x32 canvases, frame order and animation timing. The blue
rings in wait and progress use the original SVG frames from svg-files.7z,
rendered at 256x256 with librsvg and downsampled to 32x32 with bilinear
filtering on premultiplied pixels to soften their edges. The progress arrow
uses the original converted pixels. Xcursor stores premultiplied ARGB.

Every second animation frame shifts its image and hotspot one pixel to the
right within the transparent canvas. The matching offsets preserve the
position relative to the pointer and let stock vmwgfx hardware cursors update
when the driver reuses the cursor buffer.

The checked-in binaries are the build inputs. No download or conversion is
needed when building Slax. 03-desktop/copy creates the toolkit and X11 aliases
listed in 03-desktop/cursor-aliases, avoiding duplicate bitmap files.
