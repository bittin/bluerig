/*
   The docks of the editor screen.

   Copyright (C) 2026
   Free Software Foundation, Inc.

   Written by:
   Ilia Maslakov <il.smind@gmail.com>, 2026

   This file is part of the Midnight Commander.

   The Midnight Commander is free software: you can redistribute it
   and/or modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation, either version 3 of the License,
   or (at your option) any later version.

   The Midnight Commander is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/** \file
 *  \brief Source: the docks of the editor screen
 *
 *  The windows of the plugins stand in docks: the column at the right, one window above the
 *  other, all the height of the screen; and the row at the bottom, under the windows of the
 *  files, where the windows are tabs and one of them is seen.  The windows of the files that were
 *  fullscreen fill the rest, and are fullscreen again when the docks are empty.
 */

#include <config.h>

#include "lib/global.h"

#include "lib/tty/tty.h"
#include "lib/skin.h"
#include "lib/strutil.h"
#include "lib/widget.h"

#include "editdock.h"

/*** global variables ****************************************************************************/

/*** file scope macro definitions ****************************************************************/

#define DOCK_RIGHT_MIN  16
#define DOCK_BOTTOM_MIN 4
// the room the windows of the files keep at least
#define DOCK_CENTER_COLS  20
#define DOCK_CENTER_LINES 6

/*** file scope type declarations ****************************************************************/

/* a window of the column at the right, and its share of the height */
typedef struct
{
    WEditWindow *win;
    int share;
} dock_entry_t;

/*** forward declarations (file scope functions) *************************************************/

/*** file scope variables ************************************************************************/

static GArray *right = NULL;  // dock_entry_t, from the top
// Shares of right-dock windows temporarily moved out by the user.
static GHashTable *floating_right = NULL;
static GPtrArray *bottom = NULL;  // WEditWindow, the tabs in their order
static WEditWindow *tab = NULL;   // the one of them seen
// the sizes of the docks, in percent of the screen; set: not taken from the window that comes
static int right_pct = 30;
static int bottom_pct = 25;
static gboolean right_set = FALSE;
static gboolean bottom_set = FALSE;
static gboolean arranging = FALSE;
// the tabs of the bottom, drawn over the title of the window in front; of no group
static WTabset *tabs = NULL;
static char **tabs_names = NULL;  // the titles they were made of
static dlg_colors_t tabs_colors;

/* --------------------------------------------------------------------------------------------- */
/*** file scope functions ************************************************************************/
/* --------------------------------------------------------------------------------------------- */

static int
dock_right_index (const WEditWindow *win)
{
    guint i;

    for (i = 0; right != NULL && i < right->len; i++)
        if (g_array_index (right, dock_entry_t, i).win == win)
            return (int) i;
    return -1;
}

/* --------------------------------------------------------------------------------------------- */

static int
dock_bottom_index (const WEditWindow *win)
{
    guint i;

    for (i = 0; bottom != NULL && i < bottom->len; i++)
        if (g_ptr_array_index (bottom, i) == win)
            return (int) i;
    return -1;
}

/* --------------------------------------------------------------------------------------------- */

static void
dock_place (WEditWindow *win, WRect *r)
{
    Widget *w = WIDGET (win);

    win->fullscreen = 0;
    win->dock_fill = 0;
    w->pos_flags = WPOS_KEEP_DEFAULT;
    if (!rects_are_equal (&w->rect, r))
        widget_set_size_rect (w, r);
}

/* --------------------------------------------------------------------------------------------- */

/* The title of a tab, a copy on one line */
static char *
dock_tab_title (const WEditWindow *win)
{
    char *title = win->klass->get_title != NULL ? win->klass->get_title (win) : g_strdup ("?");
    char *p;

    for (p = title; *p != '\0'; p++)
        if ((unsigned char) *p < ' ')
            *p = ' ';
    return title;
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
dock_titles_equal (char *const *a, char *const *b)
{
    for (; a != NULL && b != NULL && *a != NULL && *b != NULL; a++, b++)
        if (strcmp (*a, *b) != 0)
            return FALSE;
    return a != NULL && b != NULL && *a == NULL && *b == NULL;
}

/* The tabs in the title as those of git have them, "[ Program ] [ Debug console ]", from the
   column 2, a space between them */
#define DOCK_TAB_FIRST 2

static const int *
dock_tabs_colors (const Widget *w)
{
    (void) w;
    return tabs_colors;
}

/* Bottom-dock tabs drawn in the window title. */
static WTabset *
dock_tabs (const WEditWindow *win)
{
    const Widget *w = CONST_WIDGET (win);
    const int index = dock_bottom_index (win);
    const int end = w->rect.cols - 9;  // the icons of the window keep the end of the title
    char **titles;
    guint i;

    if (index < 0 || bottom->len < 2 || end <= DOCK_TAB_FIRST)
        return NULL;
    titles = g_new0 (char *, bottom->len + 1);
    for (i = 0; i < bottom->len; i++)
        titles[i] = dock_tab_title (g_ptr_array_index (bottom, i));
    if (tabs == NULL || !dock_titles_equal (tabs_names, titles))
    {
        if (tabs != NULL)
            widget_destroy (WIDGET (tabs));
        // titles are names of files and buffers: an "&" in one is no hotkey
        tabs = tabset_new_plain (0, 0, 1, (const char *const *) titles);
        tabset_set_transparent (tabs, TRUE);
        tabset_set_gap (tabs, 1);
        WIDGET (tabs)->get_colors = dock_tabs_colors;
        g_strfreev (tabs_names);
        tabs_names = titles;
    }
    else
        g_strfreev (titles);
    tabset_set_current (tabs, index);
    WIDGET (tabs)->rect.y = w->rect.y;
    WIDGET (tabs)->rect.x = w->rect.x + DOCK_TAB_FIRST;
    WIDGET (tabs)->rect.cols = end - DOCK_TAB_FIRST;
    return tabs;
}

/* --------------------------------------------------------------------------------------------- */

static WDialog *
dock_dialog (const WEditWindow *win)
{
    const WGroup *g = CONST_WIDGET (win)->owner;

    return g != NULL ? DIALOG (g) : NULL;
}

/* --------------------------------------------------------------------------------------------- */

static int
dock_right_cols (const WRect *area)
{
    return CLAMP (area->cols * right_pct / 100, DOCK_RIGHT_MIN,
                  MAX (DOCK_RIGHT_MIN, area->cols - DOCK_CENTER_COLS));
}

/* --------------------------------------------------------------------------------------------- */

/* The columns of the column at the right and the lines of the row at the bottom in the area @a,
   0 for one with no window */
static void
dock_sizes (const WRect *a, int *cols, int *lines)
{
    *cols = 0;
    *lines = 0;
    if (right != NULL && right->len != 0)
        *cols = dock_right_cols (a);
    if (bottom != NULL && bottom->len != 0)
        *lines = CLAMP (a->lines * bottom_pct / 100, DOCK_BOTTOM_MIN,
                        MAX (DOCK_BOTTOM_MIN, a->lines - DOCK_CENTER_LINES));
}

/* --------------------------------------------------------------------------------------------- */
/*** public functions ****************************************************************************/
/* --------------------------------------------------------------------------------------------- */

void
edit_dock_add (WEditWindow *win, edit_dock_side_t side, int size)
{
    WDialog *h = dock_dialog (win);
    WRect a;

    if (h == NULL || side == EDIT_DOCK_NONE)
        return;
    (void) edit_dock_remove (win);
    edit_window_area (h, &a);

    if (side == EDIT_DOCK_RIGHT)
    {
        dock_entry_t e = { win, 100 };

        if (right == NULL)
            right = g_array_new (FALSE, FALSE, sizeof (dock_entry_t));
        if (right->len == 0 && !right_set && size > 0 && a.cols > 0)
            right_pct = CLAMP (size * 100 / a.cols, 10, 70);
        // under the lowest one, with more of the height than it: 60 to 40
        if (right->len != 0)
            e.share = MAX (1, g_array_index (right, dock_entry_t, right->len - 1).share * 3 / 2);
        g_array_append_val (right, e);
    }
    else
    {
        if (bottom == NULL)
            bottom = g_ptr_array_new ();
        if (bottom->len == 0 && !bottom_set && size > 0 && a.lines > 0)
            bottom_pct = CLAMP (size * 100 / a.lines, 10, 70);
        g_ptr_array_add (bottom, win);
        tab = win;
    }
    edit_dock_arrange (h);
}

/* --------------------------------------------------------------------------------------------- */

gboolean
edit_dock_remove (WEditWindow *win)
{
    WDialog *h = dock_dialog (win);
    int i;

    if (floating_right != NULL)
        g_hash_table_remove (floating_right, win);
    i = dock_right_index (win);
    if (i >= 0)
        g_array_remove_index (right, (guint) i);
    else
    {
        i = dock_bottom_index (win);
        if (i < 0)
            return FALSE;
        g_ptr_array_remove_index (bottom, (guint) i);
        if (tab == win)
            tab = bottom->len != 0 ? g_ptr_array_index (bottom, MIN ((guint) i, bottom->len - 1))
                                   : NULL;
    }
    if (h != NULL)
        edit_dock_arrange (h);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

gboolean
edit_dock_replace_right (WEditWindow *old, WEditWindow *old_second, WEditWindow *first,
                         WEditWindow *second)
{
    WDialog *h = dock_dialog (old);
    int index = dock_right_index (old);
    const int other = old_second != NULL ? dock_right_index (old_second) : -1;
    dock_entry_t entry;

    if (h == NULL || index < 0 || dock_dialog (first) != h
        || (old_second != NULL && (other < 0 || other == index))
        || (second != NULL && dock_dialog (second) != h))
        return FALSE;
    entry = g_array_index (right, dock_entry_t, index);
    if (old_second != NULL)
    {
        entry.share += g_array_index (right, dock_entry_t, other).share;
        g_array_remove_index (right, (guint) other);
        if (other < index)
            index--;
    }
    entry.win = first;
    if (floating_right != NULL)
    {
        g_hash_table_remove (floating_right, first);
        if (second != NULL)
            g_hash_table_remove (floating_right, second);
    }
    if (second != NULL)
    {
        dock_entry_t next = { second, MAX (1, entry.share / 2) };

        entry.share = MAX (1, entry.share - next.share);
        g_array_insert_val (right, (guint) index + 1, next);
    }
    g_array_index (right, dock_entry_t, index) = entry;
    edit_dock_arrange (h);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

gboolean
edit_dock_insert_right_after (WEditWindow *anchor, WEditWindow *win)
{
    WDialog *h = dock_dialog (anchor);
    const int index = dock_right_index (anchor);
    dock_entry_t entry;

    if (h == NULL || index < 0 || dock_dialog (win) != h || edit_dock_side (win) != EDIT_DOCK_NONE)
        return FALSE;
    if (floating_right != NULL)
        g_hash_table_remove (floating_right, win);
    entry.win = win;
    entry.share = g_array_index (right, dock_entry_t, index).share;
    g_array_insert_val (right, (guint) index + 1, entry);
    edit_dock_arrange (h);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

edit_dock_side_t
edit_dock_side (const WEditWindow *win)
{
    if (dock_right_index (win) >= 0)
        return EDIT_DOCK_RIGHT;
    if (dock_bottom_index (win) >= 0)
        return EDIT_DOCK_BOTTOM;
    return EDIT_DOCK_NONE;
}

/* --------------------------------------------------------------------------------------------- */

void
edit_dock_free_area (const WDialog *h, WRect *r)
{
    int cols, lines;

    edit_window_area (h, r);
    dock_sizes (r, &cols, &lines);
    r->cols -= cols;
    r->lines -= lines;
}

/* --------------------------------------------------------------------------------------------- */

void
edit_dock_arrange (WDialog *h)
{
    WRect a, r, c;
    int cols, lines;
    guint i;
    GList *l;

    if (h == NULL || arranging)
        return;
    arranging = TRUE;
    edit_window_area (h, &a);
    dock_sizes (&a, &cols, &lines);

    // the column at the right: the height by the shares
    if (cols != 0)
    {
        int total = 0, y = a.y;

        for (i = 0; i < right->len; i++)
            total += g_array_index (right, dock_entry_t, i).share;
        for (i = 0; i < right->len; i++)
        {
            WEditWindow *win = g_array_index (right, dock_entry_t, i).win;
            const int left = a.y + a.lines - y;

            r.x = a.x + a.cols - cols;
            r.cols = cols;
            r.y = y;
            r.lines = i + 1 == right->len
                ? left
                : MAX (win->klass->min_lines,
                       a.lines * g_array_index (right, dock_entry_t, i).share / MAX (total, 1));
            r.lines = MAX (1, MIN (r.lines, left - (int) (right->len - i - 1)));
            dock_place (win, &r);
            if (!widget_get_state (WIDGET (win), WST_VISIBLE))
                widget_show (WIDGET (win));
            y += r.lines;
        }
    }

    // the row at the bottom: one tab seen
    if (lines != 0)
    {
        r.x = a.x;
        r.cols = a.cols - cols;
        r.y = a.y + a.lines - lines;
        r.lines = lines;
        if (tab == NULL || dock_bottom_index (tab) < 0)
            tab = g_ptr_array_index (bottom, bottom->len - 1);
        for (i = 0; i < bottom->len; i++)
        {
            WEditWindow *win = g_ptr_array_index (bottom, i);

            dock_place (win, &r);
            if (win == tab)
                widget_show (WIDGET (win));
            else if (widget_get_state (WIDGET (win), WST_VISIBLE))
                widget_hide (WIDGET (win));
        }
    }

    // the windows of the files that were fullscreen: the rest of the screen
    c = a;
    c.cols -= cols;
    c.lines -= lines;
    for (l = GROUP (h)->widgets; l != NULL; l = g_list_next (l))
    {
        Widget *wl = WIDGET (l->data);
        WEditWindow *ow;

        if (!edit_window_is_window (wl) || edit_dock_side (EDIT_WINDOW (wl)) != EDIT_DOCK_NONE)
            continue;
        ow = EDIT_WINDOW (wl);
        if (cols == 0 && lines == 0)
        {
            if (ow->dock_fill != 0)
            {
                ow->dock_fill = 0;
                ow->fullscreen = 1;
                wl->pos_flags = WPOS_KEEP_ALL;
                widget_set_size_rect (wl, &a);
            }
        }
        else if (ow->fullscreen != 0 || ow->dock_fill != 0)
        {
            ow->fullscreen = 0;
            ow->dock_fill = 1;
            wl->pos_flags = WPOS_KEEP_DEFAULT;
            if (!rects_are_equal (&wl->rect, &c))
                widget_set_size_rect (wl, &c);
        }
    }

    arranging = FALSE;
    widget_draw (WIDGET (h));
}

/* --------------------------------------------------------------------------------------------- */

void
edit_dock_tab_select (WEditWindow *win)
{
    WDialog *h = dock_dialog (win);

    if (h == NULL || dock_bottom_index (win) < 0)
        return;
    tab = win;
    /* the focus on the new tab before the one in front hides: a window hidden with the focus
       gives it to the next one, a window of a file it raises over the others */
    if (!widget_get_state (WIDGET (win), WST_VISIBLE))
        widget_show (WIDGET (win));
    widget_select (WIDGET (win));
    edit_dock_arrange (h);
}

/* --------------------------------------------------------------------------------------------- */

void
edit_dock_tab_step (WDialog *h, int step)
{
    int i;

    (void) h;
    if (bottom == NULL || bottom->len == 0)
        return;
    i = tab != NULL ? dock_bottom_index (tab) : 0;
    i = (i + step + (int) bottom->len) % (int) bottom->len;
    edit_dock_tab_select (g_ptr_array_index (bottom, i));
}

/* --------------------------------------------------------------------------------------------- */

gboolean
edit_dock_tab_click (WEditWindow *win, int x)
{
    WTabset *t = dock_tabs (win);
    int i;

    if (t == NULL)
        return FALSE;
    i = tabset_tab_at (t, x - DOCK_TAB_FIRST);
    // the arrows of tabs that do not fit: the tab beside
    if (i == TABSET_ARROW_LEFT || i == TABSET_ARROW_RIGHT)
        edit_dock_tab_step (dock_dialog (win), i == TABSET_ARROW_LEFT ? -1 : 1);
    else if (i >= 0 && g_ptr_array_index (bottom, i) != win)
        edit_dock_tab_select (g_ptr_array_index (bottom, i));
    // the rest of the title of a tab is no handle to move it by
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

void
edit_dock_draw_tabs (const WEditWindow *win, int color)
{
    const Widget *w = CONST_WIDGET (win);
    WTabset *t = dock_tabs (win);
    int i;

    if (t == NULL)
        return;
    tty_setcolor (color);
    tty_draw_hline (
        w->rect.y, w->rect.x + 1,
        mc_tty_frm[widget_get_state (w, WST_FOCUSED) ? MC_TTY_FRM_DHORIZ : MC_TTY_FRM_HORIZ],
        WIDGET (t)->rect.cols + 1);
    // the tab in front marked, as the tab of git is
    for (i = 0; i < DLG_COLOR_COUNT; i++)
        tabs_colors[i] = color;
    tabs_colors[DLG_COLOR_SELECTED_NORMAL] = EDITOR_MARKED_COLOR;
    tabs_colors[DLG_COLOR_SELECTED_FOCUS] = EDITOR_MARKED_COLOR;
    send_message (WIDGET (t), NULL, MSG_DRAW, 0, NULL);
}

/* --------------------------------------------------------------------------------------------- */

void
edit_dock_dragged (WEditWindow *win, gboolean moved)
{
    WDialog *h = dock_dialog (win);
    const Widget *w = CONST_WIDGET (win);
    WRect a;
    int i, cols, lines;

    if (h == NULL)
        return;
    edit_window_area (h, &a);
    i = dock_right_index (win);
    if (moved)
    {
        const gpointer saved_share =
            floating_right != NULL ? g_hash_table_lookup (floating_right, win) : NULL;
        const int share =
            i >= 0 ? g_array_index (right, dock_entry_t, i).share : GPOINTER_TO_INT (saved_share);

        dock_sizes (&a, &cols, &lines);
        if (share > 0 && cols == 0)
            cols = dock_right_cols (&a);
        if (share > 0 && w->rect.x + w->rect.cols / 2 >= a.x + a.cols - cols
            && w->rect.x < a.x + a.cols)
        {
            const dock_entry_t entry = { win, share };
            const int drop_y = w->rect.y + (i < 0 ? w->rect.lines / 2 : 0);
            guint to;

            if (i >= 0)
                g_array_remove_index (right, (guint) i);
            else
                g_hash_table_remove (floating_right, win);
            for (to = 0; to < right->len; to++)
            {
                const Widget *peer = CONST_WIDGET (g_array_index (right, dock_entry_t, to).win);

                if (drop_y < peer->rect.y + peer->rect.lines / 2)
                    break;
            }
            g_array_insert_val (right, to, entry);
            edit_dock_arrange (h);
        }
        else if (dock_bottom_index (win) >= 0
                 && w->rect.y + w->rect.lines / 2 >= a.y + a.lines - lines
                 && w->rect.y < a.y + a.lines && w->rect.x < a.x + a.cols - cols)
            edit_dock_arrange (h);
        else if (edit_dock_side (win) != EDIT_DOCK_NONE)
        {
            (void) edit_dock_remove (win);
            if (i >= 0)
            {
                if (floating_right == NULL)
                    floating_right = g_hash_table_new (g_direct_hash, g_direct_equal);
                g_hash_table_insert (floating_right, win, GINT_TO_POINTER (share));
            }
        }
        return;
    }
    if (i >= 0)
    {
        guint k;

        if (w->rect.cols != win->drag_rect.cols)
        {
            right_pct = CLAMP (w->rect.cols * 100 / MAX (a.cols, 1), 10, 70);
            right_set = TRUE;
        }
        // the heights as they are now are the shares
        for (k = 0; k < right->len; k++)
        {
            dock_entry_t *e = &g_array_index (right, dock_entry_t, k);

            e->share = MAX (1, CONST_WIDGET (e->win)->rect.lines);
        }
    }
    else if (dock_bottom_index (win) >= 0)
    {
        bottom_pct = CLAMP (w->rect.lines * 100 / MAX (a.lines, 1), 10, 70);
        bottom_set = TRUE;
    }
    if (edit_dock_side (win) != EDIT_DOCK_NONE)
        edit_dock_arrange (h);
}

/* --------------------------------------------------------------------------------------------- */

GPtrArray *
edit_dock_windows (edit_dock_side_t side)
{
    GPtrArray *list = g_ptr_array_new ();
    guint i;

    if (side == EDIT_DOCK_RIGHT)
        for (i = 0; right != NULL && i < right->len; i++)
            g_ptr_array_add (list, g_array_index (right, dock_entry_t, i).win);
    else if (side == EDIT_DOCK_BOTTOM)
        for (i = 0; bottom != NULL && i < bottom->len; i++)
            g_ptr_array_add (list, g_ptr_array_index (bottom, i));
    return list;
}

/* --------------------------------------------------------------------------------------------- */

WEditWindow *
edit_dock_tab (void)
{
    return tab;
}

/* --------------------------------------------------------------------------------------------- */

void
edit_dock_get_sizes (int *right_size, int *bottom_size)
{
    *right_size = right_pct;
    *bottom_size = bottom_pct;
}

/* --------------------------------------------------------------------------------------------- */

void
edit_dock_set_sizes (int right_size, int bottom_size)
{
    if (right_size > 0)
    {
        right_pct = CLAMP (right_size, 10, 70);
        right_set = TRUE;
    }
    if (bottom_size > 0)
    {
        bottom_pct = CLAMP (bottom_size, 10, 70);
        bottom_set = TRUE;
    }
}

/* --------------------------------------------------------------------------------------------- */

int
edit_dock_share (const WEditWindow *win)
{
    const int i = dock_right_index (win);

    return i >= 0 ? g_array_index (right, dock_entry_t, i).share : 0;
}

/* --------------------------------------------------------------------------------------------- */

void
edit_dock_set_share (WEditWindow *win, int share)
{
    const int i = dock_right_index (win);

    if (i >= 0 && share > 0)
        g_array_index (right, dock_entry_t, i).share = share;
}

/* --------------------------------------------------------------------------------------------- */

void
edit_dock_order (edit_dock_side_t side, const GPtrArray *order)
{
    guint i, to = 0;

    for (i = 0; order != NULL && i < order->len; i++)
    {
        WEditWindow *win = g_ptr_array_index (order, i);
        int at;

        if (side == EDIT_DOCK_RIGHT && (at = dock_right_index (win)) >= 0)
        {
            const dock_entry_t e = g_array_index (right, dock_entry_t, at);

            g_array_remove_index (right, (guint) at);
            g_array_insert_val (right, to++, e);
        }
        else if (side == EDIT_DOCK_BOTTOM && (at = dock_bottom_index (win)) >= 0)
        {
            g_ptr_array_remove_index (bottom, (guint) at);
            g_ptr_array_insert (bottom, (gint) to++, win);
        }
    }
}

/* --------------------------------------------------------------------------------------------- */
