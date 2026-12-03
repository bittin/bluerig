/*
   The git plugin: the window Git, its windows, its lists, the diff, the keys and the mouse.

   Copyright (C) 2026
   Ilia Maslakov <il.smind@gmail.com>

   Written by:
   Ilia Maslakov <il.smind@gmail.com>, 2026

   This file is part of bluerig.

   bluerig is free software: you can redistribute it
   and/or modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation, either version 3 of the License,
   or (at your option) any later version.

   bluerig is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/** \file git-window.c
 *  \brief Source: the window Git of the git plugin
 */

#include <config.h>

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <glib/gstdio.h>
#include <time.h>

#include "lib/global.h"
#include "lib/event.h"
#include "lib/skin.h"
#include "lib/strutil.h"
#include "lib/tty/key.h"
#include "lib/tty/tty.h"

#include "src/editor/edit-impl.h"
#include "src/editor/editdock.h"  // edit_dock_free_area()
#include "src/editor/editwidget.h"
#include "src/editor/editwindow.h"

#include "src/plugins/diffviewer/diffviewer-limits.h"

#include "git-private.h"

/*** global variables ****************************************************************************/

/*** file scope macro definitions ****************************************************************/

/* the tabs in the title of the window of the list, from its column 2, a space between them */
#define GIT_DIFF_MAX     20000
#define GIT_DIFF_CONTEXT 3  // the lines over a change n or p goes to

/*** file scope type declarations ****************************************************************/

/*** forward declarations (file scope functions) *************************************************/

static GBytes *git_comparison_blob (git_t *git, const char *revision, const char *path,
                                    gboolean filters);
static GBytes *git_comparison_disk (git_t *git, const char *path);
static void git_editors_reload (git_t *git, const char *full_path);
static gboolean git_diff_set_aside (git_window_t *win);

/*** file scope variables ************************************************************************/

/*** file scope functions ************************************************************************/
/* --------------------------------------------------------------------------------------------- */
/* The window */
/* --------------------------------------------------------------------------------------------- */

static gboolean
git_history_expanded (const git_window_t *win)
{
    return win->project_dock != 0 && win->tab == GIT_TAB_LOG && win->git->files != NULL
        && win->git->commits != NULL;
}

/* Files occupy the rows immediately after the expanded commit. A negative
   result identifies a file row. */
static int
git_history_commit_index (const git_window_t *win, int row)
{
    const int expanded = win->cursor[GIT_LIST_COMMITS].selected;
    const int files = (int) win->git->files->len;

    if (row <= expanded)
        return row;
    return row > expanded + files ? row - files : -1;
}

/* --------------------------------------------------------------------------------------------- */

static int
git_list_len (const git_window_t *win, int list)
{
    const git_t *git = win->git;

    switch (list)
    {
    case GIT_LIST_UNSTAGED:
        return (int) git->unstaged->len;
    case GIT_LIST_STAGED:
        return (int) git->staged->len;
    case GIT_LIST_COMMITS:
        return git->commits != NULL ? (int) git->commits->len : 0;
    case GIT_LIST_GRAPH:
        // its rows: those of the commits, and those between that join lines
        return git->graph_rows != NULL ? (int) git->graph_rows->len : 0;
    case GIT_LIST_FILES:
        if (git_history_expanded (win))
            return (int) (git->commits->len + git->files->len);
        // the message of the commit first, then its files
        return git->files != NULL ? (int) git->files->len + 1 : 0;
    default:
        return 0;
    }
}

/* --------------------------------------------------------------------------------------------- */

/* The change the cursor of a list of changes is on, NULL when none */
static git_change_t *
git_list_change (const git_window_t *win, int list)
{
    const git_cursor_t *c = &win->cursor[list];
    const GPtrArray *a = list == GIT_LIST_UNSTAGED ? win->git->unstaged
        : list == GIT_LIST_STAGED                  ? win->git->staged
        : list == GIT_LIST_FILES                   ? win->git->files
                                                   : NULL;
    const int index = list == GIT_LIST_FILES ? c->selected - 1
            - (git_history_expanded (win) ? win->cursor[GIT_LIST_COMMITS].selected : 0)
                                             : c->selected;

    if (a == NULL || index < 0 || index >= (int) a->len)
        return NULL;
    return g_ptr_array_index (a, index);
}

/* --------------------------------------------------------------------------------------------- */

static void
git_change_label (GString *s, const git_change_t *c)
{
    g_string_append_c (s, c->code);
    g_string_append_c (s, ' ');
    if (c->orig != NULL)
    {
        g_string_append (s, c->orig);
        g_string_append (s, " -> ");
    }
    g_string_append (s, c->path);
}

/* --------------------------------------------------------------------------------------------- */

static void
git_commit_label (GString *s, const git_commit_t *c)
{
    char date[16] = "";
    const time_t t = (time_t) c->time;
    struct tm tm;

    if (localtime_r (&t, &tm) != NULL)
        (void) strftime (date, sizeof (date), "%Y-%m-%d", &tm);
    g_string_append_printf (s, "%.7s %s ", c->sha, date);
    g_string_append (s, str_fit_to_term (c->author, 12, J_LEFT));
    g_string_append_c (s, ' ');
    if (*c->refs != '\0')
        g_string_append_printf (s, "(%s) ", c->refs);
    g_string_append (s, c->subject);
}

/* --------------------------------------------------------------------------------------------- */

static void
git_list_label (const git_window_t *win, int list, int index, GString *s)
{
    const git_t *git = win->git;

    switch (list)
    {
    case GIT_LIST_UNSTAGED:
        git_change_label (s, g_ptr_array_index (git->unstaged, index));
        break;
    case GIT_LIST_STAGED:
        git_change_label (s, g_ptr_array_index (git->staged, index));
        break;
    case GIT_LIST_COMMITS:
        if (win->project_dock != 0)
        {
            const git_commit_t *commit = g_ptr_array_index (git->commits, index);

            g_string_append_printf (s, "\xe2\x96\xb8 %.7s %s", commit->sha, commit->subject);
        }
        else
            git_commit_label (s, g_ptr_array_index (git->commits, index));
        break;
    case GIT_LIST_GRAPH:
    {
        const int commit = git_graph_commit_of_row (git, index);

        if (commit >= 0)
            git_commit_label (s, g_ptr_array_index (git->graph_commits, commit));
    }
    break;
    case GIT_LIST_FILES:
        if (git_history_expanded (win))
        {
            int row = git_history_commit_index (win, index);

            if (row >= 0)
            {
                const git_commit_t *commit = g_ptr_array_index (git->commits, row);

                g_string_append_printf (s, "%s %.7s %s",
                                        commit == git->commit ? "\xe2\x96\xbc" : "\xe2\x96\xb8",
                                        commit->sha, commit->subject);
            }
            else
            {
                g_string_append (s, "  ");
                git_change_label (
                    s,
                    g_ptr_array_index (git->files,
                                       index - win->cursor[GIT_LIST_COMMITS].selected - 1));
            }
        }
        else if (index == 0)
            g_string_append_printf (s, _ ("Commit %.7s: %s"), git->commit->sha,
                                    git->commit->subject);
        else
            git_change_label (s, g_ptr_array_index (git->files, index - 1));
        break;
    default:
        break;
    }
}

/* --------------------------------------------------------------------------------------------- */

/* The lists the window shows now, and the one the keys go to */
static int
git_list_of_tab (const git_window_t *win)
{
    if (win->tab != GIT_TAB_STATUS)
        return win->git->files != NULL  ? GIT_LIST_FILES
            : win->tab == GIT_TAB_GRAPH ? GIT_LIST_GRAPH
                                        : GIT_LIST_COMMITS;
    return win->list == GIT_LIST_STAGED ? GIT_LIST_STAGED : GIT_LIST_UNSTAGED;
}

/* --------------------------------------------------------------------------------------------- */

static void
git_cursor_clamp (git_window_t *win, int list)
{
    git_cursor_t *c = &win->cursor[list];
    const int len = git_list_len (win, list);

    c->selected = CLAMP (c->selected, 0, MAX (len - 1, 0));
    c->top = CLAMP (c->top, 0, c->selected);
}

/* --------------------------------------------------------------------------------------------- */
/* The rows inside a window of the group */
static int
git_pane_rows (const git_window_t *win, int role)
{
    const git_pane_t *p = win->pane[role];

    return p != NULL ? MAX (1, CONST_WIDGET (p)->rect.lines - 2) : 1;
}

/* --------------------------------------------------------------------------------------------- */

/* The editor permits dragging a window partly outside its working area. */
static WRect
git_diff_visible_area (const Widget *w)
{
    WRect screen, area = w->rect;

    edit_window_area (DIALOG (w->owner), &screen);
    area.y = MAX (area.y, screen.y);
    area.x = MAX (area.x, screen.x);
    area.lines = MIN (w->rect.y + w->rect.lines, screen.y + screen.lines) - area.y;
    area.cols = MIN (w->rect.x + w->rect.cols, screen.x + screen.cols) - area.x;
    return area;
}

static gboolean
git_diff_split (const git_window_t *win)
{
    const git_pane_t *pane = win->pane[GIT_PANE_DIFF];
    WRect area;

    if (win->comparison == 0 || pane == NULL || CONST_WIDGET (pane)->owner == NULL)
        return FALSE;
    area = git_diff_visible_area (CONST_WIDGET (pane));
    return area.cols >= 22 && area.lines >= 4;
}

static int
git_diff_count (const git_window_t *win)
{
    if (git_diff_split (win))
        return (int) win->comparison_rows;
    return win->diff != NULL ? (int) win->diff->len : 0;
}

static int
git_diff_columns (const git_window_t *win)
{
    return git_diff_split (win) ? (int) win->comparison_width : win->diff_width;
}

/* The title of each side uses the first row in a split comparison. */
static int
git_body_lines (const git_window_t *win)
{
    if (git_diff_split (win))
    {
        WRect area = git_diff_visible_area (CONST_WIDGET (win->pane[GIT_PANE_DIFF]));

        return area.lines - 2;
    }
    return git_pane_rows (win, GIT_PANE_DIFF);
}

/* --------------------------------------------------------------------------------------------- */
/* The window the keys go to: that of the list the cursor is in, or of the diff */
static git_pane_t *
git_focus_pane (const git_window_t *win)
{
    if (win->in_diff)
        return win->pane[GIT_PANE_DIFF];
    if (win->tab == GIT_TAB_STATUS && win->list == GIT_LIST_STAGED)
        return win->pane[GIT_PANE_STAGED];
    return win->pane[GIT_PANE_LIST];
}

/* --------------------------------------------------------------------------------------------- */

/* Whether a window of the group is on the screen: not closed by the user, the staged changes not
   given up to the files of a reword */
static gboolean
git_pane_shown (const git_window_t *win, int role)
{
    return win->pane[role] != NULL && !win->hidden[role]
        && widget_get_state (CONST_WIDGET (win->pane[role]), WST_VISIBLE);
}

/* --------------------------------------------------------------------------------------------- */

/* The window the keys go to, one on the screen: that of the cursor, else the first one there,
   the cursor going to it */
static git_pane_t *
git_focus_pane_shown (git_window_t *win)
{
    git_pane_t *p = git_focus_pane (win);
    int role;

    if (p != NULL && git_pane_shown (win, p->role))
        return p;
    for (role = 0; role < GIT_PANE_COUNT; role++)
        if (git_pane_shown (win, role))
        {
            win->in_diff = role == GIT_PANE_DIFF;
            if (role == GIT_PANE_STAGED)
            {
                win->tab = GIT_TAB_STATUS;
                win->list = GIT_LIST_STAGED;
            }
            else if (role == GIT_PANE_LIST && win->tab == GIT_TAB_STATUS)
                win->list = GIT_LIST_UNSTAGED;
            return win->pane[role];
        }
    return NULL;
}

/* --------------------------------------------------------------------------------------------- */
/* The rows a list has in its window: the one at the top has a title in its first row */
static int
git_list_rows (const git_window_t *win, int list)
{
    if (list == GIT_LIST_STAGED)
        return git_pane_rows (win, GIT_PANE_STAGED);
    return MAX (1, git_pane_rows (win, GIT_PANE_LIST) - 1);
}

/* --------------------------------------------------------------------------------------------- */

static int
git_diff_line_color (const git_t *git, const char *line)
{
    if (g_str_has_prefix (line, "+++") || g_str_has_prefix (line, "---")
        || g_str_has_prefix (line, "diff ") || g_str_has_prefix (line, "index ")
        || g_str_has_prefix (line, "new file") || g_str_has_prefix (line, "deleted file")
        || g_str_has_prefix (line, "rename ") || g_str_has_prefix (line, "similarity "))
        return EDITOR_BOLD_COLOR;
    if (g_str_has_prefix (line, "commit "))
        return git->color_sha;
    switch (line[0])
    {
    case '+':
        return git->color_add;
    case '-':
        return git->color_del;
    case '@':
        return git->color_hunk;
    default:
        return EDITOR_NORMAL_COLOR;
    }
}

/* --------------------------------------------------------------------------------------------- */

/* @rows rows of a list at @y, @x of the window, @cols wide */
static void
git_draw_list (git_window_t *win, Widget *w, int list, int y, int x, int cols, int rows,
               gboolean active)
{
    const git_cursor_t *c = &win->cursor[list];
    const int len = git_list_len (win, list);
    GString *s = g_string_new (NULL);
    int row;

    for (row = 0; row < rows; row++)
    {
        const int index = c->top + row;
        int color = EDITOR_NORMAL_COLOR;

        g_string_truncate (s, 0);
        if (index < len)
        {
            if (list == GIT_LIST_GRAPH)
            {
                git_draw_graph_row (
                    win, w, y + row, x, cols, index,
                    index == c->selected ? (active ? EDITOR_MARKED_COLOR : EDITOR_BOLD_COLOR) : 0);
                continue;
            }
            git_list_label (win, list, index, s);
            if (index == c->selected && active)
                color = EDITOR_MARKED_COLOR;
            else if (index == c->selected)
                color = EDITOR_BOLD_COLOR;
        }
        tty_setcolor (color);
        widget_gotoyx (w, y + row, x);
        // a commit is cut at its end, a name loses its middle
        tty_print_string (str_fit_to_term (
            s->str, cols,
            list == GIT_LIST_COMMITS || list == GIT_LIST_GRAPH ? J_LEFT : J_LEFT_FIT));
    }
    g_string_free (s, TRUE);
}

/* --------------------------------------------------------------------------------------------- */

static void
git_draw_title (Widget *w, int y, int x, int cols, const char *text, gboolean active)
{
    tty_setcolor (active ? EDITOR_BOLD_COLOR : EDITOR_NORMAL_COLOR);
    widget_gotoyx (w, y, x);
    tty_print_string (str_fit_to_term (text, cols, J_LEFT_FIT));
}

/* --------------------------------------------------------------------------------------------- */
/* The scrollbars of a split diff, which draws the frames of its sides over that of the window:
   down the right frame, and along the bottom of the side with the cursor */

static void
git_diff_draw_bars (const git_window_t *win, WEditWindow *ew, int frame)
{
    const WRect area = git_diff_visible_area (CONST_WIDGET (ew));
    const int half = area.cols / 2;
    const int x = win->diff_side == 0 ? area.x : area.x + half;
    const int width = win->diff_side == 0 ? half : area.cols - half;
    WScrollBar *bars[] = { ew->vbar, ew->hbar };
    WRect rects[] = {
        { area.y + 1, area.x + area.cols - 1, MAX (1, area.lines - 2), 1 },
        { area.y + area.lines - 1, x + 1, 1, MAX (1, width - 2) },
    };
    size_t i;

    edit_window_set_scroll (ew, TRUE, git_diff_count (win), git_body_lines (win), win->diff_top);
    edit_window_set_scroll (ew, FALSE, git_diff_columns (win), width - 2, win->diff_left);
    for (i = 0; i < G_N_ELEMENTS (bars); i++)
        if (bars[i] != NULL)
        {
            widget_set_size_rect (WIDGET (bars[i]), &rects[i]);
            widget_set_visibility (WIDGET (bars[i]), i == 0 || width - 2 >= 4);
            if (widget_get_state (WIDGET (bars[i]), WST_VISIBLE))
            {
                scrollbar_set_color (bars[i], frame);
                send_message (WIDGET (bars[i]), NULL, MSG_DRAW, 0, NULL);
            }
        }
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
git_draw_comparison (const git_window_t *win, const Widget *w)
{
    const git_t *git = win->git;

    if (git_diff_split (win))
    {
        const WRect area = git_diff_visible_area (w);
        GVariantDict args;
        GVariant *drawn;

        g_variant_dict_init (&args, NULL);
        g_variant_dict_insert (&args, "id", "t", win->comparison);
        g_variant_dict_insert (&args, "focused", "b", widget_get_state (w, WST_FOCUSED));
        g_variant_dict_insert (&args, "active", "i", win->diff_side);
        g_variant_dict_insert (&args, "area", "(iiiiii)", area.y, area.x, area.cols, area.lines,
                               win->diff_top, win->diff_left);
        drawn = git->host->service_call (git->host, "diffviewer", "draw",
                                         g_variant_dict_end (&args), NULL);
        if (drawn != NULL)
        {
            g_variant_unref (drawn);
            return TRUE;
        }
    }

    return FALSE;
}

/* --------------------------------------------------------------------------------------------- */

static void
git_draw_diff (const git_window_t *win, Widget *w, int y, int x, int cols, int rows)
{
    const git_t *git = win->git;
    int row;

    for (row = 0; row < rows; row++)
    {
        const int index = win->diff_top + row;
        const char *line = win->diff != NULL && index < (int) win->diff->len
            ? g_ptr_array_index (win->diff, index)
            : "";

        tty_setcolor (git_diff_line_color (git, line));
        widget_gotoyx (w, y + row, x);
        tty_print_string (
            str_fit_to_term (str_term_substring (line, win->diff_left, cols), cols, J_LEFT_FIT));
    }
}

/* --------------------------------------------------------------------------------------------- */

/* The branch and how far it is from its upstream: "master +2 -1", the characters of the skin */
static char *
git_branch_label (const git_t *git)
{
    GString *s = g_string_new (NULL);

    if (git->root == NULL)
        g_string_append (s, _ ("no git work tree"));
    else if (git->branch.head != NULL)
        g_string_append (s, git->branch.head);
    else if (git->branch.sha != NULL)
        g_string_append_printf (s, _ ("HEAD detached at %.7s"), git->branch.sha);
    if (git->branch.upstream != NULL && (git->branch.ahead != 0 || git->branch.behind != 0))
        g_string_append_printf (s, " %s%d %s%d", git->ahead, git->branch.ahead, git->behind,
                                git->branch.behind);
    return g_string_free (s, FALSE);
}

/* --------------------------------------------------------------------------------------------- */
/* The title of a window of the group at the top, in the color of the frame or @color */
static void
git_pane_title (Widget *w, int *x, const char *text, int color)
{
    const int room = w->rect.cols - 8 - *x;

    if (room <= 0)
        return;
    tty_setcolor (color);
    widget_gotoyx (w, 0, *x);
    tty_print_string (str_fit_to_term (text, MIN (room, str_term_width1 (text)), J_LEFT_FIT));
    *x += MIN (room, str_term_width1 (text));
}

/* --------------------------------------------------------------------------------------------- */

/* The colors of the tabs: those of the frame, the current tab marked */
static const int *
git_tabs_colors (const Widget *w)
{
    return ((const git_pane_t *) w->owner)->tab_colors;
}

/* --------------------------------------------------------------------------------------------- */
/* The tabs on the top line of the frame of the list, the current one that of the window; the
   column after them */

static int
git_pane_draw_tabs (git_pane_t *pane, int frame)
{
    const Widget *w = WIDGET (pane);
    Widget *t = WIDGET (pane->tabs);
    int i;

    for (i = 0; i < DLG_COLOR_COUNT; i++)
        pane->tab_colors[i] = frame;
    pane->tab_colors[DLG_COLOR_SELECTED_NORMAL] = EDITOR_MARKED_COLOR;
    pane->tab_colors[DLG_COLOR_SELECTED_FOCUS] = EDITOR_MARKED_COLOR;
    tabset_set_current (pane->tabs, pane->group->tab);
    t->rect.y = w->rect.y;
    t->rect.x = w->rect.x + 2;
    t->rect.cols = MAX (1, w->rect.cols - 4);
    send_message (t, NULL, MSG_DRAW, 0, NULL);
    // the tabs are drawn from its left, a column between two: after the last one, two columns of
    // no tab
    for (i = 0; i < t->rect.cols
         && (tabset_tab_at (pane->tabs, i) >= 0 || tabset_tab_at (pane->tabs, i + 1) >= 0);
         i++)
        ;
    return 2 + i;
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
git_pane_has_editor_toggle (const git_pane_t *pane)
{
    const git_window_t *win = pane->group;

    return pane->role == GIT_PANE_DIFF && win != NULL && win->git != NULL && win->project_dock != 0
        && pane->window.fullscreen == 0 && git_list_change (win, git_list_of_tab (win)) != NULL;
}

/* --------------------------------------------------------------------------------------------- */

static void
git_pane_draw (git_pane_t *pane)
{
    WEditWindow *ew = &pane->window;
    Widget *w = WIDGET (pane);
    git_window_t *win = pane->group;
    const gboolean focused = widget_get_state (w, WST_FOCUSED);
    const int frame = edit_window_frame_color (ew, focused);
    const int cols = MAX (1, w->rect.cols - 2);
    const int rows = MAX (1, w->rect.lines - 2);
    int row, x = 2;

    if (win != NULL && win->git != NULL && pane->role == GIT_PANE_DIFF
        && git_draw_comparison (win, w))
    {
        if (ew->fullscreen == 0)
        {
            git_diff_draw_bars (win, ew, frame);
            edit_window_draw_resize_handle (ew);
        }
        if (git_pane_has_editor_toggle (pane))
            edit_window_draw_git_toggle (ew, frame);
        edit_window_draw_icons (ew, frame);
        return;
    }

    edit_window_draw_frame (ew, frame, focused);
    for (row = 1; row <= rows; row++)
    {
        tty_setcolor (EDITOR_NORMAL_COLOR);
        tty_draw_hline (w->rect.y + row, w->rect.x + 1, ' ', cols);
    }
    if (win == NULL)
    {
        edit_window_draw_icons (ew, frame);
        return;
    }
    git_colors (win->git);

    switch (pane->role)
    {
    case GIT_PANE_LIST:
    {
        git_t *git = win->git;
        const int list = win->tab == GIT_TAB_STATUS ? GIT_LIST_UNSTAGED : git_list_of_tab (win);
        char *branch, *caption;

        // the tabs on the frame, the branch at its right
        x = git_pane_draw_tabs (pane, frame);
        {
            char *label = git_branch_label (git);

            branch = g_strdup_printf (" %s ", label);
            g_free (label);
        }
        {
            const int bw = str_term_width1 (branch);
            int bx = w->rect.cols - 8 - bw;

            if (bx > x)
                git_pane_title (w, &bx, branch, EDITOR_BOLD_COLOR);
        }
        g_free (branch);

        if (win->tab == GIT_TAB_STATUS)
            caption = g_strdup_printf (_ ("Not staged (%u)"), git->unstaged->len);
        else if (git->files != NULL)
            caption = g_strdup_printf (_ ("Files of %.7s (%u)"), git->commit->sha, git->files->len);
        else
        {
            const gboolean graph = win->tab == GIT_TAB_GRAPH;
            const GPtrArray *a = graph ? git->graph_commits : git->commits;

            // "+": there are more than those read
            caption =
                g_strdup_printf ((graph ? git->graph_more : git->log_more) ? _ ("Commits (%u+)")
                                                                           : _ ("Commits (%u)"),
                                 a != NULL ? a->len : 0);
        }
        win->refs_cols = 0;
        // the refs the graph reads, at the right: a click or v chooses others
        if (win->tab == GIT_TAB_GRAPH && git->files == NULL)
        {
            char *refs = g_strdup_printf ("[ %s ]", _ (git_graph_refs_label[git->graph_refs]));
            const int rw = str_term_width1 (refs);

            if (rw + str_term_width1 (caption) + 1 <= cols)
            {
                win->refs_x = 1 + cols - rw;
                win->refs_cols = rw;
                git_draw_title (w, 1, 1, cols - rw, caption, focused);
                git_draw_title (w, 1, win->refs_x, rw, refs, focused);
            }
            g_free (refs);
        }
        if (win->refs_cols == 0)
            git_draw_title (w, 1, 1, cols, caption, focused);
        g_free (caption);
        git_draw_list (win, w, list, 2, 1, cols, rows - 1, focused);
    }
    break;
    case GIT_PANE_STAGED:
    {
        char *title = g_strdup_printf (_ ("[Staged (%u)]"), win->git->staged->len);

        git_pane_title (w, &x, title, frame);
        g_free (title);
        git_draw_list (win, w, GIT_LIST_STAGED, 1, 1, cols, rows,
                       focused && win->tab == GIT_TAB_STATUS);
    }
    break;
    default:
    {
        char *title =
            g_strdup_printf ("[%s]", win->diff_title != NULL ? win->diff_title : _ ("Diff"));

        if (git_pane_has_editor_toggle (pane))
        {
            tty_setcolor (frame);
            widget_gotoyx (w, 0, x);
            tty_print_string (
                str_term_trim (title, MAX (0, EDIT_WINDOW_GIT_TOGGLE_COL (w->rect.cols) - x)));
        }
        else
            git_pane_title (w, &x, title, frame);
        g_free (title);
        git_draw_diff (win, w, 1, 1, cols, rows);
    }
    break;
    }

    // the scrollbars on the frame: where the list or the diff is, of how much
    if (ew->fullscreen == 0)
    {
        if (pane->role == GIT_PANE_DIFF)
        {
            edit_window_set_scroll (ew, TRUE, git_diff_count (win), git_body_lines (win),
                                    win->diff_top);
            edit_window_set_scroll (
                ew, FALSE, git_diff_columns (win),
                git_diff_split (win) ? (cols - 1) / 2 - (win->project_dock == 0 ? 7 : 0) : cols,
                win->diff_left);
        }
        else
        {
            const int list = pane->role == GIT_PANE_STAGED ? GIT_LIST_STAGED
                : win->tab == GIT_TAB_STATUS               ? GIT_LIST_UNSTAGED
                                                           : git_list_of_tab (win);

            edit_window_set_scroll (ew, TRUE, git_list_len (win, list), git_list_rows (win, list),
                                    win->cursor[list].top);
        }
        edit_window_draw_bars (ew, frame);
    }
    if (pane->role == GIT_PANE_LIST && win->hint != NULL && w->rect.cols > 6)
    {
        char *hint = g_strdup_printf (" %s ", win->hint);

        tty_setcolor (EDITOR_BOLD_COLOR);
        widget_gotoyx (w, w->rect.lines - 1, 2);
        tty_print_string (
            str_fit_to_term (hint, MIN (str_term_width1 (hint), w->rect.cols - 4), J_LEFT_FIT));
        g_free (hint);
    }
    if (git_pane_has_editor_toggle (pane))
        edit_window_draw_git_toggle (ew, frame);
    edit_window_draw_icons (ew, frame);
}

/* --------------------------------------------------------------------------------------------- */

/* The keys go to the window of the list the cursor is in, or of the diff, when one of the group
   has them */
static void
git_group_sync_focus (git_window_t *win)
{
    git_pane_t *target;
    gboolean ours = FALSE;
    int i;

    // a window being given the focus is not the current one of its owner yet: selecting another
    // now would leave both with the focus
    if (win->taking_focus)
        return;
    target = git_focus_pane_shown (win);
    for (i = 0; i < GIT_PANE_COUNT; i++)
        if (win->pane[i] != NULL && widget_get_state (WIDGET (win->pane[i]), WST_FOCUSED))
            ours = TRUE;
    if (!ours || target == NULL || widget_get_state (WIDGET (target), WST_FOCUSED))
        return;
    win->moving_focus = TRUE;
    widget_select (WIDGET (target));
    win->moving_focus = FALSE;
}

/* --------------------------------------------------------------------------------------------- */

static gboolean git_comparison_conflict (git_t *git, const char *path, GBytes *sides[3]);

/* --------------------------------------------------------------------------------------------- */

/* The regular file @file read whole into @text, its length in @len, when it has no more than
   DIFFVIEWER_MAX_BYTES, also while it is read; FALSE and @text NULL else */
static gboolean
git_read_limited (const char *file, char **text, gsize *len)
{
    int fd = g_open (file, O_RDONLY | O_NONBLOCK | O_NOFOLLOW, 0);
    struct stat st;

    *text = NULL;
    *len = 0;
    if (fd < 0)
        return FALSE;
    if (fstat (fd, &st) == 0 && S_ISREG (st.st_mode) && st.st_size >= 0
        && st.st_size <= DIFFVIEWER_MAX_BYTES)
    {
        // one byte more than fstat said: a file that grew meanwhile is seen
        const gsize capacity = (gsize) st.st_size + 1;
        ssize_t count;

        *text = g_malloc (capacity);
        do
        {
            count = read (fd, *text + *len, capacity - *len);
            if (count > 0)
                *len += (gsize) count;
        }
        while ((count > 0 && *len < capacity) || (count < 0 && errno == EINTR));
        if (count < 0 || *len == capacity)
        {
            g_clear_pointer (text, g_free);
            *len = 0;
        }
    }
    close (fd);
    return *text != NULL;
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
git_merge_worktree (const char *path, GBytes **bytes)
{
    GStatBuf st;
    char *text;
    gsize len;

    char *parent = g_path_get_dirname (path);
    char *resolved = realpath (parent, NULL);
    const gboolean direct = g_strcmp0 (parent, resolved) == 0;

    g_free (parent);
    free (resolved);
    *bytes = NULL;
    if (!direct)
        return FALSE;
    if (g_lstat (path, &st) != 0)
        return errno == ENOENT;
    // a file larger than a diff shows is not read: the merge is then not saved
    if (!S_ISREG (st.st_mode) || !git_read_limited (path, &text, &len))
        return FALSE;
    *bytes = g_bytes_new_take (text, len);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

static void
git_comparison_clear (git_window_t *win)
{
    if (win->comparison != 0 && win->git != NULL)
    {
        git_t *git = win->git;
        GVariant *reply =
            git->host->service_call (git->host, "diffviewer", "close",
                                     g_variant_new_parsed ("{'id': <%t>}", win->comparison), NULL);

        g_clear_pointer (&reply, g_variant_unref);
    }
    win->comparison = 0;
    win->diff_change = -1;
    win->diff_marked = FALSE;
    win->mark_pressed = FALSE;
    win->comparison_rows = 0;
    win->comparison_width = 0;
    g_clear_pointer (&win->merge_path, g_free);
    g_clear_pointer (&win->merge_worktree, g_bytes_unref);
    for (guint i = 0; i < G_N_ELEMENTS (win->merge_index); i++)
        g_clear_pointer (&win->merge_index[i], g_bytes_unref);
    for (guint i = 0; i < G_N_ELEMENTS (win->take_side); i++)
        g_clear_pointer (&win->take_side[i], g_bytes_unref);
    win->merge_can_save = FALSE;
    win->merge_dirty = FALSE;
}

/* --------------------------------------------------------------------------------------------- */

static void
git_diff_set (git_window_t *win, const char *text, gsize len)
{
    const char *p = text;
    const char *end = text + len;
    GString *line = g_string_new (NULL);

    if (win->diff != NULL)
        g_ptr_array_set_size (win->diff, 0);
    else
        win->diff = g_ptr_array_new_with_free_func (g_free);
    win->diff_width = 0;
    while (p < end && win->diff->len < GIT_DIFF_MAX)
    {
        const char *nl = memchr (p, '\n', (size_t) (end - p));
        const char *stop = nl != NULL ? nl : end;
        int col = 0;

        g_string_truncate (line, 0);
        for (; p < stop; p++)
        {
            if (*p == '\t')
            {
                do
                    g_string_append_c (line, ' ');
                while (++col % TAB_SIZE != 0);
                continue;
            }
            // a carriage return or another control character would move the cursor
            g_string_append_c (line, (unsigned char) *p < ' ' ? '.' : *p);
            col++;
        }
        if (line->len != 0 && line->str[line->len - 1] == '.' && stop[-1] == '\r')
            g_string_truncate (line, line->len - 1);
        g_ptr_array_add (win->diff, g_strdup (line->str));
        win->diff_width = MAX (win->diff_width, str_term_width1 (line->str));
        p = nl != NULL ? nl + 1 : end;
    }
    if (p < end)
        g_ptr_array_add (win->diff, g_strdup (_ ("... (the rest is not shown)")));
    g_string_free (line, TRUE);
}

/* --------------------------------------------------------------------------------------------- */

static void
git_window_buttonbar (git_window_t *win)
{
    // the bar only shows what the keys do: it moves no cursor
    git_pane_t *pane = git_focus_pane (win);
    Widget *w = WIDGET (pane);
    WButtonBar *bb;
    int i;

    if (pane == NULL || !git_pane_shown (win, pane->role) || w->owner == NULL)
        return;
    bb = buttonbar_find (DIALOG (w->owner));
    if (bb == NULL)
        return;
    for (i = 1; i <= 10; i++)
        buttonbar_clear_label (bb, i, NULL);
    buttonbar_set_label_command (bb, 1, _ ("Help"), KEY_F (1), w);
    if (win->in_diff && win->merge_path != NULL)
    {
        buttonbar_set_label_command (bb, 2, _ ("Save"), KEY_F (2), w);
        buttonbar_set_label_command (bb, 5, _ ("+Left"), KEY_F (5), w);
        buttonbar_set_label_command (bb, 6, _ ("+Right"), KEY_F (6), w);
        buttonbar_set_label_command (bb, 7, _ ("Search"), KEY_F (7), w);
        buttonbar_set_label_command (bb, 10, _ ("Close"), KEY_F (10), w);
        widget_draw (WIDGET (bb));
        return;
    }
    if (win->in_diff)
    {
        buttonbar_set_label_command (bb, 4, _ ("Edit"), KEY_F (4), w);
        // F5 copies the change from the side of the cursor to the other one, as in mcdiff
        if (win->tab == GIT_TAB_STATUS && win->list == GIT_LIST_UNSTAGED && git_diff_split (win))
            buttonbar_set_label_command (bb, 5, win->diff_side == 0 ? _ ("Copy->") : _ ("<-Copy"),
                                         KEY_F (5), w);
        buttonbar_set_label_command (bb, 7, _ ("Search"), KEY_F (7), w);
        buttonbar_set_label_command (bb, 10, _ ("Close"), KEY_F (10), w);
        widget_draw (WIDGET (bb));
        return;
    }
    if (win->tab == GIT_TAB_STATUS)
    {
        buttonbar_set_label_command (bb, 2, _ ("Commit"), KEY_F (2), w);
        buttonbar_set_label_command (bb, 3, _ ("Amend"), KEY_F (3), w);
        buttonbar_set_label_command (bb, 4, _ ("Edit"), KEY_F (4), w);
        // F8 discards only what is not staged
        if (win->list == GIT_LIST_UNSTAGED)
            buttonbar_set_label_command (bb, 8, _ ("Discard"), KEY_F (8), w);
    }
    else
        buttonbar_set_label_command (bb, 4, _ ("Reword"), KEY_F (4), w);
    buttonbar_set_label_command (bb, 5, _ ("Reload"), KEY_F (5), w);
    buttonbar_set_label_command (bb, 6, _ ("Push"), KEY_F (6), w);
    buttonbar_set_label_command (bb, 7, _ ("Pull"), KEY_F (7), w);
    buttonbar_set_label_command (bb, 10, _ ("Close"), KEY_F (10), w);
    widget_draw (WIDGET (bb));
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
git_merge_discard_draft (git_window_t *win)
{
    if (!win->merge_dirty)
        return TRUE;
    if (query_dialog (_ ("Discard merge draft"), _ ("Discard the unsaved merge choices?"), D_NORMAL,
                      2, _ ("&Keep editing"), _ ("&Discard"))
        != 1)
        return FALSE;
    win->merge_dirty = FALSE;
    g_clear_pointer (&win->diff_of, g_free);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

static void
git_window_tab (git_window_t *win, int tab)
{
    if (!git_merge_discard_draft (win))
        return;
    if (tab != win->tab && win->git->files != NULL)
        git_close_commit (win->git);
    win->tab = tab;
    win->in_diff = FALSE;
    if (tab == GIT_TAB_LOG)
        git_read_log (win->git);
    else if (tab == GIT_TAB_GRAPH)
        git_read_graph (win->git);
    git_cursor_clamp (win, git_list_of_tab (win));
    if (git_list_of_tab (win) == GIT_LIST_GRAPH)
        git_graph_cursor_skip (win, 1);
    git_group_arrange (win);
    git_diff_update (win);
    // a tab with nothing to show, Status of a clean tree: no empty diff left over
    if (git_diff_set_aside (win))
        return;
    git_window_buttonbar (win);
    git_group_draw (win);
}

/* --------------------------------------------------------------------------------------------- */
static WEditWindow *
git_docked_window (const git_window_t *win, unsigned long id)
{
    Widget *w = id != 0 ? widget_find_by_id (WIDGET (win->git->host->host_data), id) : NULL;

    return w != NULL && edit_window_is_window (w) ? EDIT_WINDOW (w) : NULL;
}

/* --------------------------------------------------------------------------------------------- */

static WEditWindow *
git_debugger_window (const git_window_t *win)
{
    WDialog *dialog = DIALOG (win->git->host->host_data);
    guint i;

    for (i = 0;; i++)
    {
        void *data;
        const mc_ep_window_kind_t *kind = edit_window_kind_at (dialog, i, &data);

        if (kind == NULL)
            return NULL;
        if (g_strcmp0 (kind->name, "debugger.panel") == 0 && kind->window != NULL)
            return kind->window (data);
    }
}

/* --------------------------------------------------------------------------------------------- */

static void
git_project_dock_release (git_window_t *win)
{
    WEditWindow *list = EDIT_WINDOW (win->pane[GIT_PANE_LIST]);
    WEditWindow *staged = EDIT_WINDOW (win->pane[GIT_PANE_STAGED]);
    WEditWindow *previous = git_docked_window (win, win->replaced_dock);
    WEditWindow *second =
        staged != NULL && edit_dock_side (staged) == EDIT_DOCK_RIGHT ? staged : NULL;

    win->replaced_dock = 0;
    if (list == NULL || edit_dock_side (list) != EDIT_DOCK_RIGHT)
    {
        list = second;
        second = NULL;
    }
    if (list == NULL)
    {
        WEditWindow *project = git_docked_window (win, win->project_dock);

        if (previous != NULL && edit_dock_side (previous) == EDIT_DOCK_NONE)
        {
            if (project == previous || project == NULL
                || !edit_dock_insert_right_after (project, previous))
                edit_dock_add (previous, EDIT_DOCK_RIGHT, 0);
        }
        return;
    }
    if (previous != NULL && edit_dock_side (previous) == EDIT_DOCK_NONE
        && edit_dock_replace_right (list, second, previous, NULL))
        return;
    if (second != NULL)
        (void) edit_dock_remove (second);
    (void) edit_dock_remove (list);
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
git_project_dock_arrange (git_window_t *win)
{
    WEditWindow *project = git_docked_window (win, win->project_dock);
    WEditWindow *list = EDIT_WINDOW (win->pane[GIT_PANE_LIST]);
    // Status and history share the place of the debugger panel; the tree stays
    WEditWindow *target = git_debugger_window (win);
    unsigned long id = target != NULL ? WIDGET (target)->id : 0;

    if (list == NULL || project == NULL)
        return FALSE;
    if (win->replaced_dock == id && edit_dock_side (list) == EDIT_DOCK_RIGHT)
        return TRUE;

    git_project_dock_release (win);
    if (target != NULL && edit_dock_side (target) == EDIT_DOCK_RIGHT
        && edit_dock_replace_right (target, NULL, list, NULL))
    {
        win->replaced_dock = id;
        widget_hide (WIDGET (target));
        if (WIDGET (list)->rect.y < WIDGET (project)->rect.y)
        {
            GPtrArray *order = edit_dock_windows (EDIT_DOCK_RIGHT);
            guint project_index;

            g_ptr_array_remove (order, list);
            if (g_ptr_array_find (order, project, &project_index))
            {
                g_ptr_array_insert (order, (gint) project_index + 1, list);
                edit_dock_order (EDIT_DOCK_RIGHT, order);
                edit_dock_arrange (DIALOG (WIDGET (project)->owner));
            }
            g_ptr_array_unref (order);
        }
        return TRUE;
    }
    return edit_dock_insert_right_after (project, list);
}

/* --------------------------------------------------------------------------------------------- */
/* The three windows closed together */
static void
git_group_close (git_window_t *win)
{
    git_pane_t *panes[GIT_PANE_COUNT];
    WDialog *dialog = NULL;
    int i;

    if (!git_merge_discard_draft (win))
        return;
    // the message at the top left goes with them, that of a commit kept for the next one; the
    // user keeping one that would be lost keeps the window Git too
    if (win->git != NULL && win->git->msg_window != NULL && !git_message_set_aside (win->git))
        return;
    if (win->git != NULL && win->project_dock != 0)
        git_project_dock_release (win);
    if (win->git != NULL && win->git->standalone)
        git_quit (win->git);
    // the last one destroyed frees the group
    memcpy (panes, win->pane, sizeof (panes));
    for (i = 0; i < GIT_PANE_COUNT; i++)
        if (panes[i] != NULL)
        {
            dialog = DIALOG (WIDGET (panes[i])->owner);
            edit_window_destroy (EDIT_WINDOW (panes[i]));
        }
    if (dialog != NULL)
        widget_draw (WIDGET (dialog));
}

/* --------------------------------------------------------------------------------------------- */
void
git_window_return_project (git_window_t *win)
{
    if (win->project_dock != 0)
        git_group_close (win);
}

/* --------------------------------------------------------------------------------------------- */
/* What the keys do */
/* --------------------------------------------------------------------------------------------- */

/* After a stage, an unstage or a discard: the list the cursor was in emptied, the cursor goes to
   the other one */
static void
git_window_reload_after_change (git_window_t *win)
{
    git_window_reload (win);
    if (win->tab != GIT_TAB_STATUS || git_list_len (win, win->list) != 0)
        return;
    win->list = win->list == GIT_LIST_STAGED ? GIT_LIST_UNSTAGED : GIT_LIST_STAGED;
    if (git_list_len (win, win->list) == 0)
        win->list = GIT_LIST_UNSTAGED;
    git_diff_update (win);
    git_group_draw (win);
}

/* --------------------------------------------------------------------------------------------- */

static void
git_stage (git_window_t *win, gboolean all)
{
    git_t *git = win->git;
    const git_change_t *c = git_list_change (win, win->list);

    gboolean ok;

    if (!all && c == NULL)
        return;
    if (win->list == GIT_LIST_UNSTAGED)
    {
        const char *one[] = { "add", "-A", "--", c != NULL ? c->path : NULL, NULL };
        const char *every[] = { "add", "-A", NULL };

        ok = git_do_args (git, _ ("Stage"), all ? every : one);
    }
    else if (git->branch.sha == NULL)
    {
        // nothing to go back to before the first commit: out of the index
        const char *one[] = {
            "rm", "--cached", "-r", "-q", "--", c != NULL ? c->path : NULL, NULL
        };
        const char *every[] = { "rm", "--cached", "-r", "-q", ".", NULL };

        ok = git_do_args (git, _ ("Unstage"), all ? every : one);
    }
    else
    {
        const char *one[] = {
            "reset", "-q", "HEAD", "--", c != NULL ? c->path : NULL, c != NULL ? c->orig : NULL,
            NULL
        };
        const char *every[] = { "reset", "-q", NULL };

        ok = git_do_args (git, _ ("Unstage"), all ? every : one);
    }
    if (ok)
        git_window_reload_after_change (win);
}

/* --------------------------------------------------------------------------------------------- */

/* The change of a file in the work tree thrown away, after a question */
static void
git_discard (git_window_t *win)
{
    git_t *git = win->git;
    const git_change_t *c = git_list_change (win, GIT_LIST_UNSTAGED);
    char *question, *path;
    char code;
    gboolean ok;

    // the change of the cursor on the tab Status alone: the Log shows no change to throw away
    if (win->tab != GIT_TAB_STATUS || win->list != GIT_LIST_UNSTAGED || c == NULL)
        return;
    if (c->code == 'U')
    {
        git->host->message (git->host, D_ERROR, _ ("Discard"),
                            _ ("The file has a conflict: resolve it or stage it first."));
        return;
    }
    // the change copied: a pull done in the terminal while the question is up reads the status
    code = c->code;
    path = g_strdup (c->path);
    // a file added with git add -N has nothing in git to go back to: it is deleted, as one git
    // does not track
    question =
        g_strdup_printf (code == '?' || code == 'A' ? _ ("Delete %s?\nGit does not track it.")
                                                    : _ ("Discard the changes of %s?"),
                         path);
    ok = query_dialog (_ ("Discard"), question, D_ERROR, 2, _ ("&Yes"), _ ("&No")) == 0;
    g_free (question);
    if (ok && code == '?')
    {
        (void) git_do (git, _ ("Discard"), "clean", "-f", "-d", "-q", "--", path, (char *) NULL);
    }
    else if (ok && code == 'A')
    {
        (void) git_do (git, _ ("Discard"), "rm", "-f", "-q", "--", path, (char *) NULL);
    }
    else if (ok)
    {
        (void) git_do (git, _ ("Discard"), "checkout", "-q", "--", path, (char *) NULL);
    }
    if (ok && code != '?' && code != 'A')
    {
        char *file = g_build_filename (git->root, path, (char *) NULL);

        git_editors_reload (git, file);
        g_free (file);
    }
    g_free (path);
    if (!ok)
        return;
    git_window_reload_after_change (win);
}

/* --------------------------------------------------------------------------------------------- */

/* The file of the change the cursor is on, in a window of the editor */
static void
git_edit_file (git_window_t *win)
{
    git_t *git = win->git;
    const git_change_t *c = git_list_change (win, git_list_of_tab (win));
    char *file;

    if (c == NULL || git->root == NULL)
        return;
    file = g_build_filename (git->root, c->path, (char *) NULL);
    if (g_file_test (file, G_FILE_TEST_IS_REGULAR) && git->host->open_file (git->host, file))
    {
        void *edit = git->host->window_current (git->host);

        // the whole screen over the window Git, which comes back when it is closed: not in the
        // place of the message, which is where a file opens otherwise
        if (edit != NULL && edit_widget_is_editor (CONST_WIDGET (edit)) && edit != git->msg_window)
        {
            if (EDIT_WINDOW (edit)->fullscreen == 0)
                edit_window_toggle_fullscreen (EDIT_WINDOW (edit));
            git->opened = edit;
            git->opened_from_message = FALSE;
            widget_draw (WIDGET (CONST_WIDGET (edit)->owner));
        }
    }
    else if (!g_file_test (file, G_FILE_TEST_IS_REGULAR))
        git->host->message (git->host, D_NORMAL, _ ("Git"), _ ("The file is not there."));
    g_free (file);
}

/* --------------------------------------------------------------------------------------------- */

/* The next commits of the log or of the graph read, the cursor on the commit it was on; FALSE
   when there are none */
static gboolean
git_list_more (git_window_t *win, int list)
{
    git_t *git = win->git;

    if (list == GIT_LIST_COMMITS)
        return git_read_log_more (git);
    if (list != GIT_LIST_GRAPH || !git->graph_more)
        return FALSE;
    // the graph of all of them again: where a branch goes depends on the whole history
    git_graph_reread (win, git->graph_limit * 2);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

static void
git_comparison_find (git_window_t *win, gboolean prompt)
{
    git_t *git = win->git;
    GVariant *reply =
        git->host->service_call (git->host, "diffviewer", "find",
                                 g_variant_new_parsed ("{'id': <%t>, 'top': <%i>, 'prompt': <%b>}",
                                                       win->comparison, win->diff_top, prompt),
                                 NULL);

    if (reply != NULL)
    {
        win->diff_top = g_variant_get_int32 (reply);
        win->diff_change = -1;
        win->diff_cursor = win->diff_top;
        win->diff_col = win->diff_want_col = 0;
        g_variant_unref (reply);
    }
}

/* --------------------------------------------------------------------------------------------- */
/* Whether the diff has a cursor of its own that goes over its text: two files, no merge */

static gboolean
git_diff_free_cursor (const git_window_t *win)
{
    return git_diff_split (win) && win->merge_path == NULL;
}

/* --------------------------------------------------------------------------------------------- */
/* The row the cursor of a diff stands on: that of a split diff; else the change gone to while the
   text has not moved, else the top row */

static int
git_diff_row (const git_window_t *win)
{
    if (git_diff_free_cursor (win))
        return win->diff_cursor;
    if (win->diff_marked)
        return win->mark_to;
    if (win->diff_change >= 0 && win->diff_top == MAX (0, win->diff_change - GIT_DIFF_CONTEXT))
        return win->diff_change;
    return win->diff_top;
}

/* --------------------------------------------------------------------------------------------- */
/* The columns of the row @row on the side of the cursor; 0 when that side has no line there */

static int
git_diff_width (const git_window_t *win, int row)
{
    git_t *git = win->git;
    GVariant *reply =
        git->host->service_call (git->host, "diffviewer", "width",
                                 g_variant_new_parsed ("{'id': <%t>, 'side': <%i>, 'row': <%i>}",
                                                       win->comparison, win->diff_side, row),
                                 NULL);
    int width = 0;

    if (reply != NULL)
    {
        width = MAX (g_variant_get_int32 (reply), 0);
        g_variant_unref (reply);
    }
    return width;
}

/* --------------------------------------------------------------------------------------------- */
/* An int the diffviewer gives for the comparison, @fallback when it gives none */

static int
git_diff_ask_int (const git_window_t *win, const char *method, GVariant *args, int fallback)
{
    git_t *git = win->git;
    GVariant *reply = git->host->service_call (git->host, "diffviewer", method, args, NULL);
    int value = fallback;

    if (reply != NULL)
    {
        value = g_variant_get_int32 (reply);
        g_variant_unref (reply);
    }
    return value;
}

/* --------------------------------------------------------------------------------------------- */
/* The cells before the text of a side: the numbers of the lines and the symbols as the diffviewer
   draws them */

static int
git_diff_gutter (const git_window_t *win)
{
    return git_diff_ask_int (win, "gutter", g_variant_new_parsed ("{'id': <%t>}", win->comparison),
                             DIFFVIEWER_NUMBERS + 1);
}

/* --------------------------------------------------------------------------------------------- */
/* The cells of the screen the columns [@from, @to) of the row @row of the side @side take: a wide
   character two */

static int
git_diff_cells (const git_window_t *win, int side, int row, int from, int to)
{
    return git_diff_ask_int (
        win, "cells",
        g_variant_new_parsed ("{'id': <%t>, 'side': <%i>, 'row': <%i>, 'from': <%i>, 'to': <%i>}",
                              win->comparison, side, row, from, to),
        MAX (0, to - from));
}

/* --------------------------------------------------------------------------------------------- */
/* The column of the row @row of the side @side drawn @cell cells after the column @from */

static int
git_diff_column_at (const git_window_t *win, int side, int row, int from, int cell)
{
    return git_diff_ask_int (
        win, "column-at",
        g_variant_new_parsed ("{'id': <%t>, 'side': <%i>, 'row': <%i>, 'from': <%i>, 'cell': <%i>}",
                              win->comparison, side, row, from, cell),
        from + cell);
}

/* --------------------------------------------------------------------------------------------- */
/* The cells of text the side of the cursor shows, after the numbers of the lines */

static int
git_diff_text_cols (const git_window_t *win)
{
    const WRect area = git_diff_visible_area (CONST_WIDGET (win->pane[GIT_PANE_DIFF]));
    const int side = win->diff_side == 0 ? area.cols / 2 : area.cols - area.cols / 2;

    // the frame of the side, two cells
    return MAX (1, side - 2 - git_diff_gutter (win));
}

/* --------------------------------------------------------------------------------------------- */
/* The cursor of a split diff at the row @row and the column @col, both kept in the text; the view
   moves to show it */

static void
git_diff_cursor_to (git_window_t *win, int row, int col)
{
    const int body = MAX (1, git_body_lines (win));
    const int cols = git_diff_text_cols (win);

    win->diff_cursor = CLAMP (row, 0, MAX (0, (int) win->comparison_rows - 1));
    win->diff_col = CLAMP (col, 0, git_diff_width (win, win->diff_cursor));
    if (win->diff_cursor < win->diff_top)
        win->diff_top = win->diff_cursor;
    else if (win->diff_cursor >= win->diff_top + body)
        win->diff_top = win->diff_cursor - body + 1;
    // the cell of the cursor in the view: a wide character takes two
    if (win->diff_col < win->diff_left)
        win->diff_left = win->diff_col;
    else if (git_diff_cells (win, win->diff_side, win->diff_cursor, win->diff_left,
                             win->diff_col + 1)
             > cols)
    {
        win->diff_left = MAX (win->diff_left, win->diff_col - cols + 1);
        while (win->diff_left < win->diff_col
               && git_diff_cells (win, win->diff_side, win->diff_cursor, win->diff_left,
                                  win->diff_col + 1)
                   > cols)
            win->diff_left++;
    }
}

/* --------------------------------------------------------------------------------------------- */
/* The view moved by the mouse, a scrollbar or a search: the cursor stays in it */

static void
git_diff_cursor_follow (git_window_t *win)
{
    const int body = MAX (1, git_body_lines (win));
    const int cols = git_diff_text_cols (win);
    int row = win->diff_cursor, col = win->diff_col;

    if (win->comparison == 0 || win->pane[GIT_PANE_DIFF] == NULL)
        return;
    row = CLAMP (row, win->diff_top, win->diff_top + body - 1);
    row = CLAMP (row, 0, MAX (0, (int) win->comparison_rows - 1));
    col = CLAMP (col, win->diff_left,
                 git_diff_column_at (win, win->diff_side, row, win->diff_left, cols - 1));
    win->diff_cursor = row;
    win->diff_col = CLAMP (col, 0, git_diff_width (win, win->diff_cursor));
}

/* --------------------------------------------------------------------------------------------- */
/* The keys that move the cursor of a split diff, as in the editor; TRUE when @key is one.  Up
   and Down keep to the column the cursor had, the others set it */

static gboolean
git_diff_cursor_key (git_window_t *win, int key)
{
    const int body = MAX (1, git_body_lines (win));
    const int last = MAX (0, (int) win->comparison_rows - 1);
    int row = win->diff_cursor, col = win->diff_want_col;
    gboolean vertical = TRUE;

    switch (key)
    {
    case KEY_UP:
        row--;
        break;
    case KEY_DOWN:
        row++;
        break;
    case KEY_PPAGE:
        row -= body;
        win->diff_top = MAX (0, win->diff_top - body);
        break;
    case KEY_NPAGE:
    case ' ':
        row += body;
        win->diff_top = MAX (0, MIN (win->diff_top + body, last - body + 1));
        break;
    case KEY_M_CTRL | KEY_HOME:
    case KEY_M_CTRL | KEY_PPAGE:
        row = 0;
        col = 0;
        vertical = FALSE;
        break;
    case KEY_M_CTRL | KEY_END:
    case KEY_M_CTRL | KEY_NPAGE:
        row = last;
        col = git_diff_width (win, last);
        vertical = FALSE;
        break;
    case KEY_HOME:
        col = 0;
        vertical = FALSE;
        break;
    case KEY_END:
        col = git_diff_width (win, row);
        vertical = FALSE;
        break;
    case KEY_LEFT:
        // at the start of a line, the end of the one above
        if (win->diff_col == 0 && row > 0)
        {
            row--;
            col = git_diff_width (win, row);
        }
        else
            col = win->diff_col - 1;
        vertical = FALSE;
        break;
    case KEY_RIGHT:
        if (win->diff_col >= git_diff_width (win, row) && row < last)
        {
            row++;
            col = 0;
        }
        else
            col = win->diff_col + 1;
        vertical = FALSE;
        break;
    default:
        return FALSE;
    }
    git_diff_cursor_to (win, row, col);
    if (!vertical)
        win->diff_want_col = win->diff_col;
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

void
git_diff_change (git_window_t *win, gboolean forward)
{
    if (win->merge_path != NULL)
        return;
    if (git_diff_split (win))
    {
        git_t *git = win->git;
        const int from = git_diff_row (win);
        GVariant *reply = git->host->service_call (
            git->host, "diffviewer", "change",
            g_variant_new_parsed ("{'id': <%t>, 'top': <%i>, 'forward': <%b>}", win->comparison,
                                  from, forward),
            NULL);

        if (reply != NULL)
        {
            const int next = g_variant_get_int32 (reply);

            // the lines above it show, as when the file is opened
            if (next >= 0)
            {
                win->diff_top = MAX (0, next - GIT_DIFF_CONTEXT);
                git_diff_cursor_to (win, next, 0);
                win->diff_want_col = 0;
                win->diff_change = next;
            }
            g_variant_unref (reply);
        }
    }
    else if (win->diff != NULL)
    {
        const int step = forward ? 1 : -1;

        for (int row = win->diff_top + step; row >= 0 && (guint) row < win->diff->len; row += step)
            if (g_str_has_prefix (g_ptr_array_index (win->diff, row), "@@ "))
            {
                win->diff_top = row;
                break;
            }
    }
    git_group_draw (win);
}

/* --------------------------------------------------------------------------------------------- */
/* An editor has @full_path open with edits not saved */

static gboolean
git_editor_has_edits (git_t *git, const char *full_path)
{
    GList *item;
    gboolean edits = FALSE;

    for (item = GROUP (git->host->host_data)->widgets; !edits && item != NULL; item = item->next)
        if (edit_widget_is_editor (item->data))
        {
            const WEditWindow *window = EDIT_WINDOW (item->data);

            if (window->klass->is_modified != NULL && window->klass->is_modified (window))
            {
                char *path = git->host->get_current_file (git->host, item->data);

                edits = g_strcmp0 (path, full_path) == 0;
                g_free (path);
            }
        }
    return edits;
}

/* --------------------------------------------------------------------------------------------- */
/* @full_path written here: the editors that have it open without edits read it again, at the
   same line; one with edits keeps them */

static void
git_editors_reload (git_t *git, const char *full_path)
{
    GList *item;

    for (item = GROUP (git->host->host_data)->widgets; item != NULL; item = item->next)
        if (edit_widget_is_editor (item->data))
        {
            WEdit *edit = (WEdit *) item->data;
            char *path = git->host->get_current_file (git->host, item->data);

            if (edit->modified == 0 && g_strcmp0 (path, full_path) == 0)
            {
                const long line = edit->buffer.curs_line;
                edit_arg_t arg;

                edit_arg_init (&arg, path, 0);
                if (edit_reload_line (edit, &arg))
                {
                    edit_move_to_line (edit, line);
                    widget_draw (WIDGET (edit));
                }
            }
            g_free (path);
        }
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
git_merge_unchanged (git_window_t *win, const char *full_path)
{
    git_t *git = win->git;
    GBytes *current = NULL;
    GBytes *sides[3] = { NULL, NULL, NULL };
    gboolean ok;
    guint i;

    if (!win->merge_can_save || !git_comparison_conflict (git, win->merge_path, sides))
        return FALSE;
    ok = TRUE;
    for (i = 0; i < G_N_ELEMENTS (sides); i++)
    {
        ok = ok && g_bytes_equal (sides[i], win->merge_index[i]);
        g_bytes_unref (sides[i]);
    }
    if (!ok || !git_merge_worktree (full_path, &current))
        return FALSE;
    ok = current == win->merge_worktree
        || (current != NULL && win->merge_worktree != NULL
            && g_bytes_equal (current, win->merge_worktree));
    g_clear_pointer (&current, g_bytes_unref);
    return ok && !git_editor_has_edits (git, full_path);
}

/* --------------------------------------------------------------------------------------------- */

static void
git_merge_save (git_window_t *win)
{
    git_t *git = win->git;
    GVariant *payload;
    GVariant *reply =
        git->host->service_call (git->host, "diffviewer", "result",
                                 g_variant_new_parsed ("{'id': <%t>}", win->comparison), NULL);
    guint conflicts;
    char *path;

    if (reply == NULL)
        return;
    g_variant_get (reply, "(@ayu)", &payload, &conflicts);
    g_variant_unref (reply);
    path = g_build_filename (git->root, win->merge_path, (char *) NULL);
    if (conflicts != 0)
        git->host->message (git->host, D_NORMAL, _ ("Save merge"),
                            _ ("Resolve the remaining conflicts before saving."));
    else if (!git_merge_unchanged (win, path))
        git->host->message (
            git->host, D_ERROR, _ ("Save merge"),
            _ ("The index or working file changed, or the editor has unsaved edits."));
    else
    {
        GError *error = NULL;
        gsize len;
        const char *text = g_variant_get_fixed_array (payload, &len, sizeof (guint8));

        if (g_file_set_contents (path, text != NULL ? text : "", (gssize) len, &error))
        {
            git_editors_reload (git, path);
            GVariant *saved = git->host->service_call (
                git->host, "diffviewer", "saved",
                g_variant_new_parsed ("{'id': <%t>}", win->comparison), NULL);

            char *merged = g_strdup (win->merge_path);

            g_clear_pointer (&saved, g_variant_unref);
            g_clear_pointer (&win->merge_worktree, g_bytes_unref);
            win->merge_worktree = g_bytes_new (text, len);
            win->merge_dirty = FALSE;
            // back to the file in the list, where Space stages it
            win->in_diff = FALSE;
            git_read_status (git);
            g_free (win->hint);
            win->hint = g_strdup_printf (_ ("%s saved. Space stages it"), merged);
            if (!git_window_select_path (win, merged))
                git_group_draw (win);
            git_window_buttonbar (win);
            g_free (merged);
        }
        else
        {
            git->host->message (git->host, D_ERROR, _ ("Save merge"), error->message);
            g_error_free (error);
        }
    }
    g_free (path);
    g_variant_unref (payload);
}

/* --------------------------------------------------------------------------------------------- */
/* @file made of @len bytes of @data, all or nothing: they go to a file beside it that then takes
   its place, with its mode */

static gboolean
git_write_replace (const char *file, const char *data, gsize len, GError **error)
{
    struct stat st;
    char *dir, *tmp;
    int fd, err = 0;

    if (g_lstat (file, &st) != 0)
        err = errno;
    else if (!S_ISREG (st.st_mode))
        err = EINVAL;
    if (err != 0)
    {
        g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (err), "%s: %s", file,
                     g_strerror (err));
        return FALSE;
    }
    dir = g_path_get_dirname (file);
    tmp = g_build_filename (dir, ".bluerig-XXXXXX", (char *) NULL);
    g_free (dir);
    fd = g_mkstemp_full (tmp, O_WRONLY, (int) (st.st_mode & 07777));
    if (fd < 0)
        err = errno;
    else if (fchmod (fd, st.st_mode & 07777) != 0)
        err = errno;
    while (err == 0 && len > 0)
    {
        const ssize_t n = write (fd, data, len);

        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            err = n < 0 ? errno : EIO;
        else
        {
            data += n;
            len -= (gsize) n;
        }
    }
    if (err == 0 && fsync (fd) != 0)
        err = errno;
    if (fd >= 0 && close (fd) != 0 && err == 0)
        err = errno;
    if (err == 0 && rename (tmp, file) != 0)
        err = errno;
    if (err != 0)
    {
        if (fd >= 0)
            (void) unlink (tmp);
        g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (err), "%s: %s", file,
                     g_strerror (err));
    }
    g_free (tmp);
    return err == 0;
}

/* --------------------------------------------------------------------------------------------- */
/* @len bytes of @data put into the index as @path, with the mode it has there */

static gboolean
git_stage_text (git_t *git, const char *path, const char *data, gsize len)
{
    char *entry, *mode, *tmp = NULL, *sha = NULL;
    int fd;
    gboolean ok = FALSE;

    entry = git_capture (git->root, NULL, "--literal-pathspecs", "ls-files", "-s", "--", path,
                         (char *) NULL);
    mode = g_strndup (entry, strcspn (entry, " "));
    fd = g_file_open_tmp ("bluerig-stage-XXXXXX", &tmp, NULL);
    if (strlen (mode) == 6 && fd >= 0)
    {
        char *path_option = g_strconcat ("--path=", path, (char *) NULL);

        ok = write (fd, data, len) == (ssize_t) len;
        // the filters of the file, as git add has them
        if (ok)
            sha = g_strstrip (git_capture (git->root, NULL, "hash-object", "-w", path_option, "--",
                                           tmp, (char *) NULL));
        ok = ok && sha != NULL && strlen (sha) >= 40
            && strspn (sha, "0123456789abcdef") == strlen (sha);
        g_free (path_option);
    }
    if (fd >= 0)
        close (fd);
    if (tmp != NULL)
        (void) unlink (tmp);
    if (ok)
        ok = git_do (git, _ ("Stage"), "update-index", "--cacheinfo", mode, sha, path,
                     (char *) NULL);
    else
        git->host->message (git->host, D_ERROR, _ ("Stage"), _ ("The change cannot be staged."));
    g_free (entry);
    g_free (mode);
    g_free (tmp);
    g_free (sha);
    return ok;
}

/* --------------------------------------------------------------------------------------------- */
/* F5 and Shift-F5 in the diff of a file not staged: the change of the cursor copied from the file
   into the index (@stage), or from the index back into the file. A file that is one change, new,
   deleted or a link, is staged or discarded whole. */

static void
git_diff_take (git_window_t *win, gboolean stage)
{
    git_t *git = win->git;
    const git_change_t *c = git_list_change (win, GIT_LIST_UNSTAGED);
    char *path, *file, *of;
    GBytes *index, *disk;
    GVariant *reply, *bytes;
    const char *data;
    gsize len;
    int start, top;
    gboolean same, ok;

    if (win->tab != GIT_TAB_STATUS || win->list != GIT_LIST_UNSTAGED || c == NULL
        || win->merge_path != NULL || !git_diff_split (win))
        return;
    if (win->take_side[0] == NULL)
    {
        if (stage)
            git_stage (win, FALSE);
        else
            git_discard (win);
        return;
    }
    path = g_strdup (c->path);
    file = g_build_filename (git->root, path, (char *) NULL);

    // what the diff shows must be what is there: a change taken over another would lose it
    index = git_comparison_blob (git, "", path, TRUE);
    disk = git_comparison_disk (git, path);
    same = index != NULL && disk != NULL && g_bytes_equal (index, win->take_side[0])
        && g_bytes_equal (disk, win->take_side[1]) && !git_editor_has_edits (git, file);
    g_clear_pointer (&index, g_bytes_unref);
    g_clear_pointer (&disk, g_bytes_unref);
    if (!same)
    {
        git->host->message (
            git->host, D_ERROR, _ ("Copy"),
            _ ("The file or the index has changed,\nor the editor has unsaved edits.\n"
               "The diff is read again."));
        git_window_reload (win);
        g_free (path);
        g_free (file);
        return;
    }

    reply = git->host->service_call (git->host, "diffviewer", "take",
                                     g_variant_new_parsed ("{'id': <%t>, 'row': <%i>, 'to': <%i>}",
                                                           win->comparison, git_diff_row (win),
                                                           stage ? 0 : 1),
                                     NULL);
    if (reply == NULL)
    {
        // not on a change
        g_free (path);
        g_free (file);
        return;
    }
    g_variant_get (reply, "(@ayi)", &bytes, &start);
    g_variant_unref (reply);
    data = g_variant_get_fixed_array (bytes, &len, sizeof (guint8));

    if (stage)
        ok = git_stage_text (git, path, data, len);
    else
    {
        char *question = g_strdup_printf (_ ("Copy the lines of the index into %s?"), path);

        ok = query_dialog (_ ("Copy"), question, D_ERROR, 2, _ ("&Yes"), _ ("&No")) == 0;
        g_free (question);
        if (ok)
        {
            GError *error = NULL;

            ok = git_write_replace (file, data != NULL ? data : "", len, &error);
            if (ok)
                git_editors_reload (git, file);
            else
            {
                git->host->message (git->host, D_ERROR, _ ("Copy"), error->message);
                g_error_free (error);
            }
        }
    }
    g_variant_unref (bytes);

    if (ok)
    {
        // the same file again: at the change that comes next, where this one was
        of = g_strdup (win->diff_of);
        top = win->diff_top;
        git_window_reload_after_change (win);
        if (win->comparison != 0 && g_strcmp0 (of, win->diff_of) == 0)
        {
            win->diff_top = MIN (top, MAX (0, (int) win->comparison_rows - 1));
            git_diff_cursor_to (win, MAX (0, start - 1), 0);
            win->diff_change = -1;
            git_diff_change (win, TRUE);
            // none below it: the one above
            if (win->diff_change < 0)
                git_diff_change (win, FALSE);
        }
        g_free (of);
    }
    g_free (path);
    g_free (file);
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
git_merge_key (git_window_t *win, int key)
{
    git_t *git = win->git;
    GVariant *reply;

    if (!win->in_diff || win->merge_path == NULL)
        return FALSE;
    switch (key)
    {
    case KEY_F (2):
        git_merge_save (win);
        return TRUE;
    case KEY_F (5):
    case KEY_F (6):
    case KEY_F (15):
    case KEY_F (16):
        reply = git->host->service_call (
            git->host, "diffviewer", "choose",
            g_variant_new_parsed ("{'id': <%t>, 'row': <%i>, 'right': <%b>, 'add': <%b>}",
                                  win->comparison, win->diff_top,
                                  key == KEY_F (6) || key == KEY_F (16),
                                  key == KEY_F (5) || key == KEY_F (6)),
            NULL);
        if (reply != NULL)
        {
            g_variant_get (reply, "(ub)", &win->comparison_rows, &win->merge_dirty);
            g_variant_unref (reply);
        }
        break;
    case ']':
    case '[':
    case '\n':
    case KEY_ENTER:
    case 'n':
    case 'p':
        reply = git->host->service_call (
            git->host, "diffviewer", "conflict",
            g_variant_new_parsed ("{'id': <%t>, 'row': <%i>, 'forward': <%b>}", win->comparison,
                                  win->diff_top, key != '[' && key != 'p'),
            NULL);
        if (reply != NULL)
        {
            win->diff_top = g_variant_get_int32 (reply);
            win->diff_change = -1;
            g_variant_unref (reply);
        }
        break;
    case KEY_F (7):
    case KEY_F (17):
    case '/':
        git_comparison_find (win, key != KEY_F (17));
        break;
    case KEY_F (3):
    case KEY_F (4):
    case KEY_F (8):
        // the keys of the list do nothing here
        return TRUE;
    default:
        return FALSE;
    }
    git_group_draw (win);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

static void git_show_worktree_file (void *data);

/* --------------------------------------------------------------------------------------------- */

static void
git_diff_mark_send (git_window_t *win)
{
    git_t *git = win->git;
    GVariant *reply = git->host->service_call (
        git->host, "diffviewer", "mark",
        g_variant_new_parsed ("{'id': <%t>, 'side': <%i>, 'from': <%i>, 'from_col': <%i>, "
                              "'to': <%i>, 'to_col': <%i>}",
                              win->comparison, win->diff_marked ? win->mark_side : -1,
                              win->mark_from, win->mark_from_col, win->mark_to, win->mark_to_col),
        NULL);

    g_clear_pointer (&reply, g_variant_unref);
}

/* --------------------------------------------------------------------------------------------- */

static void
git_diff_unmark (git_window_t *win)
{
    win->mark_pressed = FALSE;
    if (!win->diff_marked)
        return;
    win->diff_marked = FALSE;
    git_diff_mark_send (win);
    git_group_draw (win);
}

/* --------------------------------------------------------------------------------------------- */
/* The mark from where it starts, or from the row @row and the column @col when there is none
   yet, to the cursor */

static void
git_diff_mark_to_cursor (git_window_t *win, int row, int col)
{
    if (win->comparison_rows == 0)
        return;
    if (!win->diff_marked)
    {
        win->diff_marked = TRUE;
        win->mark_from = row;
        win->mark_from_col = col;
    }
    win->mark_side = win->diff_side;
    win->mark_to = win->diff_cursor;
    win->mark_to_col = win->diff_col;
    git_diff_mark_send (win);
    git_group_draw (win);
}

/* --------------------------------------------------------------------------------------------- */

static void
git_diff_copy (git_window_t *win)
{
    git_t *git = win->git;
    GVariant *reply;

    if (!win->diff_marked)
        return;
    reply = git->host->service_call (git->host, "diffviewer", "marked",
                                     g_variant_new_parsed ("{'id': <%t>}", win->comparison), NULL);
    if (reply != NULL)
    {
        const char *text = g_variant_get_bytestring (reply);

        if (*text != '\0')
        {
            mc_event_raise (MCEVENT_GROUP_CORE, "clipboard_text_to_file", (gpointer) text);
            mc_event_raise (MCEVENT_GROUP_CORE, "clipboard_file_to_ext_clip", NULL);
        }
        g_variant_unref (reply);
    }
    git_diff_unmark (win);
}

/* --------------------------------------------------------------------------------------------- */
/* The keys that mark text of a side of a split diff and copy it, like those of the editor: Shift
   and a key that moves the cursor, Ctrl-Ins; any other leaves nothing marked */

static gboolean
git_diff_mark_key (git_window_t *win, int key)
{
    const int row = win->diff_cursor, col = win->diff_col;

    if (!git_diff_split (win))
        return FALSE;
    switch (key)
    {
    case '\t':
        // from one side to the other, what is marked left as it is
        win->diff_side = 1 - win->diff_side;
        win->mark_pressed = FALSE;
        git_diff_cursor_to (win, win->diff_cursor, win->diff_want_col);
        git_group_draw (win);
        git_window_buttonbar (win);
        return TRUE;
    case KEY_M_SHIFT | KEY_UP:
    case KEY_M_SHIFT | KEY_DOWN:
    case KEY_M_SHIFT | KEY_PPAGE:
    case KEY_M_SHIFT | KEY_NPAGE:
    case KEY_M_SHIFT | KEY_LEFT:
    case KEY_M_SHIFT | KEY_RIGHT:
    case KEY_M_SHIFT | KEY_HOME:
    case KEY_M_SHIFT | KEY_END:
        // on another side the mark starts again
        if (win->diff_marked && win->mark_side != win->diff_side)
            win->diff_marked = FALSE;
        if (!git_diff_cursor_key (win, key & ~KEY_M_SHIFT))
            return FALSE;
        git_diff_mark_to_cursor (win, row, col);
        return TRUE;
    case KEY_M_CTRL | KEY_IC:
    case XCTRL ('c'):
        git_diff_copy (win);
        return TRUE;
    case ESC_CHAR:
        if (!win->diff_marked)
            return FALSE;
        git_diff_unmark (win);
        return TRUE;
    default:
        git_diff_unmark (win);
        return FALSE;
    }
}

/* --------------------------------------------------------------------------------------------- */
/* The keys of a diff of two sides, the same in the window Git and in Project */
static gboolean
git_diff_key (git_window_t *win, int key)
{
    if (!win->in_diff || win->merge_path != NULL)
        return FALSE;
    if (git_diff_mark_key (win, key))
        return TRUE;
    switch (key)
    {
    case '\n':
    case KEY_ENTER:
    case 'n':
    case 'p':
    case KEY_BACKSPACE:
        git_diff_change (win, key != 'p' && key != KEY_BACKSPACE);
        return TRUE;
    case KEY_F (7):
    case KEY_F (17):
    case '/':
        if (git_diff_split (win))
        {
            git_comparison_find (win, key != KEY_F (17));
            git_group_draw (win);
        }
        return TRUE;
    case KEY_F (4):
        // in Project the file, at the line of the diff, a commit's as it is now
        if (win->project_dock != 0)
            win->git->host->call_later (win->git->host, git_show_worktree_file, win->git);
        else
            git_edit_file (win);
        return TRUE;
    case KEY_F (5):
    case KEY_F (15):
        // as in mcdiff: from the side of the cursor to the other one, Shift-F5 the other way;
        // the left side is the index
        git_diff_take (win, (key == KEY_F (5)) == (win->diff_side == 1));
        return TRUE;
    case KEY_F (2):
    case KEY_F (3):
    case KEY_F (6):
    case KEY_F (8):
        // the keys of the list do nothing here: the bar does not show them
        return TRUE;
    default:
        return FALSE;
    }
}

/* --------------------------------------------------------------------------------------------- */

static void
git_project_select_file (git_window_t *win)
{
    git_t *git = win->git;
    const git_change_t *change;
    GVariant *reply;
    char *file;

    if (win->project_dock == 0 || win->tab != GIT_TAB_STATUS || win->in_diff
        || git->host->service_call == NULL)
        return;
    change = git_list_change (win, win->list);
    if (change == NULL)
        return;

    file = g_build_filename (git->root, change->path, (char *) NULL);
    reply = git->host->service_call (git->host, "project", "select-git-file",
                                     g_variant_new_parsed ("{'file': <%@ay>, 'project-dock': <%t>}",
                                                           g_variant_new_bytestring (file),
                                                           (guint64) win->project_dock),
                                     NULL);
    g_clear_pointer (&reply, g_variant_unref);
    g_free (file);
}

/* --------------------------------------------------------------------------------------------- */
/* Close an empty Project diff and return focus to the file */

static gboolean
git_diff_set_aside (git_window_t *win)
{
    if (win->project_dock == 0 || win->diff_of != NULL || !git_pane_shown (win, GIT_PANE_DIFF))
        return FALSE;
    git_window_background (win, win->git->host->window_top_file (win->git->host));
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */
/* A key of the list that puts another diff in the place of the one shown: the cursor moved, a
   commit opened or closed, another tab, a file staged or discarded */

static gboolean
git_list_key_moves_diff (int key)
{
    switch (key)
    {
    case KEY_UP:
    case KEY_DOWN:
    case KEY_PPAGE:
    case KEY_NPAGE:
    case KEY_HOME:
    case KEY_END:
    case KEY_LEFT:
    case KEY_BACKSPACE:
    case '\n':
    case KEY_ENTER:
    case ' ':
    case KEY_IC:
    case '1':
    case '2':
    case '3':
    case 'a':
    case 'd':
    case KEY_DC:
    case KEY_F (8):
        return TRUE;
    default:
        return FALSE;
    }
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
git_window_key (git_window_t *win, int key)
{
    git_t *git = win->git;
    const int list = git_list_of_tab (win);
    git_cursor_t *c = &win->cursor[list];
    int last = git_list_len (win, list) - 1;
    const int body = git_body_lines (win);

    if (win->hint != NULL)
    {
        g_clear_pointer (&win->hint, g_free);
        if (win->pane[GIT_PANE_LIST] != NULL)
            widget_draw (WIDGET (win->pane[GIT_PANE_LIST]));
    }
    if (git_merge_key (win, key) || git_diff_key (win, key))
        return TRUE;
    if (win->merge_dirty
        && (key == ESC_CHAR || key == '\t' || key == XCTRL ('r')
            || (!win->in_diff && git_list_key_moves_diff (key)))
        && !git_merge_discard_draft (win))
        return TRUE;
    if (win->in_diff && key == ESC_CHAR)
    {
        win->in_diff = FALSE;
        git_diff_update (win);
        git_group_draw (win);
        return TRUE;
    }

    switch (key)
    {
    case KEY_F (1):
        git_help ();
        return TRUE;
    case KEY_F (10):
        git_group_close (win);
        return TRUE;
    case '1':
        git_window_tab (win, GIT_TAB_STATUS);
        return TRUE;
    case '2':
        git_window_tab (win, GIT_TAB_LOG);
        return TRUE;
    case '3':
        git_window_tab (win, GIT_TAB_GRAPH);
        return TRUE;
    case 'b':
    case KEY_F (17):
        git_branches (win);
        return TRUE;
    case 'v':
        if (win->tab != GIT_TAB_GRAPH)
            return FALSE;
        git_graph_choose_refs (win);
        return TRUE;
    case KEY_F (5):
    case XCTRL ('r'):
        git_window_reread (win);
        return TRUE;
    case KEY_F (6):
        git_remote (win, "push");
        return TRUE;
    case KEY_F (7):
        git_remote (win, "pull");
        return TRUE;
    case KEY_F (15):
        git_remote (win, "fetch");
        return TRUE;
    case '\t':
    {
        // the next window on the screen: the changes, the staged ones, the diff
        const git_pane_t *now = git_focus_pane_shown (win);
        int role = now != NULL ? now->role : GIT_PANE_DIFF;
        int n;

        for (n = 0; n < GIT_PANE_COUNT; n++)
        {
            role = (role + 1) % GIT_PANE_COUNT;
            if (git_pane_shown (win, role))
                break;
        }
        win->in_diff = role == GIT_PANE_DIFF;
        if (role == GIT_PANE_STAGED)
            win->list = GIT_LIST_STAGED;
        else if (role == GIT_PANE_LIST && win->tab == GIT_TAB_STATUS)
            win->list = GIT_LIST_UNSTAGED;
        git_diff_update (win);
        git_group_draw (win);
    }
        return TRUE;
    case ESC_CHAR:
        if (list == GIT_LIST_FILES)
            git_close_commit (git);
        else if (win->project_dock != 0 && git_docked_window (win, win->project_dock) != NULL)
        {
            // in Project the window stays, the tree has the keys again
            widget_select (WIDGET (git_docked_window (win, win->project_dock)));
            return TRUE;
        }
        else
        {
            git_group_close (win);
            return TRUE;
        }
        git_diff_update (win);
        git_group_draw (win);
        return TRUE;
    default:
        break;
    }

    // a split diff has a cursor that goes over its text
    if (win->in_diff && git_diff_free_cursor (win) && git_diff_cursor_key (win, key))
    {
        git_group_draw (win);
        return TRUE;
    }
    if (win->in_diff)
    {
        const int total = git_diff_count (win);
        const int bottom = MAX (0, total - body);

        switch (key)
        {
        case XCTRL ('s'):
            if (git_diff_split (win) && win->merge_path == NULL)
            {
                const int top = win->diff_top, left = win->diff_left;
                const gboolean enabled =
                    mc_config_get_bool (mc_global.main_config, "DiffView", "syntax", TRUE);

                mc_config_set_bool (mc_global.main_config, "DiffView", "syntax", !enabled);
                g_clear_pointer (&win->diff_of, g_free);
                git_diff_update (win);
                win->diff_top = top;
                win->diff_left = left;
            }
            break;
        case KEY_UP:
            win->diff_top = MAX (0, win->diff_top - 1);
            break;
        case KEY_DOWN:
            win->diff_top = MIN (MAX (bottom, win->diff_top), win->diff_top + 1);
            break;
        case KEY_PPAGE:
            win->diff_top = MAX (0, win->diff_top - body);
            break;
        case KEY_NPAGE:
        case ' ':
            win->diff_top = MIN (MAX (bottom, win->diff_top), win->diff_top + body);
            break;
        case KEY_HOME:
            win->diff_top = 0;
            win->diff_left = 0;
            break;
        case KEY_END:
            win->diff_top = bottom;
            break;
        case KEY_RIGHT:
            win->diff_left = MIN (win->diff_left + 8, MAX (0, git_diff_columns (win) - 1));
            break;
        case KEY_LEFT:
            win->diff_left = MAX (0, win->diff_left - 8);
            break;
        default:
            return FALSE;
        }
        git_group_draw (win);
        return TRUE;
    }

    // at the last commit read, the next ones: on the way down to it, and End at it again
    if ((list == GIT_LIST_COMMITS || list == GIT_LIST_GRAPH)
        && ((key == KEY_DOWN && c->selected >= last)
            || (key == KEY_NPAGE && c->selected + git_list_rows (win, list) > last)
            || (key == KEY_END && c->selected >= last))
        && git_list_more (win, list))
        last = git_list_len (win, list) - 1;

    switch (key)
    {
    case KEY_UP:
        if (c->selected == 0 && list == GIT_LIST_STAGED)
            win->list = GIT_LIST_UNSTAGED;
        c->selected = MAX (0, c->selected - 1);
        break;
    case KEY_DOWN:
        if (c->selected >= last && list == GIT_LIST_UNSTAGED && git->staged->len != 0)
            win->list = GIT_LIST_STAGED;
        c->selected = MIN (MAX (last, 0), c->selected + 1);
        break;
    case KEY_PPAGE:
        c->selected = MAX (0, c->selected - git_list_rows (win, list));
        break;
    case KEY_NPAGE:
        c->selected = MIN (MAX (last, 0), c->selected + git_list_rows (win, list));
        break;
    case KEY_HOME:
        c->selected = 0;
        break;
    case KEY_END:
        c->selected = MAX (last, 0);
        break;
    case KEY_RIGHT:
        // an empty list has no diff to go into
        win->in_diff = last >= 0;
        break;
    case KEY_LEFT:
    case KEY_BACKSPACE:
        if (list != GIT_LIST_FILES)
            return FALSE;
        git_close_commit (git);
        break;
    case KEY_IC:
        if (list != GIT_LIST_UNSTAGED && list != GIT_LIST_STAGED)
            return FALSE;
        MC_FALLTHROUGH;
    case '\n':
    case KEY_ENTER:
    case ' ':
        if (list == GIT_LIST_UNSTAGED || list == GIT_LIST_STAGED)
        {
            if (key == ' ' || key == KEY_IC)
            {
                git_stage (win, FALSE);
                return TRUE;
            }
            if (git_list_change (win, list) != NULL)
                win->in_diff = TRUE;
            break;
        }
        if ((list == GIT_LIST_COMMITS || list == GIT_LIST_GRAPH) && git_list_commit (win) != NULL)
        {
            git_open_commit (git, git_list_commit (win));
            if (git_history_expanded (win))
                win->cursor[GIT_LIST_FILES] = win->cursor[GIT_LIST_COMMITS];
            else
            {
                win->cursor[GIT_LIST_FILES].selected = 0;
                win->cursor[GIT_LIST_FILES].top = 0;
            }
        }
        else if (list == GIT_LIST_FILES && git_history_expanded (win)
                 && git_history_commit_index (win, c->selected) >= 0)
        {
            const int index = git_history_commit_index (win, c->selected);
            git_commit_t *commit = g_ptr_array_index (git->commits, index);

            win->cursor[GIT_LIST_COMMITS].selected = index;
            if (commit == git->commit)
                git_close_commit (git);
            else
            {
                git_open_commit (git, commit);
                c->selected = index;
            }
        }
        else if (list == GIT_LIST_FILES && key != ' ')
            win->in_diff = TRUE;
        break;
    case 'a':
        if (list != GIT_LIST_UNSTAGED && list != GIT_LIST_STAGED)
            return FALSE;
        git_stage (win, TRUE);
        return TRUE;
    case 'd':
    case KEY_DC:
    case KEY_F (8):
        git_discard (win);
        return TRUE;
    case 'c':
    case KEY_F (2):
        if (win->tab != GIT_TAB_STATUS)
            return FALSE;
        // to the message of the commit at the top left; its F2 commits
        git_message_start (git, GIT_MSG_COMMIT, NULL);
        return TRUE;
    case 'A':
    case KEY_F (3):
        if (win->tab != GIT_TAB_STATUS)
            return FALSE;
        git_commit (git, TRUE);
        return TRUE;
    case 'r':
    case 'e':
    case KEY_F (4):
        if (win->tab == GIT_TAB_STATUS || (list == GIT_LIST_FILES && key == 'e'))
            git_edit_file (win);
        else if (key != 'e')
        {
            git_commit_t *commit = list == GIT_LIST_FILES ? git->commit : git_list_commit (win);

            if (commit != NULL)
            {
                if (win->tab == GIT_TAB_GRAPH
                    && !git_succeeds (git->root, "merge-base", "--is-ancestor", commit->sha, "HEAD",
                                      (char *) NULL))
                {
                    git->host->message (git->host, D_NORMAL, _ ("Reword"),
                                        _ ("This commit is not on the current branch."));
                    return TRUE;
                }
                git_message_start (git, GIT_MSG_REWORD, commit);
            }
        }
        return TRUE;
    default:
        return FALSE;
    }
    if (list == GIT_LIST_GRAPH)
        git_graph_cursor_skip (win, key == KEY_UP || key == KEY_PPAGE ? -1 : 1);
    git_cursor_show (win, git_list_of_tab (win));
    // the tree of Project follows the cursor, as the cursor follows the tree
    git_project_select_file (win);
    // into the diff: its window comes back, set aside when Git opened under the tree
    if (win->in_diff && win->pane[GIT_PANE_DIFF] != NULL && !git_pane_shown (win, GIT_PANE_DIFF))
    {
        win->hidden[GIT_PANE_DIFF] = FALSE;
        git_group_arrange (win);
    }
    git_diff_update (win);
    if (git_diff_set_aside (win))
        return TRUE;
    git_group_draw (win);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */
/* A window of the group has the focus: the list or the diff it shows has the keys */
static void
git_pane_focused (git_pane_t *pane)
{
    git_window_t *win = pane->group;
    // from another window of the editor, not from one of the group a moment ago: the files saved
    // there show
    const gboolean from_outside = g_get_monotonic_time () - win->unfocused > G_USEC_PER_SEC / 5;

    win->taking_focus = TRUE;
    if (!win->moving_focus)
        switch (pane->role)
        {
        case GIT_PANE_LIST:
            win->in_diff = FALSE;
            if (win->tab == GIT_TAB_STATUS)
                win->list = GIT_LIST_UNSTAGED;
            break;
        case GIT_PANE_STAGED:
            win->in_diff = FALSE;
            win->list = GIT_LIST_STAGED;
            if (win->tab != GIT_TAB_STATUS)
            {
                win->tab = GIT_TAB_STATUS;
                g_clear_pointer (&win->diff_of, g_free);
            }
            break;
        default:
            win->in_diff = TRUE;
            break;
        }
    if (from_outside && !win->moving_focus)
        git_window_reload (win);
    else
    {
        git_diff_update (win);
        git_group_draw (win);
    }
    win->taking_focus = FALSE;
    git_window_buttonbar (win);
}

/* --------------------------------------------------------------------------------------------- */

static cb_ret_t
git_pane_callback (Widget *w, Widget *sender, widget_msg_t msg, int parm, void *data)
{
    git_pane_t *pane = (git_pane_t *) w;
    git_window_t *win = pane->group;

    switch (msg)
    {
    case MSG_DRAW:
        git_pane_draw (pane);
        return MSG_HANDLED;
    case MSG_FOCUS:
        if (win != NULL && win->git != NULL)
            git_pane_focused (pane);
        else
            git_pane_draw (pane);
        return MSG_HANDLED;
    case MSG_UNFOCUS:
        if (win != NULL)
            win->unfocused = g_get_monotonic_time ();
        git_pane_draw (pane);
        return MSG_HANDLED;
    case MSG_NOTIFY:
        // WTabset tells of another tab, chosen by a click or a key
        if (pane->tabs != NULL && sender == WIDGET (pane->tabs))
        {
            if (win != NULL && win->git != NULL && parm != win->tab)
            {
                git_window_tab (win, parm);
                win->in_diff = FALSE;
                git_group_draw (win);
            }
            return MSG_HANDLED;
        }
        return group_default_callback (w, sender, msg, parm, data);
    case MSG_KEY:
        return win != NULL && win->git != NULL && git_window_key (win, parm) ? MSG_HANDLED
                                                                             : MSG_NOT_HANDLED;
    case MSG_ACTION:
        // a button of the bar, the key it stands for
        if (win != NULL && win->git != NULL && sender != NULL
            && sender == WIDGET (buttonbar_find (DIALOG (w->owner))))
            return git_window_key (win, parm) ? MSG_HANDLED : MSG_NOT_HANDLED;
        if (parm == CK_Close)
        {
            (void) git_pane_close (&pane->window);
            return MSG_HANDLED;
        }
        return MSG_NOT_HANDLED;
    case MSG_CURSOR:
        if (win != NULL && pane->role != GIT_PANE_DIFF)
        {
            const int list = pane->role == GIT_PANE_STAGED ? GIT_LIST_STAGED
                : win->tab == GIT_TAB_STATUS               ? GIT_LIST_UNSTAGED
                                                           : git_list_of_tab (win);
            const git_cursor_t *c = &win->cursor[list];

            if (win->tab == GIT_TAB_STATUS && git_list_len (win, list) == 0)
                widget_gotoyx (w, pane->role == GIT_PANE_STAGED ? 0 : 1, 2);
            else
                widget_gotoyx (w, (pane->role == GIT_PANE_LIST ? 2 : 1) + c->selected - c->top, 1);
        }
        else if (win != NULL && git_diff_split (win))
        {
            const WRect area = git_diff_visible_area (w);

            const int col = git_diff_free_cursor (win)
                ? git_diff_cells (win, win->diff_side, win->diff_cursor, win->diff_left,
                                  win->diff_col)
                : 0;

            tty_gotoyx (area.y + 1 + git_diff_row (win) - win->diff_top,
                        area.x + (win->diff_side == 0 ? 0 : area.cols / 2) + 1
                            + git_diff_gutter (win) + col);
        }
        else
            widget_gotoyx (w, 1, 1);
        return MSG_HANDLED;
    case MSG_DESTROY:
        if (win != NULL)
        {
            int i;
            gboolean left = FALSE;

            win->pane[pane->role] = NULL;
            for (i = 0; i < GIT_PANE_COUNT; i++)
                left = left || win->pane[i] != NULL;
            // the last window of the group takes the group with it
            if (!left)
            {
                if (win->git != NULL)
                    win->git->win = NULL;
                if (win->diff != NULL)
                    g_ptr_array_free (win->diff, TRUE);
                git_comparison_clear (win);
                g_free (win->hint);
                g_free (win->diff_of);
                g_free (win->diff_title);
                g_free (win);
            }
        }
        return group_default_callback (w, sender, msg, parm, data);
    default:
        return group_default_callback (w, sender, msg, parm, data);
    }
}

/* --------------------------------------------------------------------------------------------- */

/* The mouse on a split diff puts the cursor where it is and marks the text it is drawn over on
   one side, as in the editor; a double click marks a line.  TRUE when that is all it does */

static gboolean
git_diff_mouse (git_window_t *win, const Widget *w, mouse_msg_t msg, const mouse_event_t *event)
{
    const WRect area = git_diff_visible_area (w);
    const int y = w->rect.y + event->y, x = w->rect.x + event->x;
    const int side = x < area.x + area.cols / 2 ? 0 : 1;
    int row = win->diff_top + y - area.y - 1;
    int text_x, col;

    if (!git_diff_free_cursor (win))
        return FALSE;
    // the text of a side starts after its frame, the numbers of the lines and the symbols
    text_x = area.x + (side == 0 ? 0 : area.cols / 2) + 1 + git_diff_gutter (win);
    col = git_diff_column_at (win, side, row, win->diff_left, MAX (0, x - text_x));
    switch (msg)
    {
    case MSG_MOUSE_DOWN:
        git_diff_unmark (win);
        win->diff_side = side;
        git_window_buttonbar (win);
        win->mark_pressed = y > area.y && y < area.y + area.lines - 1;
        if (win->mark_pressed)
        {
            git_diff_cursor_to (win, row, col);
            win->diff_want_col = win->diff_col;
            win->mark_from = win->diff_cursor;
            win->mark_from_col = win->diff_col;
        }
        return FALSE;
    case MSG_MOUSE_DRAG:
        if (!win->mark_pressed)
            return TRUE;
        // over the frame the text goes by under the mouse
        if (y <= area.y)
            row = MAX (0, win->diff_top - 1);
        else if (y >= area.y + area.lines - 1)
            row = win->diff_top + git_body_lines (win);
        if (!win->diff_marked)
        {
            win->diff_marked = TRUE;
            win->mark_side = side;
        }
        git_diff_cursor_to (win, row, col);
        win->diff_want_col = win->diff_col;
        git_diff_mark_to_cursor (win, win->mark_from, win->mark_from_col);
        return TRUE;
    case MSG_MOUSE_UP:
        win->mark_pressed = FALSE;
        return TRUE;
    case MSG_MOUSE_CLICK:
        if (event->count != GPM_DOUBLE || y <= area.y || y >= area.y + area.lines - 1)
            return TRUE;
        git_diff_unmark (win);
        win->diff_side = side;
        git_diff_cursor_to (win, row, 0);
        git_diff_cursor_key (win, KEY_END);
        git_diff_mark_to_cursor (win, win->diff_cursor, 0);
        return TRUE;
    default:
        return FALSE;
    }
}

/* --------------------------------------------------------------------------------------------- */

static void
git_pane_mouse (Widget *w, mouse_msg_t msg, mouse_event_t *event)
{
    git_pane_t *pane = (git_pane_t *) w;
    git_window_t *win = pane->group;
    int list, index = -1;

    if (win == NULL || win->git == NULL)
        return;
    if (pane->role == GIT_PANE_DIFF && win->merge_path == NULL && git_diff_split (win)
        && git_diff_mouse (win, w, msg, event))
        return;
    list = pane->role == GIT_PANE_STAGED ? GIT_LIST_STAGED
        : win->tab == GIT_TAB_STATUS     ? GIT_LIST_UNSTAGED
                                         : git_list_of_tab (win);
    // the row of a list under the mouse
    if (pane->role == GIT_PANE_LIST && event->y >= 2)
        index = win->cursor[list].top + event->y - 2;
    else if (pane->role == GIT_PANE_STAGED && event->y >= 1)
        index = win->cursor[list].top + event->y - 1;

    switch (msg)
    {
    case MSG_MOUSE_DOWN:
        if (win->merge_dirty && pane->role != GIT_PANE_DIFF && index >= 0
            && index != win->cursor[list].selected && !git_merge_discard_draft (win))
            break;
        widget_select (w);
        if (win->project_dock != 0 && win->tab == GIT_TAB_STATUS && index >= 0)
        {
            // Clicking a status row switches the keyboard context back from the diff.
            win->in_diff = FALSE;
            win->list = list;
        }
        if (pane->role == GIT_PANE_LIST && event->y == 1 && win->refs_cols != 0
            && event->x >= win->refs_x && event->x < win->refs_x + win->refs_cols)
        {
            git_graph_choose_refs (win);
            break;
        }
        if (index >= 0 && index < git_list_len (win, list))
            win->cursor[list].selected = index;
        if (list == GIT_LIST_GRAPH)
            git_graph_cursor_skip (win, 1);
        git_diff_update (win);
        git_group_draw (win);
        break;
    case MSG_MOUSE_CLICK:
    {
        // single-click the commit marker to toggle its file list
        const gboolean commit_row = win->project_dock != 0 && win->tab == GIT_TAB_LOG
            && pane->role == GIT_PANE_LIST && event->x <= 2
            && (list == GIT_LIST_COMMITS
                || (list == GIT_LIST_FILES && git_history_expanded (win)
                    && git_history_commit_index (win, index) >= 0));

        if ((commit_row ? event->count != GPM_DOUBLE : event->count == GPM_DOUBLE) && index >= 0
            && index < git_list_len (win, list) && index == win->cursor[list].selected)
            (void) git_window_key (win, '\n');
        break;
    }
    case MSG_MOUSE_SCROLL_UP:
    case MSG_MOUSE_SCROLL_DOWN:
    {
        if (pane->role != GIT_PANE_DIFF && !git_merge_discard_draft (win))
            break;
        const int step = msg == MSG_MOUSE_SCROLL_UP ? -3 : 3;

        if (pane->role == GIT_PANE_DIFF)
        {
            const int total = git_diff_count (win);

            win->diff_top =
                CLAMP (win->diff_top + step, 0, MAX (win->diff_top, total - git_body_lines (win)));
        }
        else
        {
            git_cursor_t *c = &win->cursor[list];

            c->top = CLAMP (c->top + step, 0,
                            MAX (0, git_list_len (win, list) - git_list_rows (win, list)));
        }
        git_group_draw (win);
    }
    break;
    default:
        break;
    }
}

/* --------------------------------------------------------------------------------------------- */

static char *
git_pane_title_of (const WEditWindow *ew)
{
    const git_pane_t *pane = (const git_pane_t *) ew;
    const char *root =
        pane->group != NULL && pane->group->git != NULL && pane->group->git->root != NULL
        ? pane->group->git->root
        : "";

    switch (pane->role)
    {
    case GIT_PANE_LIST:
        return g_strdup_printf (_ ("Git %s"), root);
    case GIT_PANE_STAGED:
        return g_strdup_printf (_ ("Git staged %s"), root);
    default:
        return g_strdup_printf (_ ("Git diff %s"), root);
    }
}

/* --------------------------------------------------------------------------------------------- */

/* Line @line of @path in the commit @sha: the line it is in the work tree, by the hunks of the
   diff between them; -1 when the diff is cut short or git fails, the line then unknown */
static int
git_commit_line_now (git_t *git, const char *sha, const char *path, int line)
{
    // --text: a file marked -diff has hunks too, not "Binary files differ"
    const char *args[] = { "diff", "--no-color", "--no-ext-diff", "--text", "-U0", sha, "--",
                           path,   NULL };
    git_output_t out;
    int now = -1;

    if (git_run_limited (git->root, args, DIFFVIEWER_MAX_BYTES, &out) && out.status == 0
        && !out.truncated)
        now = git_hunks_map_line (out.out->str, line);
    git_output_clear (&out);
    return now;
}

/* --------------------------------------------------------------------------------------------- */

/* Translate between the saved file's line numbers and the aligned comparison rows. */
static int
git_diff_file_position (git_window_t *win, gboolean from_editor, int position)
{
    git_t *git = win->git;
    GVariant *reply;
    int mapped = -1;
    // a file of a commit: its line there, then where that line is now
    const gboolean of_commit = win->tab != GIT_TAB_STATUS && git->commit != NULL;

    if ((win->tab != GIT_TAB_STATUS && !(of_commit && !from_editor)) || win->comparison == 0
        || win->merge_path != NULL)
        return -1;
    if (win->list == GIT_LIST_STAGED)
    {
        const git_change_t *staged = git_list_change (win, GIT_LIST_STAGED);

        // Index line numbers only describe the editor's file when the work tree agrees.
        for (guint i = 0; staged != NULL && i < git->unstaged->len; i++)
        {
            const git_change_t *unstaged = g_ptr_array_index (git->unstaged, i);

            if (strcmp (staged->path, unstaged->path) == 0)
                return -1;
        }
    }
    reply =
        git->host->service_call (git->host, "diffviewer", "position",
                                 g_variant_new_parsed ("{'id': <%t>, %s: <%i>}", win->comparison,
                                                       from_editor ? "line" : "row", position),
                                 NULL);
    if (reply != NULL)
    {
        mapped = g_variant_get_int32 (reply);
        g_variant_unref (reply);
    }
    if (of_commit && mapped > 0)
    {
        const git_change_t *change = git_list_change (win, git_list_of_tab (win));

        mapped =
            change != NULL ? git_commit_line_now (git, git->commit->sha, change->path, mapped) : -1;
    }
    return mapped;
}

/* --------------------------------------------------------------------------------------------- */

static void
git_show_worktree_file (void *data)
{
    git_t *git = data;
    git_window_t *win = git->win;
    const git_change_t *change;
    char *file;

    if (win == NULL)
        return;
    change = git_list_change (win, git_list_of_tab (win));
    if (change == NULL)
        return;
    file = g_build_filename (git->root, change->path, (char *) NULL);
    if (g_file_test (file, G_FILE_TEST_IS_REGULAR))
    {
        const int line = git_diff_file_position (win, FALSE, git_diff_row (win));

        // the row of the cursor in the diff, the line on the same row of the editor
        const int row = MAX (0, git_diff_row (win) - win->diff_top);

        if (git->host->open_file (git->host, file) && line > 0)
        {
            WEdit *edit = git->host->window_current (git->host);

            if (edit != NULL && edit_widget_is_editor (CONST_WIDGET (edit)))
            {
                if (git->host->get_cursor_line (git->host, edit) != line)
                {
                    // Freeze an open selection before moving the cursor to the diff's line.
                    if (edit->mark2 == -1)
                        edit_mark_cmd (edit, FALSE);
                    (void) git->host->show_location (git->host, file, line);
                }
                edit = git->host->window_current (git->host);
                if (edit != NULL && edit_widget_is_editor (CONST_WIDGET (edit)))
                {
                    const int rows = MAX (1, CONST_WIDGET (edit)->rect.lines - 2);

                    edit_move_display (edit, MAX (0, line - 1 - MIN (row, rows - 1)));
                    edit->force |= REDRAW_PAGE;
                }
            }
        }
    }
    else
        git->host->message (git->host, D_NORMAL, _ ("Git"), _ ("The file is not there."));
    g_free (file);
}

/* --------------------------------------------------------------------------------------------- */

/* A click on the title: the tabs of the window of the list */
static gboolean
git_pane_title_click (WEditWindow *ew, int x, gboolean activate)
{
    git_pane_t *pane = (git_pane_t *) ew;
    git_window_t *win = pane->group;
    int tab;

    if (git_pane_has_editor_toggle (pane))
    {
        const int col = EDIT_WINDOW_GIT_TOGGLE_COL (WIDGET (ew)->rect.cols);

        if (x >= col && x < col + 3)
        {
            if (activate)
                win->git->host->call_later (win->git->host, git_show_worktree_file, win->git);
            return TRUE;
        }
    }
    if (win == NULL || win->git == NULL || pane->role != GIT_PANE_LIST || pane->tabs == NULL)
        return FALSE;
    tab = tabset_tab_at (pane->tabs, x - (WIDGET (pane->tabs)->rect.x - WIDGET (ew)->rect.x));
    if (tab < 0)
        return FALSE;
    if (activate)
    {
        git_window_tab (win, tab);
        // the list has the keys, of the tab chosen
        win->in_diff = FALSE;
        git_group_draw (win);
    }
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

/* A scrollbar moved: the list or the diff goes there */
static void
git_pane_scrolled (WEditWindow *ew, gboolean vertical, long pos)
{
    git_pane_t *pane = (git_pane_t *) ew;
    git_window_t *win = pane->group;

    if (win == NULL)
        return;
    if (pane->role == GIT_PANE_DIFF)
    {
        const int total = git_diff_count (win);

        if (vertical)
            win->diff_top = (int) CLAMP (pos, 0, MAX (0, total - git_body_lines (win)));
        else
            win->diff_left = (int) CLAMP (pos, 0, MAX (0, git_diff_columns (win) - 1));
    }
    else
    {
        const int list = pane->role == GIT_PANE_STAGED ? GIT_LIST_STAGED
            : win->tab == GIT_TAB_STATUS               ? GIT_LIST_UNSTAGED
                                                       : git_list_of_tab (win);

        win->cursor[list].top =
            (int) CLAMP (pos, 0, MAX (0, git_list_len (win, list) - git_list_rows (win, list)));
    }
    git_group_draw (win);
}

/* --------------------------------------------------------------------------------------------- */

/* the lists: a scrollbar down the right side */
static const edit_window_class_t git_pane_class = {
    .callback = git_pane_callback,
    .mouse_callback = git_pane_mouse,
    .get_title = git_pane_title_of,
    .close = git_pane_close,
    .min_lines = 3,
    .min_cols = 10,
    .vbar = TRUE,
    .scrolled = git_pane_scrolled,
    .title_click = git_pane_title_click,
};

/* the diff: one along the bottom too */
static const edit_window_class_t git_diff_pane_class = {
    .callback = git_pane_callback,
    .mouse_callback = git_pane_mouse,
    .get_title = git_pane_title_of,
    .close = git_pane_close,
    .min_lines = 3,
    .min_cols = 10,
    .vbar = TRUE,
    .hbar_x = 1,
    .scrolled = git_pane_scrolled,
    .title_click = git_pane_title_click,
};

/* --------------------------------------------------------------------------------------------- */

/* A window, a file window as well, at @r: not fullscreen, not filling the room of the docks */
static void
git_place (WEditWindow *ew, const WRect *r)
{
    Widget *w = WIDGET (ew);

    ew->fullscreen = 0;
    ew->dock_fill = 0;
    ew->room_fullscreen = 0;
    w->pos_flags = WPOS_KEEP_DEFAULT;
    if (!rects_are_equal (&w->rect, r))
    {
        WRect to = *r;

        widget_set_size_rect (w, &to);
    }
}

/* --------------------------------------------------------------------------------------------- */

static void
git_pane_new (git_window_t *win, int role, const WRect *r)
{
    git_pane_t *pane = g_new0 (git_pane_t, 1);

    edit_window_init (&pane->window, r,
                      role == GIT_PANE_DIFF ? &git_diff_pane_class : &git_pane_class);
    pane->window.fullscreen = 0;
    pane->group = win;
    pane->role = role;
    if (role == GIT_PANE_LIST)
    {
        // in the order of GIT_TAB_*, the key of each in front of its name
        const char *labels[] = { "1 Status", "2 Log", "3 Graph", NULL };

        pane->tabs = tabset_new (0, 2, MAX (1, r->cols - 4), labels);
        // drawn and clicked through the list: the keys stay with it
        widget_set_options (WIDGET (pane->tabs), WOP_SELECTABLE | WOP_WANT_HOTKEY, FALSE);
        tabset_set_transparent (pane->tabs, TRUE);
        tabset_set_gap (pane->tabs, 1);
        WIDGET (pane->tabs)->get_colors = git_tabs_colors;
        group_add_widget (GROUP (pane), pane->tabs);
    }
    win->pane[role] = pane;
    win->git->host->window_add (win->git->host, pane);
}

/* --------------------------------------------------------------------------------------------- */
/*** public functions ****************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* Run git in the work tree with @args; on failure say what git said, under @title */
gboolean
git_do_args (git_t *git, const char *title, const char *const *args)
{
    git_output_t o;
    gboolean ok;

    ok = git_run (git->root, args, NULL, &o) && o.status == 0;
    if (!ok)
    {
        char *why = git_output_error (&o);

        git->host->message (git->host, D_ERROR, title, why);
        g_free (why);
    }
    git_output_clear (&o);
    return ok;
}

/* --------------------------------------------------------------------------------------------- */

git_commit_t *
git_list_commit (const git_window_t *win)
{
    const int list = win->tab == GIT_TAB_GRAPH ? GIT_LIST_GRAPH : GIT_LIST_COMMITS;
    const GPtrArray *a = list == GIT_LIST_GRAPH ? win->git->graph_commits : win->git->commits;
    int index = win->cursor[list].selected;

    if (list == GIT_LIST_GRAPH)
        index = git_graph_commit_of_row (win->git, index);

    if (a == NULL || index < 0 || index >= (int) a->len)
        return NULL;
    return g_ptr_array_index (a, index);
}

/* --------------------------------------------------------------------------------------------- */

void
git_cursor_show (git_window_t *win, int list)
{
    git_cursor_t *c = &win->cursor[list];
    const int rows = git_list_rows (win, list);

    if (c->selected < c->top)
        c->top = c->selected;
    else if (c->selected >= c->top + rows)
        c->top = c->selected - rows + 1;
}

/* --------------------------------------------------------------------------------------------- */

void
git_colors (git_t *git)
{
    if (git->colors)
        return;
    git->color_add = mc_skin_color_on ("editor", "_default_", "green");
    git->color_del = mc_skin_color_on ("editor", "_default_", "red");
    git->color_hunk = mc_skin_color_on ("editor", "_default_", "cyan");
    git->color_sha = mc_skin_color_on ("editor", "_default_", "yellow");
    git->ahead = mc_skin_get ("git-graph", "ahead", "+");
    git->behind = mc_skin_get ("git-graph", "behind", "-");
    git->color_head = mc_skin_color_on ("editor", "_default_", "brightcyan");
    git_graph_colors (git);
    git_graph_glyphs (git);
    git->colors = TRUE;
}

/* --------------------------------------------------------------------------------------------- */

void
git_group_draw (git_window_t *win)
{
    int i;

    git_group_sync_focus (win);
    if (git_diff_free_cursor (win))
        git_diff_cursor_follow (win);
    for (i = 0; i < GIT_PANE_COUNT; i++)
        if (win->pane[i] != NULL)
            widget_draw (WIDGET (win->pane[i]));
}

/* --------------------------------------------------------------------------------------------- */

/* Retrieve exactly one object. The index is the empty revision in :path. With @filters it is as
   a checkout would write it into the work tree: the ends of the lines, smudge and the like */
static GBytes *
git_comparison_blob (git_t *git, const char *revision, const char *path, gboolean filters)
{
    char *object = g_strconcat (revision, ":", path, (char *) NULL);
    const char *args[] = { "cat-file", filters ? "--filters" : "blob", object, NULL };
    git_output_t out;
    GBytes *bytes = NULL;

    if (git_run_limited (git->root, args, DIFFVIEWER_MAX_BYTES, &out) && out.status == 0
        && !out.truncated)
        bytes = g_bytes_new (out.out->str, out.out->len);
    git_output_clear (&out);
    g_free (object);
    return bytes;
}

/* --------------------------------------------------------------------------------------------- */

static GBytes *
git_comparison_disk (git_t *git, const char *path)
{
    char *file = g_build_filename (git->root, path, (char *) NULL);
    char *text = NULL;
    gsize len = 0;

    if (g_file_test (file, G_FILE_TEST_IS_SYMLINK))
    {
        text = g_file_read_link (file, NULL);
        if (text != NULL)
            len = strlen (text);
    }
    else
    {
        (void) git_read_limited (file, &text, &len);
    }
    g_free (file);
    return text != NULL ? g_bytes_new_take (text, len) : NULL;
}

/* --------------------------------------------------------------------------------------------- */

/* The unmerged index can omit any one of stages 1, 2 and 3 for add/delete conflicts. */
static gboolean
git_comparison_conflict (git_t *git, const char *path, GBytes *sides[3])
{
    const char *args[] = {
        "--literal-pathspecs", "ls-files", "--unmerged", "-z", "--", path, NULL
    };
    const char *revisions[] = { ":1", ":2", ":3" };
    git_output_t out;
    gboolean ok;
    const char *entry, *end;
    guint i;

    ok = git_run (git->root, args, NULL, &out) && out.status == 0 && out.out->len != 0;
    if (ok)
    {
        gboolean present[3] = { FALSE, FALSE, FALSE };

        end = out.out->str + out.out->len;
        for (entry = out.out->str; ok && entry < end; entry += strlen (entry) + 1)
        {
            const char *tab = strchr (entry, '\t');

            if (tab == NULL || tab == entry || tab[-1] < '1' || tab[-1] > '3'
                || strncmp (entry, "160000 ", 7) == 0)
                ok = FALSE;
            else
                present[tab[-1] - '1'] = TRUE;
        }
        for (i = 0; ok && i < G_N_ELEMENTS (present); i++)
        {
            sides[i] = present[i] ? git_comparison_blob (git, revisions[i], path, FALSE)
                                  : g_bytes_new_static ("", 0);
            ok = sides[i] != NULL;
        }
    }
    git_output_clear (&out);
    if (!ok)
        for (i = 0; i < G_N_ELEMENTS (revisions); i++)
            g_clear_pointer (&sides[i], g_bytes_unref);
    return ok;
}

/* --------------------------------------------------------------------------------------------- */

static void
git_comparison_update (git_window_t *win, int list, const git_change_t *change)
{
    git_t *git = win->git;
    const char *left_path = change->orig != NULL ? change->orig : change->path;
    const char *left_revision = "";
    const char *right_revision = "";
    const char *left_title = _ ("Index");
    const char *right_title = _ ("Working tree");
    gboolean empty_left = change->code == 'A' || change->code == '?';
    const gboolean empty_right = change->code == 'D';
    char *commit_titles[2] = { NULL, NULL };
    GBytes *left, *right, *base = NULL;
    const gboolean conflict = change->code == 'U';
    GVariant *available, *reply;
    GVariantDict args;

    if (git->host->service_call == NULL)
        return;
    available = git->host->service_call (git->host, "diffviewer", "available", NULL, NULL);
    if (available == NULL)
        return;
    g_variant_unref (available);

    if (list == GIT_LIST_STAGED)
    {
        left_revision = "HEAD";
        left_title = "HEAD";
        right_title = _ ("Index");
        empty_left |= git->branch.sha == NULL;
    }
    else if (list == GIT_LIST_FILES)
    {
        const git_commit_t *commit = git->commit;

        if (commit->parents > 0)
        {
            left_revision = commit->parent_shas[0];
            left_title = commit_titles[0] = g_strndup (left_revision, 8);
        }
        else
        {
            left_title = _ ("Empty");
            empty_left = TRUE;
        }
        right_revision = commit->sha;
        right_title = commit_titles[1] = g_strndup (right_revision, 8);
    }
    // an empty side says why it is empty
    if (list != GIT_LIST_FILES && empty_left)
        left_title = change->code == '?' ? _ ("Not tracked") : _ ("New file");
    if (list != GIT_LIST_FILES && empty_right)
        right_title = _ ("Deleted");

    if (conflict)
    {
        GBytes *sides[3] = { NULL, NULL, NULL };

        if (!git_comparison_conflict (git, change->path, sides))
            return;
        base = sides[0];
        left = sides[1];
        right = sides[2];
        left_title = _ ("Local");
        right_title = _ ("Incoming");
    }
    else
    {
        left = empty_left
            ? g_bytes_new_static ("", 0)
            : git_comparison_blob (git, left_revision, left_path, list == GIT_LIST_UNSTAGED);
        right = empty_right ? g_bytes_new_static ("", 0)
            : list == GIT_LIST_UNSTAGED
            ? git_comparison_disk (git, change->path)
            : git_comparison_blob (git, right_revision, change->path, FALSE);
    }
    if (left != NULL && right != NULL)
    {
        g_variant_dict_init (&args, NULL);
        g_variant_dict_insert_value (&args, "left",
                                     g_variant_new_from_bytes (G_VARIANT_TYPE ("ay"), left, TRUE));
        g_variant_dict_insert_value (&args, "right",
                                     g_variant_new_from_bytes (G_VARIANT_TYPE ("ay"), right, TRUE));
        g_variant_dict_insert_value (&args, "left-name", g_variant_new_bytestring (left_path));
        g_variant_dict_insert_value (&args, "right-name", g_variant_new_bytestring (change->path));
        {
            char *old_name = g_utf8_make_valid (left_path, -1);
            char *new_name = g_utf8_make_valid (change->path, -1);
            char *old_label = g_strdup_printf ("%s (%s)", old_name, left_title);
            char *new_label = g_strdup_printf ("%s (%s)", new_name, right_title);

            g_variant_dict_insert (&args, "left-title", "s", old_label);
            g_variant_dict_insert (&args, "right-title", "s", new_label);
            if (base != NULL)
            {
                g_variant_dict_insert (&args, "result-title", "s", new_name);
                g_variant_dict_insert_value (
                    &args, "base", g_variant_new_from_bytes (G_VARIANT_TYPE ("ay"), base, TRUE));
            }
            g_free (old_name);
            g_free (new_name);
            g_free (old_label);
            g_free (new_label);
        }
        reply = git->host->service_call (git->host, "diffviewer", "compare",
                                         g_variant_dict_end (&args), NULL);
        if (reply != NULL)
        {
            g_variant_get (reply, "(tuui)", &win->comparison, &win->comparison_rows,
                           &win->comparison_width, &win->diff_change);
            // the first change under some context, the cursor on it
            win->diff_top = MAX (0, win->diff_change - GIT_DIFF_CONTEXT);
            win->diff_cursor = MAX (0, win->diff_change);
            // a change of a modified file is taken alone, F5 and F6
            if (list == GIT_LIST_UNSTAGED && base == NULL && change->code == 'M')
            {
                char *file = g_build_filename (git->root, change->path, (char *) NULL);

                if (!g_file_test (file, G_FILE_TEST_IS_SYMLINK))
                {
                    win->take_side[0] = g_bytes_ref (left);
                    win->take_side[1] = g_bytes_ref (right);
                }
                g_free (file);
            }
            if (base != NULL)
            {
                char *path = g_build_filename (git->root, change->path, (char *) NULL);

                win->merge_path = g_strdup (change->path);
                win->merge_index[0] = g_bytes_ref (base);
                win->merge_index[1] = g_bytes_ref (left);
                win->merge_index[2] = g_bytes_ref (right);
                win->merge_can_save = git_merge_worktree (path, &win->merge_worktree);
                g_free (path);
            }
            g_variant_unref (reply);
        }
    }
    g_clear_pointer (&left, g_bytes_unref);
    g_clear_pointer (&right, g_bytes_unref);
    g_clear_pointer (&base, g_bytes_unref);
    g_free (commit_titles[0]);
    g_free (commit_titles[1]);
}

/* --------------------------------------------------------------------------------------------- */

/* The diff of what the cursor is on, made when that has changed */
void
git_diff_update (git_window_t *win)
{
    git_t *git = win->git;
    const int list = git_list_of_tab (win);
    const git_change_t *c = NULL;
    const git_commit_t *commit = NULL;
    GPtrArray *args;
    char *of = NULL, *range = NULL;
    char *text;
    gsize len = 0;

    if (win->merge_dirty)
        return;
    args = g_ptr_array_new ();
    if (list == GIT_LIST_COMMITS || list == GIT_LIST_GRAPH)
    {
        commit = git_list_commit (win);
        if (commit != NULL)
        {
            of = g_strconcat ("c:", commit->sha, (char *) NULL);
            g_ptr_array_add (args, (gpointer) "show");
            g_ptr_array_add (args, (gpointer) "--stat");
            g_ptr_array_add (args, (gpointer) "--summary");
            g_ptr_array_add (args, (gpointer) "--format=fuller");
            g_ptr_array_add (args, commit->sha);
        }
    }
    else if (list == GIT_LIST_FILES && git_list_change (win, list) == NULL)
    {
        const int row = git_history_expanded (win)
            ? git_history_commit_index (win, win->cursor[list].selected)
            : -1;

        commit = row >= 0 && (guint) row < git->commits->len ? g_ptr_array_index (git->commits, row)
                                                             : git->commit;
        // its message, its files and under them the diff of all of them
        of = g_strconcat ("p:", commit->sha, (char *) NULL);
        g_ptr_array_add (args, (gpointer) "show");
        g_ptr_array_add (args, (gpointer) "--stat");
        g_ptr_array_add (args, (gpointer) "--summary");
        g_ptr_array_add (args, (gpointer) "--patch");
        g_ptr_array_add (args, (gpointer) "-M");
        g_ptr_array_add (args, (gpointer) "--format=fuller");
        g_ptr_array_add (args, commit->sha);
    }
    else
    {
        c = git_list_change (win, list);
        if (c != NULL)
            of = g_strdup_printf ("%d:%s:%c:%s:%s", list,
                                  list == GIT_LIST_FILES ? git->commit->sha : "", c->code, c->path,
                                  c->orig != NULL ? c->orig : "");
        if (c == NULL)
            g_ptr_array_set_size (args, 0);
        else if (list == GIT_LIST_FILES)
        {
            commit = git->commit;
            if (commit->parents > 0)
            {
                range = g_strconcat (commit->sha, "^", (char *) NULL);
                g_ptr_array_add (args, (gpointer) "diff");
                g_ptr_array_add (args, (gpointer) "-M");
                g_ptr_array_add (args, range);
                g_ptr_array_add (args, commit->sha);
            }
            else
            {
                g_ptr_array_add (args, (gpointer) "show");
                g_ptr_array_add (args, (gpointer) "--format=");
                g_ptr_array_add (args, commit->sha);
            }
        }
        else if (c->code == '?')
        {
            // a file git does not know: all of it is new
            g_ptr_array_add (args, (gpointer) "diff");
            g_ptr_array_add (args, (gpointer) "--no-index");
            g_ptr_array_add (args, (gpointer) "--");
            g_ptr_array_add (args, (gpointer) "/dev/null");
        }
        else
        {
            g_ptr_array_add (args, (gpointer) "diff");
            g_ptr_array_add (args, (gpointer) "-M");
            if (list == GIT_LIST_STAGED)
                g_ptr_array_add (args, (gpointer) "--cached");
        }
        if (c != NULL && c->code != '?')
            g_ptr_array_add (args, (gpointer) "--");
        if (c != NULL && c->orig != NULL)
            g_ptr_array_add (args, c->orig);
        if (c != NULL)
            g_ptr_array_add (args, c->path);
    }
    g_ptr_array_add (args, NULL);

    if (of == NULL || g_strcmp0 (of, win->diff_of) != 0)
    {
        git_comparison_clear (win);
        win->diff_top = 0;
        win->diff_left = 0;
        win->diff_cursor = win->diff_col = win->diff_want_col = 0;
        if (c != NULL)
            git_comparison_update (win, list, c);
        if (of != NULL)
        {
            git_output_t out;

            (void) git_run_limited (git->root, (const char *const *) args->pdata,
                                    DIFFVIEWER_MAX_BYTES, &out);
            if (out.truncated)
            {
                const char *last_newline = strrchr (out.out->str, '\n');

                g_string_truncate (
                    out.out, last_newline != NULL ? (gsize) (last_newline - out.out->str + 1) : 0);
                g_string_append (out.out, _ ("... (the rest is not shown)"));
            }
            len = out.out->len;
            text = g_string_free (g_steal_pointer (&out.out), FALSE);
            git_output_clear (&out);
        }
        else
            text = g_strdup ("");
        if (of != NULL && len == 0 && c != NULL)
        {
            g_free (text);
            text = g_strdup (c->code == '?' && g_str_has_suffix (c->path, "/")
                                 ? _ ("A directory git does not track.")
                                 : _ ("No change to show."));
            len = strlen (text);
        }
        git_diff_set (win, text, len);
        g_free (text);
        g_free (win->diff_title);
        win->diff_title =
            commit != NULL && (list == GIT_LIST_COMMITS || list == GIT_LIST_GRAPH || c == NULL)
            ? g_strdup_printf (_ ("Commit %.7s"), commit->sha)
            : c != NULL ? g_strdup (c->path)
                        : NULL;
        g_free (win->diff_of);
        win->diff_of = of;
        of = NULL;
    }
    g_free (of);
    g_free (range);
    g_ptr_array_free (args, TRUE);
}

/* --------------------------------------------------------------------------------------------- */

/* Everything read again: the status, and the log when the tab shows it */
void
git_window_reload (git_window_t *win)
{
    git_t *git = win->git;
    int i;

    if (win->merge_dirty)
        return;
    git_read_status (git);
    if (win->tab == GIT_TAB_LOG)
        git_read_log (git);
    else if (win->tab == GIT_TAB_GRAPH)
        git_read_graph (git);
    for (i = 0; i < GIT_LIST_COUNT; i++)
        git_cursor_clamp (win, i);
    // the same name may have another diff now
    g_clear_pointer (&win->diff_of, g_free);
    git_diff_update (win);
    if (!git_diff_set_aside (win))
        git_group_draw (win);
}

/* --------------------------------------------------------------------------------------------- */
/* A window of the group closed by the user: it goes, the others take its room; the last one gone
   closes the window Git */
gboolean
git_pane_close (WEditWindow *ew)
{
    git_pane_t *pane = (git_pane_t *) ew;
    git_window_t *win = pane->group;
    int role;

    if (win == NULL)
    {
        edit_window_destroy (ew);
        return TRUE;
    }
    if (pane->role == GIT_PANE_DIFF && !git_merge_discard_draft (win))
        return TRUE;
    if (win->project_dock != 0 && pane->role == GIT_PANE_LIST)
    {
        git_group_close (win);
        return TRUE;
    }
    win->hidden[pane->role] = TRUE;
    for (role = 0; role < GIT_PANE_COUNT; role++)
        if (!win->hidden[role])
            break;
    if (role == GIT_PANE_COUNT)
    {
        git_group_close (win);
        return TRUE;
    }
    win->moving_focus = TRUE;
    widget_hide (WIDGET (pane));
    win->moving_focus = FALSE;
    git_group_arrange (win);
    // the keys to another window of the group, not to whatever window the editor goes to
    {
        git_pane_t *target = git_focus_pane_shown (win);

        if (target != NULL)
        {
            win->moving_focus = TRUE;
            win->git->host->window_show (win->git->host, target);
            win->moving_focus = FALSE;
        }
    }
    git_window_buttonbar (win);
    git_group_draw (win);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

/* Everything read again, the log too */
void
git_window_reread (git_window_t *win)
{
    git_forget_log (win->git);
    git_window_reload (win);
    if (win->tab != GIT_TAB_STATUS)
        git_window_tab (win, win->tab);
}

/* --------------------------------------------------------------------------------------------- */
/* The windows of the group where they go: at the left the message being written, a third of the
   height, then the changes and the staged ones (the files of the commit alone for a reword);
   the diff at the right, all the height.  Those closed by the user leave their room to the
   others */
void
git_group_arrange (git_window_t *win)
{
    git_t *git = win->git;
    WRect area;
    const WRect *a = &area;
    const gboolean reword = git->msg_window != NULL && git->msg_mode == GIT_MSG_REWORD;
    const gboolean list = win->pane[GIT_PANE_LIST] != NULL && !win->hidden[GIT_PANE_LIST];
    const gboolean staged = win->pane[GIT_PANE_STAGED] != NULL && !win->hidden[GIT_PANE_STAGED]
        && !reword && (win->project_dock == 0 || win->tab == GIT_TAB_STATUS);
    const gboolean diff = win->pane[GIT_PANE_DIFF] != NULL && !win->hidden[GIT_PANE_DIFF];
    const gboolean column = git->msg_window != NULL || list || staged;
    int left, y, rest;
    WRect r;
    int i;

    if (win->project_dock != 0 && git_project_dock_arrange (win))
    {
        WEditWindow *list_pane = EDIT_WINDOW (win->pane[GIT_PANE_LIST]);
        WEditWindow *staged_pane = EDIT_WINDOW (win->pane[GIT_PANE_STAGED]);
        const gboolean docked =
            staged_pane != NULL && edit_dock_side (staged_pane) == EDIT_DOCK_RIGHT;

        if (staged != docked)
            (void) edit_dock_replace_right (list_pane, docked ? staged_pane : NULL, list_pane,
                                            staged ? staged_pane : NULL);
        edit_dock_free_area (DIALOG (git->host->host_data), &area);
        r = area;
        if (git->msg_window != NULL)
        {
            r.lines = diff ? MAX (3, area.lines / 3) : area.lines;
            git_place (EDIT_WINDOW (git->msg_window), &r);
            r.y += r.lines;
            r.lines = area.lines - r.lines;
        }
        if (diff)
        {
            WEditWindow *diff_pane = EDIT_WINDOW (win->pane[GIT_PANE_DIFF]);

            git_place (diff_pane, &r);
            // Follow the same space between the docks as a fullscreen file window.
            diff_pane->dock_fill = git->msg_window == NULL;
        }
        goto visibility;
    }

    // the screen but the docks, which a terminal at the bottom may have come to since
    edit_dock_free_area (DIALOG (git->host->host_data), &area);
    y = a->y;
    rest = a->lines;
    // the column at the left all the width without the diff; the diff all of it without the column
    left = !diff ? a->cols
        : column ? CLAMP (a->cols * (win->tab == GIT_TAB_GRAPH ? 1 : 2)
                              / (win->tab == GIT_TAB_GRAPH ? 2 : 5),
                          MIN (44, MAX (10, a->cols - 20)), MAX (10, a->cols - 20))
                 : 0;
    r.x = a->x;
    r.cols = left;
    if (git->msg_window != NULL)
    {
        r.y = y;
        r.lines = list || staged ? MAX (5, a->lines / 3) : rest;
        git_place (EDIT_WINDOW (git->msg_window), &r);
        y += r.lines;
        rest -= r.lines;
    }
    if (list)
    {
        r.y = y;
        r.lines = staged ? MAX (3, rest / 2) : rest;
        git_place (EDIT_WINDOW (win->pane[GIT_PANE_LIST]), &r);
        y += r.lines;
        rest -= r.lines;
    }
    if (staged)
    {
        r.y = y;
        r.lines = MAX (3, rest);
        git_place (EDIT_WINDOW (win->pane[GIT_PANE_STAGED]), &r);
    }
    if (diff)
    {
        r = *a;
        r.x = a->x + left;
        r.cols = a->cols - left;
        git_place (EDIT_WINDOW (win->pane[GIT_PANE_DIFF]), &r);
    }

visibility:
    // on the screen those that have their room, the others off it
    win->moving_focus = TRUE;
    for (i = 0; i < GIT_PANE_COUNT; i++)
        if (win->pane[i] != NULL)
        {
            Widget *pw = WIDGET (win->pane[i]);
            const gboolean show = i == GIT_PANE_LIST ? list : i == GIT_PANE_STAGED ? staged : diff;

            if (show && !widget_get_state (pw, WST_VISIBLE))
                widget_show (pw);
            else if (!show && widget_get_state (pw, WST_VISIBLE))
                widget_hide (pw);
        }
    win->moving_focus = FALSE;
    if (win->pane[GIT_PANE_DIFF] != NULL && WIDGET (win->pane[GIT_PANE_DIFF])->owner != NULL)
        widget_draw (WIDGET (WIDGET (win->pane[GIT_PANE_DIFF])->owner));
}

/* --------------------------------------------------------------------------------------------- */
/* The windows of the group to the front, the keys to the one of the cursor */
void
git_group_show (git_window_t *win)
{
    git_t *git = win->git;
    git_pane_t *target;
    int i;

    git_group_arrange (win);
    target = git_focus_pane_shown (win);
    // each one shown takes the focus on its way: the cursor stays where it was
    win->moving_focus = TRUE;
    for (i = 0; i < GIT_PANE_COUNT; i++)
        if (git_pane_shown (win, i) && win->pane[i] != target)
            git->host->window_show (git->host, win->pane[i]);
    if (target != NULL)
        git->host->window_show (git->host, target);
    win->moving_focus = FALSE;
    git_window_reload (win);
}

/* --------------------------------------------------------------------------------------------- */

/* The window on the work tree of @edit, in the tab @tab */
void
git_window_open (git_t *git, void *edit, int tab)
{
    (void) git_window_open_root (git, git_root_of (git, edit), tab, 0);
}

/* --------------------------------------------------------------------------------------------- */

/* Open the Git windows for @root, taking ownership of the path. */
gboolean
git_window_open_root (git_t *git, char *root, int tab, unsigned long project_dock)
{
    git_window_t *win;
    WRect area, r;

    if (git->win != NULL && !git_merge_discard_draft (git->win))
    {
        g_free (root);
        return FALSE;
    }
    if (root == NULL)
    {
        git->host->message (git->host, D_NORMAL, _ ("Git"),
                            _ ("The file is not in a git work tree."));
        return FALSE;
    }
    if (g_strcmp0 (root, git->root) != 0)
    {
        // another work tree: the message of the last one in the window Git goes with it, its
        // commit kept for the next time; one kept by the user keeps the work tree
        if (git->msg_window != NULL && g_strcmp0 (git->msg_root, root) != 0
            && !git_message_set_aside (git))
        {
            g_free (root);
            return FALSE;
        }
        git_forget_log (git);
        g_free (git->root);
        git->root = root;
        root = NULL;
        if (git->win != NULL)
        {
            memset (git->win->cursor, 0, sizeof (git->win->cursor));
            git->win->in_diff = FALSE;
        }
    }
    g_free (root);

    if (git->win != NULL)
    {
        if (project_dock != 0 && git->win->project_dock != project_dock)
        {
            if (git->win->project_dock != 0)
                git_project_dock_release (git->win);
            git->win->hidden[GIT_PANE_LIST] = FALSE;
            git->win->project_dock = project_dock;
        }
        git_group_show (git->win);
        git_window_tab (git->win, tab);
        git_group_sync_focus (git->win);
        if (git->win->project_dock == 0)
            git_message_draft (git);
        return TRUE;
    }

    // where the windows of the files are: the screen but the docks
    edit_dock_free_area (DIALOG (git->host->host_data), &area);
    win = g_new0 (git_window_t, 1);
    win->git = git;
    win->tab = tab;
    win->list = GIT_LIST_UNSTAGED;
    win->diff_change = -1;
    win->diff_side = 1;
    git->win = win;
    win->project_dock = project_dock;
    git_read_status (git);
    if (tab == GIT_TAB_LOG)
        git_read_log (git);
    else if (tab == GIT_TAB_GRAPH)
        git_read_graph (git);

    // frame to frame, so that the sticky windows keep them together
    r = area;
    // each one added takes the focus on its way: it changes no tab
    win->moving_focus = TRUE;
    git_pane_new (win, GIT_PANE_DIFF, &r);
    git_pane_new (win, GIT_PANE_STAGED, &r);
    git_pane_new (win, GIT_PANE_LIST, &r);
    win->moving_focus = FALSE;
    git_group_arrange (win);
    git_diff_update (win);
    git_group_draw (win);
    if (win->project_dock == 0)
        git_message_draft (git);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */
/* The list alone, without its diff, and the keys back to the window @previous had them: Git
   status put in the place of the panel of the debugger, the file being worked on kept */

void
git_window_background (git_window_t *win, void *previous)
{
    git_pane_t *diff = win->pane[GIT_PANE_DIFF];

    win->in_diff = FALSE;
    if (diff != NULL && !win->hidden[GIT_PANE_DIFF])
    {
        win->hidden[GIT_PANE_DIFF] = TRUE;
        win->moving_focus = TRUE;
        widget_hide (WIDGET (diff));
        win->moving_focus = FALSE;
        git_group_arrange (win);
    }
    // the panel of the debugger it has taken the place of had them: the file then
    if (previous != NULL && !widget_get_state (WIDGET (previous), WST_VISIBLE))
        previous = win->git->host->window_top_file (win->git->host);
    if (previous != NULL)
    {
        win->moving_focus = TRUE;
        win->git->host->window_show (win->git->host, previous);
        win->moving_focus = FALSE;
    }
    git_group_draw (win);
}

/* --------------------------------------------------------------------------------------------- */

void
git_window_close (git_window_t *win)
{
    git_group_close (win);
}

/* --------------------------------------------------------------------------------------------- */

gboolean
git_window_focus_diff (git_window_t *win, int line)
{
    git_pane_t *pane = win->pane[GIT_PANE_DIFF];

    if (pane == NULL)
        return FALSE;
    if (!git_pane_shown (win, GIT_PANE_DIFF))
    {
        win->hidden[GIT_PANE_DIFF] = FALSE;
        git_group_arrange (win);
    }
    if (line > 0)
    {
        const int row = git_diff_file_position (win, TRUE, line);

        if (row >= 0)
        {
            win->diff_top = row;
            win->diff_change = -1;
            win->diff_cursor = row;
            win->diff_col = win->diff_want_col = 0;
        }
    }
    win->in_diff = TRUE;
    win->moving_focus = TRUE;
    win->git->host->window_show (win->git->host, pane);
    win->moving_focus = FALSE;
    git_group_draw (win);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

/* Select a repository-relative path, preferring the work tree when both sides changed. */
gboolean
git_window_select_path (git_window_t *win, const char *path)
{
    const GPtrArray *changes[] = { win->git->unstaged, win->git->staged };
    const int lists[] = { GIT_LIST_UNSTAGED, GIT_LIST_STAGED };
    guint side, i;

    if (win->tab != GIT_TAB_STATUS || win->merge_dirty)
        return FALSE;

    for (side = 0; side < G_N_ELEMENTS (changes); side++)
        for (i = 0; i < changes[side]->len; i++)
        {
            const git_change_t *change = g_ptr_array_index (changes[side], i);

            if (strcmp (change->path, path) == 0)
            {
                win->list = lists[side];
                win->cursor[win->list].selected = (int) i;
                git_cursor_show (win, win->list);
                git_diff_update (win);
                git_group_draw (win);
                return TRUE;
            }
        }
    return FALSE;
}

/* --------------------------------------------------------------------------------------------- */

/* The window of the message closed before a commit: no commit; the message is kept for the
   next one only when git refused it */
void
git_group_show_later (void *data)
{
    git_t *git = (git_t *) data;

    if (git->win != NULL)
        git_group_show (git->win);
    // a file the menu of the message opened: back to the message
    if (git->opened_from_message && git->msg_window != NULL)
        git->host->window_show (git->host, git->msg_window);
    git->opened_from_message = FALSE;
}

/* --------------------------------------------------------------------------------------------- */
