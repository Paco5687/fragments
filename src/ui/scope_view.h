// Draws an engine's ScopeData picture onto the TOUCH pad, or an effect's into its box.
#ifndef FRAGMENTS_UI_SCOPE_VIEW_H
#define FRAGMENTS_UI_SCOPE_VIEW_H

#include "audio/engine.h"
#include "gfx/draw.h"
#include "ui/widgets.h"

namespace fr {

// Heat map first, then the wave across the pad, then the points or path.
// Colours are kept dim enough for the notes, crosshair and readouts drawn on
// top of it to stay readable.  bright: a brighter heat map, for the small
// picture boxes of the effects pages, where nothing is drawn on top.
void draw_scope(Surface& s, const Rect& pad, const ScopeData& d, bool bright = false);
// The two layers separately, so that a caller can put something between them
// (the TOUCH pad redraws its grid lines and note names over the heat map).
void draw_scope_grid(Surface& s, const Rect& pad, const ScopeData& d, bool bright = false);
void draw_scope_marks(Surface& s, const Rect& pad, const ScopeData& d);

}  // namespace fr

#endif
