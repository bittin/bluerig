#ifndef BLUERIG_DIFFVIEW_YDIFF_H
#define BLUERIG_DIFFVIEW_YDIFF_H

#include "internal.h"
#include "diffviewer-limits.h"  // DIFFVIEWER_NUMBERS

/* The host owns the rectangle and the two source files. */
WDiff *dview_embedded_new (const char *left, const char *right, const char *left_label,
                           const char *right_label, const char *base, const char *result_label,
                           const char *left_name, const char *right_name);
void dview_embedded_free (WDiff *dview);
void dview_embedded_draw (WDiff *dview, const WRect *area, int top, int offset, gboolean focused);

gboolean dview_embedded_choose (WDiff *dview, int row, gboolean right, gboolean add);
int dview_embedded_conflict (WDiff *dview, int row, gboolean forward);
gboolean dview_embedded_mark (WDiff *dview, int side, int from, int from_col, int to, int to_col);
char *dview_embedded_marked_text (const WDiff *dview);
int dview_embedded_width (const WDiff *dview, int side, int row);
/* The cells of the screen the columns [@from, @to) of the row @row of the side @side take */
int dview_embedded_cells (const WDiff *dview, int side, int row, int from, int to);
/* The column of that row drawn @cell cells after the column @from */
int dview_embedded_column_at (const WDiff *dview, int side, int row, int from, int cell);
/* The cells before the text of a side: the numbers of the lines, the symbols, a space */
int dview_embedded_gutter (const WDiff *dview);
/* The text of the side @to with the change on the row @row taken from the other side, and the row
   where that change starts; NULL when the row is no change */
GString *dview_embedded_take (const WDiff *dview, int row, int to, int *start);

#endif
