/*
   The REST client of the editor: the window of a request.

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

/** \file
 *  \brief Source: the window of a request of the REST client
 *
 *  rest_window_t inherits WEditWindow, which inherits WGroup: the frame, the moves and the
 *  resizes are those of any window of the editor.  Its group holds standard widgets only:
 *
 *    row 1   the method (a button: Enter gives the list of methods), the URL, Send
 *    row 2   a line of the frame across the window
 *    row 3-  at the left the tabs, a column of them (WTabset), then a line of the frame down to the
 *            bottom; at its right a page for each tab, a group of the widgets of that tab, the
 *            current one seen
 *
 *  Params and Headers are tables of pairs (rest-pairs.c).  Authorization is a type and one or
 *  two values; Body a mode and what it holds: a field of text, the query of GraphQL and its
 *  variables, a table of a form, a file; Scripts a field for the script before the request, one
 *  for the script after the response, one for the checks; Settings the redirects, the cookies,
 *  the timeout and the version of HTTP.  A choice of a few is a button that gives their list:
 *  WRadio is one item a row, and there is no list that drops down.
 *
 *  The widgets keep their places by their WPOS_ flags when the window is resized: the URL and the
 *  tabs grow with its height, Send stays at its right, a page grows both
 * ways.  Tab and the arrows no widget takes go from widget to widget, into the widgets of the page
 * seen.
 */

#include <config.h>

#include <stdlib.h>
#include <string.h>

#include "lib/global.h"
#include "lib/event.h"
#include "lib/skin.h"
#include "lib/strutil.h"
#include "lib/tty/tty.h"
#include "lib/tty/key.h"
#include "lib/widget.h"
#include "lib/keybind.h"

#include "src/editor/edittree.h"

#include "rest-window.h"
#include "rest-pairs.h"

/*** global variables ****************************************************************************/

/*** file scope macro definitions ****************************************************************/

/* The rows of the window above the pages: the frame, the request line, a line that parts it from
   the page */
#define REST_TOP_ROWS 3

/* The width of the method button: "[ OPTIONS ]" */
#define REST_METHOD_COLS 11

/* Where the values of a page start, after their labels */
#define REST_VALUE_X 15

/*** file scope type declarations ****************************************************************/

/* The commands of the button bar of the window, its own: the bar gives them to it */
enum
{
    REST_CMD_SAVE = 20001,
    REST_CMD_NEW,
    REST_CMD_EDIT,
    REST_CMD_SEND,
    REST_CMD_ENV,
    REST_CMD_DELETE
};

/* The actions of the buttons, told apart in their callback */
enum
{
    REST_B_METHOD = 1000,
    REST_B_SEND,
    REST_B_AUTH,
    REST_B_BODY_MODE,
    REST_B_BODY_TYPE,
    REST_B_VERSION
};

/* A choice of a few: its name on the button and in the list, and its value for the owner */
typedef struct
{
    const char *name;
    const char *value;
} rest_choice_t;

/*** forward declarations (file scope functions) *************************************************/

/*** file scope variables ************************************************************************/

static const char *const rest_page_labels[REST_PAGE_COUNT + 1] = {
    N_ ("&Params"),   N_ ("&Auth"), N_ ("&Headers"), N_ ("&Body"), N_ ("S&cripts"),
    N_ ("Se&ttings"), NULL,
};

static const char *const rest_methods[] = {
    "GET", "POST", "PUT", "PATCH", "DELETE", "HEAD", "OPTIONS",
};

static const rest_choice_t rest_auths[REST_AUTH_COUNT] = {
    { N_ ("none"), "none" }, { "Bearer", "bearer" },       { "Basic", "basic" },
    { "Digest", "digest" },  { N_ ("API key"), "apikey" },
};

static const rest_choice_t rest_modes[REST_BODY_COUNT] = {
    { N_ ("none"), "none" },  { "raw", "raw" },        { "form", "form" },
    { "GraphQL", "graphql" }, { N_ ("file"), "file" },
};

/* The types of a raw body: their name and their Content-Type; the name of a file of the editor */
static const rest_choice_t rest_raw_types[] = {
    { "JSON", "application/json" },
    { "XML", "application/xml" },
    { "Text", "text/plain" },
    { "HTML", "text/html" },
    { "JavaScript", "application/javascript" },
};

static const char *const rest_raw_files[G_N_ELEMENTS (rest_raw_types)] = {
    "body.json", "body.xml", "body.txt", "body.html", "body.js",
};

static const rest_choice_t rest_versions[] = {
    { N_ ("auto"), "" },
    { "1.0", "1.0" },
    { "1.1", "1.1" },
    { "2", "2" },
};

static const char *const rest_script_labels[REST_SCRIPT_COUNT + 1] = {
    N_ ("Pre-request"),
    N_ ("Post-response"),
    N_ ("Checks"),
    NULL,
};

static const char *const rest_script_keys[REST_SCRIPT_COUNT] = { "pre", "post", "checks" };

/* What a field of a script is for, in it while it is empty */
static const char *const rest_script_placeholders[REST_SCRIPT_COUNT] = {
    N_ ("-- Lua before the request\n"
        "-- rest.request.method, .url, .headers, .body may change"),
    N_ ("-- Lua after the response\n"
        "-- rest.response.status, .headers, .body, .ms\n"
        "-- rest.check (ok, text), rest.set (name, value)"),
    N_ ("?? status == 200\n"
        "?? json $.id exists\n"
        ">> token = json $.token"),
};

/* The files of the fields of several lines in the editor, but the raw body: its type tells */
static const char *const rest_area_files[REST_AREA_COUNT] = {
    NULL, "query.graphql", "variables.json", "pre.lua", "post.lua", "checks.txt",
};

/* --------------------------------------------------------------------------------------------- */
/*** file scope functions ************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* A press in a page: the widget pressed takes the focus inside the page only, the window would
   keep its current widget and give it the keys; the page becomes the window's current one */
static int
rest_page_mouse (Widget *w, Gpm_Event *event)
{
    const int ret = group_handle_mouse_event (w, event);
    WGroup *window = GROUP (w->owner);

    if (ret != MOU_UNHANDLED && (event->type & GPM_DOWN) != 0 && window != NULL
        && window->current != NULL && window->current->data != (void *) w)
    {
        GList *inner = GROUP (w)->current;

        widget_select (w);
        if (inner != NULL)
            widget_select (WIDGET (inner->data));
    }
    return ret;
}

/* --------------------------------------------------------------------------------------------- */

/* A page of a tab: a group of its widgets, on the background of the window */
static WGroup *
rest_page_new (int y, int x, int lines, int cols)
{
    WGroup *g = g_new0 (WGroup, 1);
    const WRect r = { y, x, lines, cols };

    group_init (g, &r, rest_page_callback, NULL);
    WIDGET (g)->options |= WOP_SELECTABLE;
    return g;
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_add (WGroup *g, void *w, widget_pos_flags_t flags)
{
    group_add_widget_autopos (g, w, flags, NULL);
}

/* --------------------------------------------------------------------------------------------- */

/* The window of a widget in it, a page of it or a widget of a page */
static rest_window_t *
rest_window_of (Widget *w)
{
    while (w != NULL && !edit_window_is_window (w))
        w = WIDGET (w->owner);
    return (rest_window_t *) w;
}

/* --------------------------------------------------------------------------------------------- */

/* Whether a widget of the window is a group of it: a page, a table of pairs */
static gboolean
rest_is_group (const rest_window_t *rw, const Widget *w)
{
    return w->callback == rest_page_callback || (const void *) w == (const void *) rw->params
        || (const void *) w == (const void *) rw->headers
        || (const void *) w == (const void *) rw->form;
}

/* --------------------------------------------------------------------------------------------- */

/* A group and all its widgets, those of its groups too, seen or not: a widget of a hidden page
   left visible draws itself when it loses the focus */
static void
rest_set_visible_all (const rest_window_t *rw, Widget *w, gboolean shown)
{
    widget_set_visibility (w, shown);
    if (rest_is_group (rw, w))
    {
        GList *l;

        for (l = GROUP (w)->widgets; l != NULL; l = g_list_next (l))
            rest_set_visible_all (rw, WIDGET (l->data), shown);
    }
}

/* --------------------------------------------------------------------------------------------- */

/* The widget with the focus in the window, down the pages and their groups */
static Widget *
rest_window_focused (const rest_window_t *rw)
{
    const WGroup *g = CONST_GROUP (rw);
    Widget *w = NULL;

    while (g != NULL && g->current != NULL)
    {
        w = WIDGET (g->current->data);
        g = rest_is_group (rw, w) ? CONST_GROUP (w) : NULL;
    }
    return w;
}

/* --------------------------------------------------------------------------------------------- */

/* A choice of a few in a list: the index chosen, -1 when none */
static int
rest_choose (const char *title, const rest_choice_t *choices, int count, int current)
{
    Listbox *list;
    int i, width = str_term_width1 (title) + 4;

    for (i = 0; i < count; i++)
        width = MAX (width, str_term_width1 (_ (choices[i].name)) + 4);
    list = listbox_window_centered_new (-1, -1, count, width, title, NULL);
    for (i = 0; i < count; i++)
        LISTBOX_APPEND_TEXT (list, 0, _ (choices[i].name), NULL, FALSE);
    if (current >= 0 && current < count)
        listbox_set_current (list->list, current);
    return listbox_run (list);
}

/* --------------------------------------------------------------------------------------------- */

static int
rest_choice_index (const rest_choice_t *choices, int count, const char *value)
{
    int i;

    for (i = 0; value != NULL && i < count; i++)
        if (g_ascii_strcasecmp (choices[i].value, value) == 0)
            return i;
    return -1;
}

/* --------------------------------------------------------------------------------------------- */

/* A widget of a mode seen or not, its widgets too; never while its page is hidden: it would draw
   itself over the page seen when the window loses the focus */
static void
rest_show (const rest_window_t *rw, void *w, gboolean shown)
{
    const Widget *page = WIDGET (WIDGET (w)->owner);

    rest_set_visible_all (rw, WIDGET (w), shown && widget_get_state (page, WST_VISIBLE));
}

/* --------------------------------------------------------------------------------------------- */

/* The fields of GraphQL side by side: the query wider */
static void
rest_window_place_graphql (rest_window_t *rw)
{
    const WRect *p = &CONST_WIDGET (rw->pages[REST_PAGE_BODY])->rect;
    const int left = MAX ((p->cols - 2) * 3 / 5, 10);
    const int right = MAX (p->cols - 2 - left - 1, 4);
    const int lines = MAX (p->lines - 2, 1);

    widget_set_size (WIDGET (rw->gql_label[0]), p->y + 1, p->x + 1, 1, left - 1);
    widget_set_size (WIDGET (rw->gql[0]), p->y + 2, p->x + 1, lines, left);
    widget_set_size (WIDGET (rw->gql_label[1]), p->y + 1, p->x + left + 3, 1, right - 1);
    widget_set_size (WIDGET (rw->gql[1]), p->y + 2, p->x + left + 2, lines, right);
}

/* --------------------------------------------------------------------------------------------- */

/* Focus the first (@first) or the last widget of a group that takes it; FALSE when none does */
static gboolean
rest_group_select_end (WGroup *g, gboolean first)
{
    GList *l;

    for (l = first ? g->widgets : g_list_last (g->widgets); l != NULL;
         l = first ? g_list_next (l) : g_list_previous (l))
        if (widget_is_focusable (WIDGET (l->data)))
        {
            widget_select (WIDGET (l->data));
            return TRUE;
        }
    return FALSE;
}

/* --------------------------------------------------------------------------------------------- */

/* The focus to the next (@next) or the previous widget of a page, not round: FALSE at its end */
static gboolean
rest_page_step (WGroup *page, gboolean next)
{
    GList *l;

    if (page->current == NULL)
        return FALSE;
    for (l = next ? g_list_next (page->current) : g_list_previous (page->current); l != NULL;
         l = next ? g_list_next (l) : g_list_previous (l))
        if (widget_is_focusable (WIDGET (l->data)))
        {
            widget_select (WIDGET (l->data));
            return TRUE;
        }
    return FALSE;
}

/* --------------------------------------------------------------------------------------------- */

/* Tab, or an arrow no widget took: the next (@next) or the previous widget of the window, through
   the widgets of the page seen */
static void
rest_window_step (rest_window_t *rw, gboolean next)
{
    WGroup *g = GROUP (rw);
    Widget *w;

    w = g->current != NULL ? WIDGET (g->current->data) : NULL;
    if (w != NULL && w->callback == rest_page_callback && rest_page_step (GROUP (w), next))
        return;
    if (next)
        group_select_next_widget (g);
    else
        group_select_prev_widget (g);
    w = g->current != NULL ? WIDGET (g->current->data) : NULL;
    if (w != NULL && w->callback == rest_page_callback)
        (void) rest_group_select_end (GROUP (w), next);
}

/* --------------------------------------------------------------------------------------------- */

/* The table of pairs of the page seen, NULL on a page of none */
static rest_pairs_t *
rest_window_pairs (const rest_window_t *rw)
{
    switch (tabset_get_current (rw->tabs))
    {
    case REST_PAGE_PARAMS:
        return rw->params;
    case REST_PAGE_HEADERS:
        return rw->headers;
    case REST_PAGE_BODY:
        return rw->mode == REST_BODY_FORM ? rw->form : NULL;
    default:
        return NULL;
    }
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_window_tell (rest_window_t *rw, rest_event_t event, WTextArea *area)
{
    if (rw->event != NULL)
        rw->event (rw, event, area, rw->data);
}

/* --------------------------------------------------------------------------------------------- */

/* The file of the body picked in the dialog of files, from the one given or the directory of
   the .http file; a path under that directory written from it, as the .http file reads it */
static void
rest_window_choose_file (rest_window_t *rw)
{
    const char *given = input_get_ctext (rw->file);
    char *base = rw->dir != NULL ? g_strdup (rw->dir) : g_get_current_dir ();
    char *start, *chosen;

    if (given == NULL || *given == '\0')
        start = g_strdup (base);
    else if (g_path_is_absolute (given))
        start = g_strdup (given);
    else
        start = g_build_filename (base, given, (char *) NULL);
    chosen = file_chooser_dialog (_ ("Body file"), start, "rest-body-file", FILE_CHOOSER_OPEN, 0);
    if (chosen != NULL)
    {
        const size_t len = strlen (base);
        const char *path = chosen;

        if (rw->dir != NULL && strncmp (chosen, base, len) == 0 && chosen[len] == G_DIR_SEPARATOR)
            path = chosen + len + 1;
        input_assign_text (rw->file, path);
    }
    g_free (chosen);
    g_free (start);
    g_free (base);
}

/* --------------------------------------------------------------------------------------------- */

/* A command of curl pasted in the URL is the owner's, its lines as they are: the field would make
   one line of them.
   @return FALSE when the text is none */
static gboolean
rest_window_paste_curl (rest_window_t *rw, const char *text)
{
    const char *p = text;

    if (rw->event == NULL || rest_window_focused (rw) != WIDGET (rw->url))
        return FALSE;
    while (g_ascii_isspace (*p))
        p++;
    if (*p == '$')
        for (p++; g_ascii_isspace (*p); p++)
            ;
    if (strncmp (p, "curl", 4) != 0 || !g_ascii_isspace (p[4]) || !g_utf8_validate (text, -1, NULL))
        return FALSE;
    rw->pasted = g_strdup (text);
    rest_window_tell (rw, REST_EVENT_CURL, NULL);
    g_clear_pointer (&rw->pasted, g_free);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

/* The commands of the button bar */
static gboolean
rest_window_command (rest_window_t *rw, long command)
{
    rest_pairs_t *pairs = rest_window_pairs (rw);
    Widget *focused = rest_window_focused (rw);
    const int area = rest_window_area_index (rw, (const WTextArea *) focused);

    switch (command)
    {
    case CK_Help:
        rest_help ();
        return TRUE;
    case REST_CMD_SAVE:
        rest_window_tell (rw, REST_EVENT_SAVE, NULL);
        return TRUE;
    case REST_CMD_SEND:
        rest_window_tell (rw, REST_EVENT_SEND, NULL);
        return TRUE;
    case REST_CMD_ENV:
        rest_window_tell (rw, REST_EVENT_ENV, NULL);
        return TRUE;
    case REST_CMD_EDIT:
        if (area >= 0)
            rest_window_tell (rw, REST_EVENT_EDIT, TEXTAREA (focused));
        else if (focused == WIDGET (rw->file))
            rest_window_choose_file (rw);  // the path of the file of the body: the dialog
        else if (pairs != NULL)
            rest_pairs_edit (pairs);
        return TRUE;
    case REST_CMD_NEW:
        if (pairs != NULL)
            rest_pairs_add (pairs);
        return TRUE;
    case REST_CMD_DELETE:
        if (pairs != NULL)
            rest_pairs_delete (pairs);
        return TRUE;
    default:
        return FALSE;
    }
}

/* --------------------------------------------------------------------------------------------- */

/* The title of the window, NULL for the default */
static char *
rest_window_title_text (const rest_window_t *rw)
{
    return g_strconcat (rw->starred ? "* " : "", rw->title != NULL ? rw->title : _ ("REST request"),
                        (char *) NULL);
}

/* --------------------------------------------------------------------------------------------- */

/* The column of the line between the tabs and the page, from the left of the window */
static int
rest_window_side_x (const rest_window_t *rw)
{
    const Widget *t = CONST_WIDGET (rw->tabs);

    return t->rect.x - CONST_WIDGET (rw)->rect.x + t->rect.cols + 1;
}

/* --------------------------------------------------------------------------------------------- */

/* While a request goes: a wheel and the time since it was sent after the title, "[/ 1.2 s]", in
   @room columns at most; the cursor after the title */
static void
rest_window_draw_busy (const rest_window_t *rw, int room)
{
    static const char wheel[] = "|/-\\";
    const gint64 ms = (g_get_monotonic_time () - rw->busy_since) / 1000;
    char text[32];

    if (!rw->busy)
        return;
    g_snprintf (text, sizeof (text), "[%c %d.%d s]", wheel[rw->spin % 4], (int) (ms / 1000),
                (int) (ms % 1000 / 100));
    if ((int) strlen (text) + 1 > room)
        return;
    tty_print_char (mc_tty_frm[MC_TTY_FRM_HORIZ]);
    tty_print_string (text);
}

/* --------------------------------------------------------------------------------------------- */

/* The lines inside the window: under the request line, across; between the tabs and the page,
   down to the bottom.  Their ends on the frame are the frame's */
static void
rest_window_draw_lines (const rest_window_t *rw, int color)
{
    const Widget *w = CONST_WIDGET (rw);
    const gboolean framed = rw->window.fullscreen == 0;
    const int side = rest_window_side_x (rw);
    const int edge = framed ? 1 : 0;

    tty_setcolor (color);
    tty_draw_hline (w->rect.y + REST_TOP_ROWS - 1, w->rect.x + edge, mc_tty_frm[MC_TTY_FRM_HORIZ],
                    w->rect.cols - 2 * edge);
    if (side > 0 && side < w->rect.cols - 1)
    {
        widget_gotoyx (w, REST_TOP_ROWS - 1, side);
        tty_print_char (mc_tty_frm[MC_TTY_FRM_TOPMIDDLE]);
        tty_draw_vline (w->rect.y + REST_TOP_ROWS, w->rect.x + side, mc_tty_frm[MC_TTY_FRM_VERT],
                        w->rect.lines - REST_TOP_ROWS - edge);
    }
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_window_draw_frame (rest_window_t *rw)
{
    const WEditWindow *win = &rw->window;
    const Widget *w = CONST_WIDGET (rw);
    const gboolean active = widget_get_state (w, WST_FOCUSED);
    const int color = edit_window_frame_color (win, active);
    char *title = rest_window_title_text (rw);
    int row;

    // all of it: the widgets leave gaps, and a fullscreen window has no frame over its edges
    tty_setcolor (EDITOR_NORMAL_COLOR);
    for (row = 0; row < w->rect.lines; row++)
        tty_draw_hline (w->rect.y + row, w->rect.x, ' ', w->rect.cols);

    if (win->fullscreen != 0)
    {
        const Widget *h = CONST_WIDGET (w->owner);
        const int cols = h->rect.cols - 7;  // the buttons at the right

        tty_setcolor (color);
        tty_draw_hline (h->rect.y, h->rect.x, ' ', h->rect.cols);
        widget_gotoyx (h, 0, 0);
        tty_print_string (str_term_trim (title, MAX (cols, 0)));
    }
    else
    {
        const int cols = w->rect.cols - 13;  // the corners, the brackets, the buttons and a line
        const int side = rest_window_side_x (rw);

        edit_window_draw_frame (win, color, active);
        // the lines inside meet the frame
        tty_setcolor (color);
        widget_gotoyx (w, REST_TOP_ROWS - 1, 0);
        tty_print_char (mc_tty_frm[active ? MC_TTY_FRM_DLEFTMIDDLE : MC_TTY_FRM_LEFTMIDDLE]);
        widget_gotoyx (w, REST_TOP_ROWS - 1, w->rect.cols - 1);
        tty_print_char (mc_tty_frm[active ? MC_TTY_FRM_DRIGHTMIDDLE : MC_TTY_FRM_RIGHTMIDDLE]);
        if (side > 0 && side < w->rect.cols - 1)
        {
            widget_gotoyx (w, w->rect.lines - 1, side);
            tty_print_char (
                mc_tty_frm[active ? MC_TTY_FRM_DBOTTOMMIDDLE : MC_TTY_FRM_BOTTOMMIDDLE]);
        }
        if (cols > 0)
        {
            tty_setcolor (color);
            widget_gotoyx (w, 0, 2);
            tty_print_char ('[');
            tty_print_string (str_term_trim (title, cols));
            tty_print_char (']');
            rest_window_draw_busy (rw, cols - str_term_width1 (title));
        }
    }
    g_free (title);
    rest_window_draw_lines (rw, color);
    edit_window_draw_icons (win, color);
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_window_buttonbar (rest_window_t *rw)
{
    WButtonBar *bb = buttonbar_find (DIALOG (WIDGET (rw)->owner));
    int i;

    if (bb == NULL)
        return;
    for (i = 2; i <= 9; i++)
        buttonbar_clear_label (bb, i, NULL);
    buttonbar_set_label_command (bb, 1, _ ("Help"), CK_Help, NULL);
    buttonbar_set_label_command (bb, 2, _ ("Save"), REST_CMD_SAVE, WIDGET (rw));
    buttonbar_set_label_command (bb, 3, _ ("New"), REST_CMD_NEW, WIDGET (rw));
    buttonbar_set_label_command (bb, 4, _ ("Edit"), REST_CMD_EDIT, WIDGET (rw));
    buttonbar_set_label_command (bb, 5, _ ("Send"), REST_CMD_SEND, WIDGET (rw));
    buttonbar_set_label_command (bb, 6, _ ("Env"), REST_CMD_ENV, WIDGET (rw));
    buttonbar_set_label_command (bb, 8, _ ("Delete"), REST_CMD_DELETE, WIDGET (rw));
    buttonbar_set_label_command (bb, 9, _ ("PullDn"), CK_Menu, NULL);
    buttonbar_set_label_command (bb, 10, _ ("Quit"), CK_Quit, NULL);
    widget_draw (WIDGET (bb));
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_window_set_method (rest_window_t *rw, const char *method)
{
    char *up = g_ascii_strup (method != NULL && *method != '\0' ? method : "GET", -1);

    button_set_text (rw->method, up);
    g_free (up);
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_window_set_raw_type (rest_window_t *rw, int type)
{
    rw->raw_type = CLAMP (type, 0, (int) G_N_ELEMENTS (rest_raw_types) - 1);
    button_set_text (rw->body_type, rest_raw_types[rw->raw_type].name);
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_window_set_version (rest_window_t *rw, int version)
{
    rw->http_version = CLAMP (version, 0, (int) G_N_ELEMENTS (rest_versions) - 1);
    button_set_text (rw->version, _ (rest_versions[rw->http_version].name));
}

/* --------------------------------------------------------------------------------------------- */

/* A button pressed; the window stays */
static int
rest_window_button (WButton *button, int action)
{
    rest_window_t *rw = rest_window_of (WIDGET (button));
    int chosen;

    switch (action)
    {
    case REST_B_METHOD:
    {
        rest_choice_t methods[G_N_ELEMENTS (rest_methods)];
        char *current = button_get_text (rw->method);
        int i, at = 0;

        for (i = 0; i < (int) G_N_ELEMENTS (rest_methods); i++)
        {
            methods[i].name = methods[i].value = rest_methods[i];
            if (strcmp (current, rest_methods[i]) == 0)
                at = i;
        }
        g_free (current);
        chosen = rest_choose (_ ("Method"), methods, G_N_ELEMENTS (methods), at);
        if (chosen >= 0)
            rest_window_set_method (rw, rest_methods[chosen]);
        break;
    }
    case REST_B_SEND:
        rest_window_tell (rw, REST_EVENT_SEND, NULL);
        break;
    case REST_B_AUTH:
        chosen = rest_choose (_ ("Authorization"), rest_auths, REST_AUTH_COUNT, (int) rw->auth);
        if (chosen >= 0)
            rest_window_set_auth (rw, (rest_auth_t) chosen);
        break;
    case REST_B_BODY_MODE:
        chosen = rest_choose (_ ("Body"), rest_modes, REST_BODY_COUNT, (int) rw->mode);
        if (chosen >= 0)
            rest_window_set_body_mode (rw, (rest_body_mode_t) chosen);
        break;
    case REST_B_BODY_TYPE:
        chosen =
            rest_choose (_ ("Type"), rest_raw_types, G_N_ELEMENTS (rest_raw_types), rw->raw_type);
        if (chosen >= 0)
            rest_window_set_raw_type (rw, chosen);
        break;
    case REST_B_VERSION:
        chosen = rest_choose (_ ("HTTP version"), rest_versions, G_N_ELEMENTS (rest_versions),
                              rw->http_version);
        if (chosen >= 0)
            rest_window_set_version (rw, chosen);
        break;
    default:
        break;
    }
    widget_draw (WIDGET (rw));
    return 0;
}

/* --------------------------------------------------------------------------------------------- */

static cb_ret_t
rest_window_key (rest_window_t *rw, int key)
{
    Widget *w = WIDGET (rw);
    Widget *focused = rest_window_focused (rw);

    if (key == KEY_F (1))
    {
        rest_help ();
        return MSG_HANDLED;
    }

    // Tab goes from widget to widget before the widget sees it, as in a dialog: the editor gives
    // it to the window.  A widget that wants it has it
    if (focused == NULL || !widget_get_options (focused, WOP_WANT_TAB))
    {
        if (key == '\t')
        {
            rest_window_step (rw, TRUE);
            return MSG_HANDLED;
        }
        if ((key & ~(KEY_M_SHIFT | KEY_M_CTRL)) == '\t')
        {
            rest_window_step (rw, FALSE);
            return MSG_HANDLED;
        }
    }
    if (focused == WIDGET (rw->url)
        && keybind_lookup_keymap_command (WIDGET (rw->url)->keymap, key) == CK_Paste)
    {
        char *text = rest_clipboard_text ();
        const gboolean taken = text != NULL && rest_window_paste_curl (rw, text);

        g_free (text);
        if (taken)
            return MSG_HANDLED;
    }
    // the F keys of the bar are the window's, a field takes none of them
    if (key == KEY_F (4) && rest_window_area_index (rw, (const WTextArea *) focused) >= 0)
        return rest_window_command (rw, REST_CMD_EDIT) ? MSG_HANDLED : MSG_NOT_HANDLED;

    /* A field of a page takes what is typed before the hotkeys: the group of the window sees the
       page as its current widget, not the field in it, and would take a letter for a hotkey */
    if (focused != NULL && WIDGET (focused->owner) != w
        && widget_get_options (focused, WOP_IS_INPUT) && (key & KEY_M_ALT) == 0
        && send_message (focused, NULL, MSG_KEY, key, NULL) == MSG_HANDLED)
        return MSG_HANDLED;
    if (group_default_callback (w, NULL, MSG_KEY, key, NULL) == MSG_HANDLED)
        return MSG_HANDLED;

    // the arrows no widget takes go from widget to widget, as in a dialog: left to the dialog of
    // the editor they would go from window to window
    switch (keybind_lookup_keymap_command (dialog_map, key))
    {
    case CK_Up:
    case CK_Left:
        rest_window_step (rw, FALSE);
        return MSG_HANDLED;
    case CK_Down:
    case CK_Right:
        rest_window_step (rw, TRUE);
        return MSG_HANDLED;
    default:
        return MSG_NOT_HANDLED;
    }
}

/* --------------------------------------------------------------------------------------------- */

static cb_ret_t
rest_window_handle (Widget *w, Widget *sender, widget_msg_t msg, int parm, void *data)
{
    rest_window_t *rw = (rest_window_t *) w;

    switch (msg)
    {
    case MSG_DRAW:
        rest_window_draw_frame (rw);
        return group_default_callback (w, sender, msg, parm, data);

    case MSG_FOCUS:
        rest_window_buttonbar (rw);
        MC_FALLTHROUGH;
    case MSG_UNFOCUS:
        // the frame shows whether the window has the focus
        if (widget_get_state (w, WST_VISIBLE))
            rest_window_draw_frame (rw);
        return MSG_HANDLED;

    case MSG_RESIZE:
    {
        const cb_ret_t ret = group_default_callback (w, sender, msg, parm, data);

        rest_window_place_graphql (rw);
        return ret;
    }

    case MSG_NOTIFY:
        if (sender == WIDGET (rw->tabs))
        {
            const int page = tabset_get_current (rw->tabs);

            rest_window_show_page (rw, (rest_page_id_t) page);
            return MSG_HANDLED;
        }
        if (sender == WIDGET (rw->script_tabs))
        {
            const int script = tabset_get_current (rw->script_tabs);

            rest_window_show_script (rw, (rest_script_t) script);
            return MSG_HANDLED;
        }
        return group_default_callback (w, sender, msg, parm, data);

    case MSG_PASTE:
        if (rest_window_paste_curl (rw, ((const GString *) data)->str))
            return MSG_HANDLED;
        return group_default_callback (w, sender, msg, parm, data);

    case MSG_KEY:
        return rest_window_key (rw, parm);

    case MSG_ACTION:
        if (rest_window_command (rw, parm))
            return MSG_HANDLED;
        return group_default_callback (w, sender, msg, parm, data);

    case MSG_DESTROY:
        if (rw->destroyed != NULL)
            rw->destroyed (rw, rw->data);
        g_free (rw->title);
        g_free (rw->id);
        g_free (rw->dir);
        if (rw->saved != NULL)
            g_variant_unref (rw->saved);
        rw->saved = NULL;
        return group_default_callback (w, sender, msg, parm, data);

    default:
        return group_default_callback (w, sender, msg, parm, data);
    }
}

/* --------------------------------------------------------------------------------------------- */

/* What the user does may change the request: its title says so */
static cb_ret_t
rest_window_callback (Widget *w, Widget *sender, widget_msg_t msg, int parm, void *data)
{
    const cb_ret_t ret = rest_window_handle (w, sender, msg, parm, data);

    if (msg == MSG_KEY || msg == MSG_PASTE || msg == MSG_ACTION || msg == MSG_NOTIFY)
        rest_window_update_modified ((rest_window_t *) w);
    return ret;
}

/* --------------------------------------------------------------------------------------------- */

/* A group shown shows all its widgets: the window shown, the page of its tab is the one seen */
static cb_ret_t
rest_window_set_state (Widget *w, widget_state_t state, gboolean enable)
{
    const cb_ret_t ret = group_default_set_state (w, state, enable);

    if (state == WST_VISIBLE && enable)
    {
        rest_window_t *rw = (rest_window_t *) w;
        const int page = tabset_get_current (rw->tabs);

        rest_window_show_page (rw, (rest_page_id_t) page);
    }
    return ret;
}

/* --------------------------------------------------------------------------------------------- */

static char *
rest_window_title (const WEditWindow *win)
{
    return rest_window_title_text ((const rest_window_t *) win);
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
rest_window_close (WEditWindow *win)
{
    rest_window_t *rw = (rest_window_t *) win;
    WDialog *dialog = DIALOG (WIDGET (win)->owner);

    if (rw->leave != NULL && !rw->leave (rw, rw->data))
        return FALSE;
    edit_window_destroy (win);
    widget_draw (WIDGET (dialog));
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

/* The colors of the widgets of the window: the editor's, the widget with the focus as the cursor
   of a tree */
static const int *
rest_window_get_colors (const Widget *w)
{
    rest_window_t *rw = (rest_window_t *) w;
    const int cursor = edit_tree_cursor_color ();

    rw->colors[DLG_COLOR_NORMAL] = EDITOR_NORMAL_COLOR;
    rw->colors[DLG_COLOR_FOCUS] = cursor;
    rw->colors[DLG_COLOR_HOT_NORMAL] = rw->hot_color;
    rw->colors[DLG_COLOR_HOT_FOCUS] = cursor;
    rw->colors[DLG_COLOR_SELECTED_NORMAL] = EDITOR_MARKED_COLOR;
    rw->colors[DLG_COLOR_SELECTED_FOCUS] = cursor;
    rw->colors[DLG_COLOR_TITLE] = EDITOR_BOLD_COLOR;
    rw->colors[DLG_COLOR_FRAME] = EDITOR_NORMAL_COLOR;
    return rw->colors;
}

/* --------------------------------------------------------------------------------------------- */

static const edit_window_class_t rest_window_class = {
    .callback = rest_window_callback,
    .get_title = rest_window_title,
    .close = rest_window_close,
    .min_lines = REST_TOP_ROWS + 8,
    .min_cols = 72,
};

/* --------------------------------------------------------------------------------------------- */
/* The pages */
/* --------------------------------------------------------------------------------------------- */

/* A hint of a page, as wide as the page and growing with it: a longer text is cut, not drawn
   over what is beside the page */
static WLabel *
rest_hint_new (int y, int cols, const char *text)
{
    WLabel *l = label_new (y, 1, text);

    l->auto_adjust_cols = FALSE;
    WIDGET (l)->rect.cols = MAX (cols - 2, 1);
    return l;
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_window_make_auth (rest_window_t *rw, WGroup *g, int lines, int cols)
{
    int i;

    (void) lines;
    rw->auth_type_label = label_new (0, 1, _ ("Type:"));
    rest_add (g, rw->auth_type_label, WPOS_KEEP_LEFT | WPOS_KEEP_TOP);
    rw->auth_type =
        button_new (0, REST_VALUE_X, REST_B_AUTH, NORMAL_BUTTON, _ ("none"), rest_window_button);
    rest_add (g, rw->auth_type, WPOS_KEEP_LEFT | WPOS_KEEP_TOP);
    for (i = 0; i < 2; i++)
    {
        rw->auth_label[i] = label_new (2 + i, 1, "");
        rest_add (g, rw->auth_label[i], WPOS_KEEP_LEFT | WPOS_KEEP_TOP);
        // no history: a token, a password is never written into the file of the history
        rw->auth_value[i] =
            input_new (2 + i, REST_VALUE_X, input_colors, MAX (cols - REST_VALUE_X - 1, 8), "",
                       NULL, INPUT_COMPLETE_NONE);
        rest_add (g, rw->auth_value[i], WPOS_KEEP_HORZ | WPOS_KEEP_TOP);
    }
    rw->auth_hint = rest_hint_new (5, cols, "");
    rest_add (g, rw->auth_hint, WPOS_KEEP_HORZ | WPOS_KEEP_TOP);
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_window_make_body (rest_window_t *rw, WGroup *g, int lines, int cols)
{
    int i;

    rw->body_mode_label = label_new (0, 1, _ ("Body:"));
    rest_add (g, rw->body_mode_label, WPOS_KEEP_LEFT | WPOS_KEEP_TOP);
    rw->body_mode = button_new (0, REST_VALUE_X, REST_B_BODY_MODE, NORMAL_BUTTON, _ ("none"),
                                rest_window_button);
    rest_add (g, rw->body_mode, WPOS_KEEP_LEFT | WPOS_KEEP_TOP);
    rw->body_type = button_new (0, REST_VALUE_X + 13, REST_B_BODY_TYPE, NORMAL_BUTTON, "JSON",
                                rest_window_button);
    rest_add (g, rw->body_type, WPOS_KEEP_LEFT | WPOS_KEEP_TOP);

    rw->body_raw = textarea_new (2, 1, MAX (lines - 2, 1), MAX (cols - 2, 1), "");
    rest_add (g, rw->body_raw, WPOS_KEEP_ALL);

    // GraphQL: placed by rest_window_place_graphql (), the query the wider
    for (i = 0; i < 2; i++)
    {
        rw->gql_label[i] = label_new (1, 1, i == 0 ? _ ("Query:") : _ ("Variables:"));
        rest_add (g, rw->gql_label[i], WPOS_KEEP_LEFT | WPOS_KEEP_TOP);
        rw->gql[i] = textarea_new (2, 0, MAX (lines - 2, 1), MAX (cols / 2, 4), "");
        rest_add (g, rw->gql[i], WPOS_KEEP_LEFT | WPOS_KEEP_TOP);
    }

    rw->form = rest_pairs_new (2, 0, MAX (lines - 2, 3), cols, _ ("Field"), _ ("Name"));
    rest_add (g, rw->form, WPOS_KEEP_ALL);
    rest_pairs_place (rw->form);

    rw->file_label = label_new (2, 1, _ ("File:"));
    rest_add (g, rw->file_label, WPOS_KEEP_LEFT | WPOS_KEEP_TOP);
    rw->file = input_new (2, REST_VALUE_X, input_colors, MAX (cols - REST_VALUE_X - 1, 8), "",
                          "rest-body-file", INPUT_COMPLETE_FILENAMES);
    rest_add (g, rw->file, WPOS_KEEP_HORZ | WPOS_KEEP_TOP);

    rw->body_hint = rest_hint_new (4, cols, "");
    rest_add (g, rw->body_hint, WPOS_KEEP_HORZ | WPOS_KEEP_TOP);
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_window_make_scripts (rest_window_t *rw, WGroup *g, int lines, int cols)
{
    const char *labels[REST_SCRIPT_COUNT + 1];
    int i;

    for (i = 0; i < REST_SCRIPT_COUNT; i++)
        labels[i] = _ (rest_script_labels[i]);
    labels[REST_SCRIPT_COUNT] = NULL;
    // no hotkeys: those of the tabs of the request are taken already
    rw->script_tabs = tabset_new_plain (0, 1, MAX (cols - 2, 1), labels);
    tabset_set_gap (rw->script_tabs, 1);
    widget_want_cursor (WIDGET (rw->script_tabs), TRUE);
    tabset_set_client (rw->script_tabs, WIDGET (rw));
    rest_add (g, rw->script_tabs, WPOS_KEEP_HORZ | WPOS_KEEP_TOP);
    for (i = 0; i < REST_SCRIPT_COUNT; i++)
    {
        rw->scripts[i] = textarea_new (1, 1, MAX (lines - 1, 1), MAX (cols - 2, 1), "");
        textarea_set_placeholder (rw->scripts[i], _ (rest_script_placeholders[i]));
        rest_add (g, rw->scripts[i], WPOS_KEEP_ALL);
    }
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_window_make_settings (rest_window_t *rw, WGroup *g, int lines, int cols)
{
    (void) lines;
    (void) cols;
    rw->follow = check_new (0, 1, TRUE, _ ("&Follow redirects"));
    rest_add (g, rw->follow, WPOS_KEEP_LEFT | WPOS_KEEP_TOP);
    rw->cookies = check_new (1, 1, TRUE, _ ("&Keep the cookies of the session"));
    rest_add (g, rw->cookies, WPOS_KEEP_LEFT | WPOS_KEEP_TOP);
    rw->timeout_label = label_new (3, 1, _ ("Timeout, s:"));
    rest_add (g, rw->timeout_label, WPOS_KEEP_LEFT | WPOS_KEEP_TOP);
    rw->timeout =
        input_new (3, REST_VALUE_X, input_colors, 8, "", "rest-timeout", INPUT_COMPLETE_NONE);
    rest_add (g, rw->timeout, WPOS_KEEP_LEFT | WPOS_KEEP_TOP);
    rw->version_label = label_new (4, 1, _ ("HTTP version:"));
    rest_add (g, rw->version_label, WPOS_KEEP_LEFT | WPOS_KEEP_TOP);
    rw->version =
        button_new (4, REST_VALUE_X, REST_B_VERSION, NORMAL_BUTTON, _ ("auto"), rest_window_button);
    rest_add (g, rw->version, WPOS_KEEP_LEFT | WPOS_KEEP_TOP);
    rw->settings_hint = rest_hint_new (
        6, cols, _ ("In the .http file: # @no-redirect, # @no-cookie-jar, # @timeout"));
    rest_add (g, rw->settings_hint, WPOS_KEEP_HORZ | WPOS_KEEP_TOP);
}

/* --------------------------------------------------------------------------------------------- */

static char *
rest_dict_string (GVariantDict *dict, const char *key)
{
    const char *s = NULL;

    if (!g_variant_dict_lookup (dict, key, "&s", &s))
        s = NULL;
    return g_strdup (s != NULL ? s : "");
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_dict_area (GVariantDict *dict, const char *key, WTextArea *area)
{
    char *s = rest_dict_string (dict, key);

    textarea_set_text (area, s);
    g_free (s);
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_dict_input (GVariantDict *dict, const char *key, WInput *in)
{
    char *s = rest_dict_string (dict, key);

    input_assign_text (in, s);
    g_free (s);
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_dict_take_area (GVariantDict *dict, const char *key, const WTextArea *area)
{
    char *s = textarea_get_text (area);

    g_variant_dict_insert (dict, key, "s", s);
    g_free (s);
}

/* --------------------------------------------------------------------------------------------- */
/*** public functions ****************************************************************************/
/* --------------------------------------------------------------------------------------------- */

void
rest_help (void)
{
    ev_help_t event_data = { REST_HELP_FILE, REST_HELP_NODE, NULL };

    mc_event_raise (MCEVENT_GROUP_CORE, "help", &event_data);
}

/* --------------------------------------------------------------------------------------------- */

char *
rest_clipboard_text (void)
{
    char *text = NULL;
    ev_clipboard_text_from_file_t event_data = { &text, FALSE, 0 };

    mc_event_raise (MCEVENT_GROUP_CORE, "clipboard_file_from_ext_clip", NULL);
    mc_event_raise (MCEVENT_GROUP_CORE, "clipboard_text_from_file", &event_data);
    return event_data.ret ? text : NULL;
}

/* --------------------------------------------------------------------------------------------- */

/* A page: a group of the widgets of a tab, on the background of the window */
cb_ret_t
rest_page_callback (Widget *w, Widget *sender, widget_msg_t msg, int parm, void *data)
{
    if (msg == MSG_DRAW && widget_get_state (w, WST_VISIBLE))
    {
        int row;

        tty_setcolor (EDITOR_NORMAL_COLOR);
        for (row = 0; row < w->rect.lines; row++)
            tty_draw_hline (w->rect.y + row, w->rect.x, ' ', w->rect.cols);
    }
    return group_default_callback (w, sender, msg, parm, data);
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Make the window of a request, empty: the method GET, no URL, the first tab.
 *
 * @param r where the window is, on the screen
 *
 * @return the window, to be put on the screen by window_add() of the host
 */
rest_window_t *
rest_window_new (const WRect *r)
{
    rest_window_t *rw = g_new0 (rest_window_t, 1);
    WGroup *g = GROUP (rw);
    const int cols = r->cols, lines = r->lines;
    const int send_x = cols - 2 - 8;  // "[ Send ]"
    const int url_x = 2 + REST_METHOD_COLS + 1;
    const int plines = MAX (lines - REST_TOP_ROWS - 1, 8);
    const char *labels[REST_PAGE_COUNT + 1];
    int side, pcols, i;

    edit_window_init (&rw->window, r, &rest_window_class);
    WIDGET (rw)->get_colors = rest_window_get_colors;
    WIDGET (rw)->set_state = rest_window_set_state;
    rw->hot_color = mc_skin_color_on ("editor", "_default_", "yellow");

    // the request line; the coordinates are those in the window
    rw->method = button_new (1, 2, REST_B_METHOD, NORMAL_BUTTON, "GET", rest_window_button);
    rest_add (g, rw->method, WPOS_KEEP_LEFT | WPOS_KEEP_TOP);
    rw->url = input_new (1, url_x, input_colors, MAX (send_x - 1 - url_x, 4), "", NULL,
                         INPUT_COMPLETE_NONE);
    rest_add (g, rw->url, WPOS_KEEP_HORZ | WPOS_KEEP_TOP);
    rw->send = button_new (1, send_x, REST_B_SEND, NORMAL_BUTTON, _ ("&Send"), rest_window_button);
    rest_add (g, rw->send, WPOS_KEEP_RIGHT | WPOS_KEEP_TOP);

    for (i = 0; i < REST_PAGE_COUNT; i++)
        labels[i] = _ (rest_page_labels[i]);
    labels[REST_PAGE_COUNT] = NULL;
    rw->tabs = tabset_new (REST_TOP_ROWS, 1, 1, labels);
    tabset_set_vertical (rw->tabs, TRUE);
    // the cursor on the current tab when the tabs have the focus
    widget_want_cursor (WIDGET (rw->tabs), TRUE);
    side = 1 + tabset_get_width (rw->tabs) + 1;
    pcols = MAX (cols - side - 2, 20);
    widget_set_size (WIDGET (rw->tabs), REST_TOP_ROWS, 1, plines, side - 2);
    rest_add (g, rw->tabs, WPOS_KEEP_LEFT | WPOS_KEEP_VERT);

    // a page for each tab under the tabs; the widgets of a page placed in it once it is placed,
    // their coordinates those in the page
    rw->params =
        rest_pairs_new (REST_TOP_ROWS, side + 1, plines, pcols, _ ("Parameter"), _ ("Key"));
    rw->pages[REST_PAGE_PARAMS] = GROUP (rw->params);
    rw->headers = rest_pairs_new (REST_TOP_ROWS, side + 1, plines, pcols, _ ("Header"), _ ("Name"));
    rw->pages[REST_PAGE_HEADERS] = GROUP (rw->headers);
    for (i = 0; i < REST_PAGE_COUNT; i++)
    {
        if (rw->pages[i] == NULL)
            rw->pages[i] = rest_page_new (REST_TOP_ROWS, side + 1, plines, pcols);
        rest_add (g, rw->pages[i], WPOS_KEEP_ALL);
        WIDGET (rw->pages[i])->mouse_handler = rest_page_mouse;
        // the cursor where the widget of the page with the focus has it; else the window would
        // pass the page by and put it on the first widget that wants it, the method
        widget_set_options (WIDGET (rw->pages[i]), WOP_WANT_CURSOR, TRUE);
    }
    rest_pairs_place (rw->params);
    rest_pairs_place (rw->headers);
    rest_window_make_auth (rw, rw->pages[REST_PAGE_AUTH], plines, pcols);
    rest_window_make_body (rw, rw->pages[REST_PAGE_BODY], plines, pcols);
    rest_window_make_scripts (rw, rw->pages[REST_PAGE_SCRIPTS], plines, pcols);
    rest_window_make_settings (rw, rw->pages[REST_PAGE_SETTINGS], plines, pcols);

    rest_window_set_auth (rw, REST_AUTH_NONE);
    rest_window_set_raw_type (rw, 0);
    rest_window_set_body_mode (rw, REST_BODY_NONE);
    rest_window_show_script (rw, REST_SCRIPT_PRE);
    rest_window_set_version (rw, 0);
    for (i = 0; i < REST_PAGE_COUNT; i++)
        if (i != REST_PAGE_PARAMS)
            rest_set_visible_all (rw, WIDGET (rw->pages[i]), FALSE);

    // the URL first
    widget_select (WIDGET (rw->url));
    return rw;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * A request sent and its response not come yet, or come: Send is blocked meanwhile, a wheel turns
 * on the frame.
 *
 * @param rw   the window
 * @param busy TRUE when a request goes
 */
void
rest_window_set_busy (rest_window_t *rw, gboolean busy)
{
    if (busy && !rw->busy)
    {
        rw->busy_since = g_get_monotonic_time ();
        rw->spin = 0;
    }
    rw->busy = busy;
    widget_disable (WIDGET (rw->send), busy);
    if (widget_get_state (WIDGET (rw), WST_VISIBLE))
        widget_draw (WIDGET (rw));
}

/* --------------------------------------------------------------------------------------------- */

/**
 * The wheel a step on, while a request goes.
 *
 * @param rw the window
 */
void
rest_window_tick (rest_window_t *rw)
{
    WDialog *h;
    WMenuBar *menubar;

    if (!rw->busy)
        return;
    rw->spin++;
    if (!widget_get_state (WIDGET (rw), WST_VISIBLE))
        return;
    /* a dialog over the editor, a list of a button, a message, or a menu dropped: the wheel
       waits, the window would be drawn over them */
    h = widget_get_dialog (WIDGET (rw));
    if (h == NULL || top_dlg == NULL || top_dlg->data != h)
        return;
    menubar = menubar_find (h);
    if (menubar != NULL && menubar->is_dropped)
        return;
    widget_draw (WIDGET (rw));
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Show the page of a tab, the others hidden, and make that tab current.
 *
 * @param rw   the window
 * @param page the tab
 */
void
rest_window_show_page (rest_window_t *rw, rest_page_id_t page)
{
    int i;

    if (tabset_get_current (rw->tabs) != (int) page)
        tabset_set_current (rw->tabs, (int) page);
    for (i = 0; i < REST_PAGE_COUNT; i++)
        if (i != (int) page)
            rest_set_visible_all (rw, WIDGET (rw->pages[i]), FALSE);
    rest_set_visible_all (rw, WIDGET (rw->pages[page]), TRUE);
    // all its widgets are shown: those of the other modes are hidden again
    switch (page)
    {
    case REST_PAGE_AUTH:
        rest_window_set_auth (rw, rw->auth);
        break;
    case REST_PAGE_BODY:
        rest_window_set_body_mode (rw, rw->mode);
        break;
    case REST_PAGE_SCRIPTS:
    {
        const int script = tabset_get_current (rw->script_tabs);

        rest_window_show_script (rw, (rest_script_t) script);
        break;
    }
    default:
        break;
    }
    widget_draw (WIDGET (rw));
}

/* --------------------------------------------------------------------------------------------- */

/**
 * The type of the authorization: the values it takes, their labels and what it sends.
 *
 * @param rw   the window
 * @param auth the type
 */
void
rest_window_set_auth (rest_window_t *rw, rest_auth_t auth)
{
    const char *labels[2] = { NULL, NULL };
    const char *hint = NULL;
    int i;

    rw->auth = auth;
    button_set_text (rw->auth_type, _ (rest_auths[auth].name));
    switch (auth)
    {
    case REST_AUTH_BEARER:
        labels[0] = _ ("Token:");
        hint = _ ("Authorization: Bearer and the token go with the request");
        break;
    case REST_AUTH_BASIC:
        labels[0] = _ ("User:");
        labels[1] = _ ("Password:");
        hint = _ ("Authorization: Basic, the user and the password in base64");
        break;
    case REST_AUTH_DIGEST:
        labels[0] = _ ("User:");
        labels[1] = _ ("Password:");
        hint = _ ("libcurl answers the challenge of the server");
        break;
    case REST_AUTH_API_KEY:
        labels[0] = _ ("Header:");
        labels[1] = _ ("Value:");
        hint = _ ("The header and its value go with the request");
        break;
    default:
        hint = _ ("The request goes without an authorization");
        break;
    }
    for (i = 0; i < 2; i++)
    {
        label_set_text (rw->auth_label[i], labels[i] != NULL ? labels[i] : "");
        rest_show (rw, rw->auth_label[i], labels[i] != NULL);
        rest_show (rw, rw->auth_value[i], labels[i] != NULL);
    }
    // a password is not shown
    rw->auth_value[1]->is_password = auth == REST_AUTH_BASIC || auth == REST_AUTH_DIGEST;
    label_set_text (rw->auth_hint, hint);
}

/* --------------------------------------------------------------------------------------------- */

/**
 * The mode of the body: the widgets of that mode seen, those of the others hidden.
 *
 * @param rw   the window
 * @param mode the mode
 */
void
rest_window_set_body_mode (rest_window_t *rw, rest_body_mode_t mode)
{
    const char *hint = NULL;
    int i;

    rw->mode = mode;
    button_set_text (rw->body_mode, _ (rest_modes[mode].name));
    rest_show (rw, rw->body_type, mode == REST_BODY_RAW);
    rest_show (rw, rw->body_raw, mode == REST_BODY_RAW);
    for (i = 0; i < 2; i++)
    {
        rest_show (rw, rw->gql_label[i], mode == REST_BODY_GRAPHQL);
        rest_show (rw, rw->gql[i], mode == REST_BODY_GRAPHQL);
    }
    rest_show (rw, rw->form, mode == REST_BODY_FORM);
    rest_show (rw, rw->file_label, mode == REST_BODY_FILE);
    rest_show (rw, rw->file, mode == REST_BODY_FILE);
    if (mode == REST_BODY_NONE)
        hint = _ ("The request has no body");
    else if (mode == REST_BODY_FILE)
        hint = _ ("F4 chooses the file; its bytes are the body, a path is from the .http file");
    label_set_text (rw->body_hint, hint != NULL ? hint : "");
    rest_show (rw, rw->body_hint, hint != NULL);
    rest_window_place_graphql (rw);
}

/* --------------------------------------------------------------------------------------------- */

/**
 * The field of a script seen, the others hidden.
 *
 * @param rw     the window
 * @param script the script
 */
void
rest_window_show_script (rest_window_t *rw, rest_script_t script)
{
    int i;

    if (tabset_get_current (rw->script_tabs) != (int) script)
        tabset_set_current (rw->script_tabs, (int) script);
    for (i = 0; i < REST_SCRIPT_COUNT; i++)
        rest_show (rw, rw->scripts[i], i == (int) script);
    widget_draw (WIDGET (rw->pages[REST_PAGE_SCRIPTS]));
}

/* --------------------------------------------------------------------------------------------- */

/**
 * The request as the window has it.
 *
 * @param rw the window
 *
 * @return a floating a{sv}: title, id, method, url, params, headers and form (a(bss): on, name,
 *         value), auth_type, auth_1, auth_2, body_mode, body_type (the Content-Type), body,
 *         graphql_query, graphql_variables, body_file, pre, post, checks, follow, cookies,
 *         timeout, version
 */
GVariant *
rest_window_get_request (rest_window_t *rw)
{
    GVariantDict dict;
    char *method = button_get_text (rw->method);
    int i;

    g_variant_dict_init (&dict, NULL);
    g_variant_dict_insert (&dict, "title", "s", rw->title != NULL ? rw->title : "");
    g_variant_dict_insert (&dict, "id", "s", rw->id != NULL ? rw->id : "");
    g_variant_dict_insert (&dict, "method", "s", method);
    g_free (method);
    g_variant_dict_insert (&dict, "url", "s", input_get_ctext (rw->url));
    g_variant_dict_insert_value (&dict, "params", rest_pairs_get (rw->params));
    g_variant_dict_insert_value (&dict, "headers", rest_pairs_get (rw->headers));
    g_variant_dict_insert (&dict, "auth_type", "s", rest_auths[rw->auth].value);
    g_variant_dict_insert (&dict, "auth_1", "s", input_get_ctext (rw->auth_value[0]));
    g_variant_dict_insert (&dict, "auth_2", "s", input_get_ctext (rw->auth_value[1]));
    g_variant_dict_insert (&dict, "body_mode", "s", rest_modes[rw->mode].value);
    g_variant_dict_insert (&dict, "body_type", "s", rest_raw_types[rw->raw_type].value);
    rest_dict_take_area (&dict, "body", rw->body_raw);
    rest_dict_take_area (&dict, "graphql_query", rw->gql[0]);
    rest_dict_take_area (&dict, "graphql_variables", rw->gql[1]);
    g_variant_dict_insert_value (&dict, "form", rest_pairs_get (rw->form));
    g_variant_dict_insert (&dict, "body_file", "s", input_get_ctext (rw->file));
    for (i = 0; i < REST_SCRIPT_COUNT; i++)
        rest_dict_take_area (&dict, rest_script_keys[i], rw->scripts[i]);
    g_variant_dict_insert (&dict, "follow", "b", rw->follow->state);
    g_variant_dict_insert (&dict, "cookies", "b", rw->cookies->state);
    g_variant_dict_insert (&dict, "timeout", "s", input_get_ctext (rw->timeout));
    g_variant_dict_insert (&dict, "version", "s", rest_versions[rw->http_version].value);
    return g_variant_dict_end (&dict);
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Show a request in the window; what it does not give is empty, or as a new request has it.
 *
 * @param rw      the window
 * @param request a{sv} as rest_window_get_request () gives it, and dir: the directory of the
 *                .http file, which the dialog of the file of the body starts at; unsaved: TRUE for
 *                a request with changes its file has not
 */
void
rest_window_set_request (rest_window_t *rw, GVariant *request)
{
    GVariantDict dict;
    GVariant *v;
    char *s;
    gboolean b;
    int i, at;

    g_variant_dict_init (&dict, request);

    s = rest_dict_string (&dict, "title");
    g_free (rw->title);
    rw->title = *s != '\0' ? s : (g_free (s), NULL);
    s = rest_dict_string (&dict, "id");
    g_free (rw->id);
    rw->id = *s != '\0' ? s : (g_free (s), NULL);
    s = rest_dict_string (&dict, "dir");
    g_free (rw->dir);
    rw->dir = *s != '\0' ? s : (g_free (s), NULL);

    s = rest_dict_string (&dict, "method");
    rest_window_set_method (rw, s);
    g_free (s);
    rest_dict_input (&dict, "url", rw->url);

    v = g_variant_dict_lookup_value (&dict, "params", G_VARIANT_TYPE ("a(bss)"));
    rest_pairs_set (rw->params, v);
    if (v != NULL)
        g_variant_unref (v);
    v = g_variant_dict_lookup_value (&dict, "headers", G_VARIANT_TYPE ("a(bss)"));
    rest_pairs_set (rw->headers, v);
    if (v != NULL)
        g_variant_unref (v);
    v = g_variant_dict_lookup_value (&dict, "form", G_VARIANT_TYPE ("a(bss)"));
    rest_pairs_set (rw->form, v);
    if (v != NULL)
        g_variant_unref (v);

    s = rest_dict_string (&dict, "auth_type");
    at = rest_choice_index (rest_auths, REST_AUTH_COUNT, s);
    g_free (s);
    rest_window_set_auth (rw, at >= 0 ? (rest_auth_t) at : REST_AUTH_NONE);
    rest_dict_input (&dict, "auth_1", rw->auth_value[0]);
    rest_dict_input (&dict, "auth_2", rw->auth_value[1]);

    s = rest_dict_string (&dict, "body_type");
    at = rest_choice_index (rest_raw_types, G_N_ELEMENTS (rest_raw_types), s);
    g_free (s);
    rest_window_set_raw_type (rw, MAX (at, 0));
    rest_dict_area (&dict, "body", rw->body_raw);
    rest_dict_area (&dict, "graphql_query", rw->gql[0]);
    rest_dict_area (&dict, "graphql_variables", rw->gql[1]);
    rest_dict_input (&dict, "body_file", rw->file);
    s = rest_dict_string (&dict, "body_mode");
    at = rest_choice_index (rest_modes, REST_BODY_COUNT, s);
    g_free (s);
    rest_window_set_body_mode (rw, at >= 0 ? (rest_body_mode_t) at : REST_BODY_NONE);

    for (i = 0; i < REST_SCRIPT_COUNT; i++)
        rest_dict_area (&dict, rest_script_keys[i], rw->scripts[i]);

    if (!g_variant_dict_lookup (&dict, "follow", "b", &b))
        b = TRUE;
    rw->follow->state = b;
    if (!g_variant_dict_lookup (&dict, "cookies", "b", &b))
        b = TRUE;
    rw->cookies->state = b;
    rest_dict_input (&dict, "timeout", rw->timeout);
    s = rest_dict_string (&dict, "version");
    at = rest_choice_index (rest_versions, G_N_ELEMENTS (rest_versions), s);
    g_free (s);
    rest_window_set_version (rw, MAX (at, 0));

    if (!g_variant_dict_lookup (&dict, "unsaved", "b", &b))
        b = FALSE;
    rw->unsaved = b;
    if (rw->saved != NULL)
        g_variant_unref (rw->saved);
    rw->saved = g_variant_ref_sink (rest_window_get_request (rw));
    rw->starred = b;

    g_variant_dict_clear (&dict);
    widget_draw (WIDGET (rw));
}

/* --------------------------------------------------------------------------------------------- */

gboolean
rest_window_modified (rest_window_t *rw)
{
    GVariant *now;
    GVariantIter iter;
    const char *key;
    GVariant *value;
    gboolean modified = FALSE;

    if (rw->unsaved)
        return TRUE;
    if (rw->saved == NULL)
        return FALSE;
    now = g_variant_ref_sink (rest_window_get_request (rw));
    g_variant_iter_init (&iter, rw->saved);
    while (!modified && g_variant_iter_next (&iter, "{&sv}", &key, &value))
    {
        GVariant *v = g_variant_lookup_value (now, key, NULL);

        modified = v == NULL || !g_variant_equal (v, value);
        if (v != NULL)
            g_variant_unref (v);
        g_variant_unref (value);
    }
    g_variant_unref (now);
    return modified;
}

/* --------------------------------------------------------------------------------------------- */

void
rest_window_update_modified (rest_window_t *rw)
{
    const gboolean modified = rest_window_modified (rw);

    if (modified == rw->starred)
        return;
    rw->starred = modified;
    if (widget_get_state (WIDGET (rw), WST_VISIBLE))
        widget_draw (WIDGET (rw));
}

/* --------------------------------------------------------------------------------------------- */

/**
 * A field of several lines of the window by its index: 0 the raw body, 1 the query of GraphQL,
 * 2 its variables, 3 to 5 the scripts.
 */
WTextArea *
rest_window_area (const rest_window_t *rw, int index)
{
    switch (index)
    {
    case 0:
        return rw->body_raw;
    case 1:
    case 2:
        return rw->gql[index - 1];
    default:
        return index >= 3 && index < REST_AREA_COUNT ? rw->scripts[index - 3] : NULL;
    }
}

/* --------------------------------------------------------------------------------------------- */

/* The index of a field of several lines, -1 for a widget that is none */
int
rest_window_area_index (const rest_window_t *rw, const WTextArea *area)
{
    int i;

    for (i = 0; area != NULL && i < REST_AREA_COUNT; i++)
        if (rest_window_area (rw, i) == area)
            return i;
    return -1;
}

/* --------------------------------------------------------------------------------------------- */

/* The name of the file of a field in the editor: its extension gives its syntax */
const char *
rest_window_area_file (const rest_window_t *rw, int index)
{
    if (index == 0)
        return rest_raw_files[rw->raw_type];
    return index > 0 && index < REST_AREA_COUNT ? rest_area_files[index] : NULL;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * A field given to the editor is read only while the editor has it: the text comes back when the
 * file is saved there.
 */
void
rest_window_lock_area (rest_window_t *rw, int index, gboolean locked)
{
    WTextArea *area = rest_window_area (rw, index);

    if (area == NULL)
        return;
    rw->locked[index] = locked;
    textarea_set_read_only (area, locked);
    widget_draw (WIDGET (area));
}

/* --------------------------------------------------------------------------------------------- */
