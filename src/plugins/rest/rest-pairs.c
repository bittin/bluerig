/*
   The REST client of the editor: a page of pairs of a request.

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
 *  \brief Source: a page of pairs of a request of the REST client
 *
 *  The parameters of the query and the headers: a table of pairs, on, key and value, in a group
 *  of its own, the page of a tab of the window of a request.  The keys of the lists of bluerig:
 *  Ins adds a pair, Enter or F4 changes it, Del or F8 deletes it, Space switches it.  A pair is
 *  changed in a dialog of its key and its value.
 */

#include <config.h>

#include "lib/global.h"
#include "lib/tty/tty.h"
#include "lib/tty/key.h"
#include "lib/widget.h"

#include "rest-window.h"
#include "rest-pairs.h"

/*** global variables ****************************************************************************/

/*** file scope macro definitions ****************************************************************/

#define REST_PAIRS_COLS 3

/*** file scope type declarations ****************************************************************/

/*** forward declarations (file scope functions) *************************************************/

/*** file scope variables ************************************************************************/

/* --------------------------------------------------------------------------------------------- */
/*** file scope functions ************************************************************************/
/* --------------------------------------------------------------------------------------------- */

static int
rest_pairs_rows (const void *data)
{
    return (int) ((const GPtrArray *) data)->len;
}

/* --------------------------------------------------------------------------------------------- */

static const char *
rest_pairs_text (const void *data, int row, int col)
{
    const rest_pair_t *p =
        (const rest_pair_t *) g_ptr_array_index ((const GPtrArray *) data, (guint) row);

    return col == 1 ? p->key : col == 2 ? p->value : "";
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
rest_pairs_checked (const void *data, int row, int col)
{
    (void) col;
    return ((const rest_pair_t *) g_ptr_array_index ((const GPtrArray *) data, (guint) row))->on;
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_pairs_set_checked (void *data, int row, int col, gboolean val)
{
    (void) col;
    ((rest_pair_t *) g_ptr_array_index ((GPtrArray *) data, (guint) row))->on = val;
}

/* --------------------------------------------------------------------------------------------- */

/* The dialog of a pair: TRUE when it is given, its key not empty */
static gboolean
rest_pairs_dialog (const rest_pairs_t *page, rest_pair_t *pair)
{
    char *key = NULL, *value = NULL;
    gboolean on = pair->on;
    int ret;

    {
        quick_widget_t widgets[] = {
            QUICK_LABELED_INPUT (_ ("Key:"), input_label_above, pair->key, NULL, &key, NULL, FALSE,
                                 FALSE, INPUT_COMPLETE_NONE),
            QUICK_LABELED_INPUT (_ ("Value:"), input_label_above, pair->value, NULL, &value, NULL,
                                 FALSE, FALSE, INPUT_COMPLETE_NONE),
            QUICK_CHECKBOX (_ ("&On: sent with the request"), &on, NULL),
            QUICK_BUTTONS_OK_CANCEL,
            QUICK_END,
        };
        quick_dialog_t qdlg = {
            .rect = { -1, -1, 0, MIN (64, COLS - 4) },
            .title = page->what,
            .help = REST_HELP_NODE,
            .help_file = REST_HELP_FILE,
            .widgets = widgets,
            .callback = NULL,
            .mouse_callback = NULL,
        };

        ret = quick_dialog (&qdlg);
    }

    if (ret == B_CANCEL || key == NULL || *g_strstrip (key) == '\0')
    {
        g_free (key);
        g_free (value);
        return FALSE;
    }
    g_free (pair->key);
    pair->key = key;
    g_free (pair->value);
    pair->value = value != NULL ? value : g_strdup ("");
    pair->on = on;
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_pairs_redraw (rest_pairs_t *page)
{
    widget_draw (WIDGET (page));
}

/* --------------------------------------------------------------------------------------------- */

static cb_ret_t
rest_pairs_callback (Widget *w, Widget *sender, widget_msg_t msg, int parm, void *data)
{
    rest_pairs_t *page = (rest_pairs_t *) w;

    switch (msg)
    {
    case MSG_NOTIFY:
        // Enter on a row of the table
        if (sender == WIDGET (page->table) && parm == CK_Enter)
        {
            rest_pairs_edit (page);
            return MSG_HANDLED;
        }
        return rest_page_callback (w, sender, msg, parm, data);

    case MSG_KEY:
        if (rest_page_callback (w, sender, msg, parm, data) == MSG_HANDLED)
            return MSG_HANDLED;
        switch (parm)
        {
        case KEY_IC:
            rest_pairs_add (page);
            return MSG_HANDLED;
        case KEY_DC:
            rest_pairs_delete (page);
            return MSG_HANDLED;
        default:
            return MSG_NOT_HANDLED;
        }

    case MSG_DESTROY:
        g_ptr_array_free (page->pairs, TRUE);
        g_free (page->what);
        return rest_page_callback (w, sender, msg, parm, data);

    default:
        return rest_page_callback (w, sender, msg, parm, data);
    }
}

/* --------------------------------------------------------------------------------------------- */
/*** public functions ****************************************************************************/
/* --------------------------------------------------------------------------------------------- */

rest_pair_t *
rest_pair_new (gboolean on, const char *key, const char *value)
{
    rest_pair_t *p = g_new (rest_pair_t, 1);

    p->on = on;
    p->key = g_strdup (key != NULL ? key : "");
    p->value = g_strdup (value != NULL ? value : "");
    return p;
}

/* --------------------------------------------------------------------------------------------- */

void
rest_pair_free (gpointer data)
{
    rest_pair_t *p = (rest_pair_t *) data;

    g_free (p->key);
    g_free (p->value);
    g_free (p);
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Make a page of pairs, empty.
 *
 * @param y, x, lines, cols where the page is in the window
 * @param what      the title of the dialog of a pair: "Parameter"
 * @param key_title the title of the column of the keys: "Key", "Name"
 *
 * @return the page, to be added to the window before the widgets are placed
 */
rest_pairs_t *
rest_pairs_new (int y, int x, int lines, int cols, const char *what, const char *key_title)
{
    rest_pairs_t *page = g_new0 (rest_pairs_t, 1);
    const WRect r = { y, x, lines, cols };
    table_column_def_t defs[REST_PAIRS_COLS] = {
        { 3, J_LEFT, TABLE_COL_CHECK },
        { 0, J_LEFT_FIT, TABLE_COL_TEXT },
        { 0, J_LEFT_FIT, TABLE_COL_TEXT },
    };
    const char *titles[REST_PAIRS_COLS + 1];
    table_datasource_t ds = { 0 };

    group_init (GROUP (page), &r, rest_pairs_callback, NULL);
    WIDGET (page)->options |= WOP_SELECTABLE;
    page->pairs = g_ptr_array_new_with_free_func (rest_pair_free);
    page->what = g_strdup (what);

    titles[0] = "";
    titles[1] = key_title;
    titles[2] = _ ("Value");
    titles[REST_PAIRS_COLS] = NULL;
    // the coordinates of the widgets are those in the page
    page->table = table_new (0, 1, MAX (lines - 2, 2), MAX (cols - 2, 10), REST_PAIRS_COLS, defs);
    table_set_column_sizing (page->table, 1, 20, TRUE);
    table_set_column_sizing (page->table, 2, 20, TRUE);
    table_set_header (page->table, titles);
    ds.get_nrows = rest_pairs_rows;
    ds.get_text = rest_pairs_text;
    ds.get_checked = rest_pairs_checked;
    ds.set_checked = rest_pairs_set_checked;
    ds.data = page->pairs;
    table_set_datasource (page->table, ds);
    page->table->scrollbar = TRUE;

    page->hint = label_new (MAX (lines - 1, 1), 1,
                            _ ("Ins add   Enter, F4 change   Del, F8 delete   Space on/off"));
    // as wide as the page: a longer text is cut, not drawn over what is beside the page
    page->hint->auto_adjust_cols = FALSE;
    WIDGET (page->hint)->rect.cols = MAX (cols - 2, 1);
    return page;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Put the widgets of a page in it: the page has to be in its window first, where it is placed.
 *
 * @param page the page
 */
void
rest_pairs_place (rest_pairs_t *page)
{
    WGroup *g = GROUP (page);

    group_add_widget_autopos (g, page->table, WPOS_KEEP_ALL, NULL);
    group_add_widget_autopos (g, page->hint, WPOS_KEEP_HORZ | WPOS_KEEP_BOTTOM, NULL);
    widget_select (WIDGET (page->table));
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Add a pair, after the dialog of its key and its value; the cursor goes to it.
 *
 * @param page the page
 */
void
rest_pairs_add (rest_pairs_t *page)
{
    rest_pair_t *p = rest_pair_new (TRUE, "", "");

    if (!rest_pairs_dialog (page, p))
    {
        rest_pair_free (p);
        return;
    }
    g_ptr_array_add (page->pairs, p);
    table_set_current (page->table, (int) page->pairs->len - 1);
    rest_pairs_redraw (page);
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Change the pair under the cursor in the dialog of its key and its value; with none, add one.
 *
 * @param page the page
 */
void
rest_pairs_edit (rest_pairs_t *page)
{
    const int row = table_get_current (page->table);

    if (row < 0 || (guint) row >= page->pairs->len)
    {
        rest_pairs_add (page);
        return;
    }
    if (rest_pairs_dialog (page, (rest_pair_t *) g_ptr_array_index (page->pairs, (guint) row)))
        rest_pairs_redraw (page);
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Delete the pair under the cursor.
 *
 * @param page the page
 */
void
rest_pairs_delete (rest_pairs_t *page)
{
    const int row = table_get_current (page->table);

    if (row < 0 || (guint) row >= page->pairs->len)
        return;
    g_ptr_array_remove_index (page->pairs, (guint) row);
    table_set_current (page->table, MIN (row, (int) page->pairs->len - 1));
    rest_pairs_redraw (page);
}

/* --------------------------------------------------------------------------------------------- */

/**
 * The pairs of a page.
 *
 * @param page the page
 *
 * @return a floating a(bss): on, key, value of each pair, in their order
 */
GVariant *
rest_pairs_get (const rest_pairs_t *page)
{
    GVariantBuilder b;
    guint i;

    g_variant_builder_init (&b, G_VARIANT_TYPE ("a(bss)"));
    for (i = 0; i < page->pairs->len; i++)
    {
        const rest_pair_t *p = (const rest_pair_t *) g_ptr_array_index (page->pairs, i);

        g_variant_builder_add (&b, "(bss)", p->on, p->key, p->value);
    }
    return g_variant_builder_end (&b);
}

/* --------------------------------------------------------------------------------------------- */

/**
 * The pairs of a page from an a(bss), those it had gone; the cursor on the first.
 *
 * @param page  the page
 * @param pairs a(bss): on, key, value of each pair; NULL for none
 */
void
rest_pairs_set (rest_pairs_t *page, GVariant *pairs)
{
    g_ptr_array_set_size (page->pairs, 0);
    if (pairs != NULL)
    {
        GVariantIter iter;
        gboolean on;
        const char *key, *value;

        g_variant_iter_init (&iter, pairs);
        while (g_variant_iter_next (&iter, "(b&s&s)", &on, &key, &value))
            g_ptr_array_add (page->pairs, rest_pair_new (on, key, value));
    }
    table_set_current (page->table, 0);
    rest_pairs_redraw (page);
}

/* --------------------------------------------------------------------------------------------- */
