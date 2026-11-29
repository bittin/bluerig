#ifndef BLUERIG_DIFFVIEW_YDIFF_H
#define BLUERIG_DIFFVIEW_YDIFF_H

#include "internal.h"

/* The host owns the rectangle and the two source files. */
WDiff *dview_embedded_new (const char *left, const char *right, const char *left_label,
                           const char *right_label, const char *base, const char *result_label,
                           const char *left_name, const char *right_name);
void dview_embedded_free (WDiff *dview);
void dview_embedded_draw (WDiff *dview, const WRect *area, int top, int offset, gboolean focused);

gboolean dview_embedded_choose (WDiff *dview, int row, gboolean right, gboolean add);
int dview_embedded_conflict (WDiff *dview, int row, gboolean forward);

#endif
