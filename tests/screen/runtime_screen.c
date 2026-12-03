/*
   The screen a runtime package describes, on the screen: its cells, its table pulled page by
   page, its keys, changed and closed by the package while it runs

   Copyright (C) 2026
   Ilia Maslakov <il.smind@gmail.com>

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

#define TEST_SUITE_NAME "/screen/runtime"

#include "tests/mctest.h"

#include <signal.h>
#include <unistd.h>

#include "lib/event.h"
#include "lib/event-types.h"
#include "lib/widget.h"

#include "src/runtime-screen.h"

#include "tests/screen/screen.h"

/* --------------------------------------------------------------------------------------------- */

#define SCR_ROWS 24
#define SCR_COLS 80

/* the keys of the terminal of the test */
#define T_F1      "\033OP"
#define T_F2      "\033OQ"
#define T_F3      "\033OR"
#define T_F4      "\033OS"
#define T_F5      "\033[15~"
#define T_F6      "\033[17~"
#define T_F7      "\033[18~"
#define T_F10     "\033[21~"
#define T_DOWN    "\033OB"
#define T_RIGHT   "\033OC"
#define T_END     "\033OF"
#define T_ENTER   "\r"
#define T_TAB     "\t"
#define T_CTRLX   "\030"

#define SCREEN_ID 7

/* the rows of the table of the package */
#define TABLE_ROWS 12

/* what the package was told, one line a call */
static GString *told;
/* the screen as an action of the package saw it, one a snap */
static GPtrArray *snaps;
static int responses_freed;
/* the help asked for */
static GString *helps;
/* what the screen answered to calls the package made while it ran */
static GString *answers;
/* the table of the package: its rows known or not */
static gint64 table_rows_count;

/* --------------------------------------------------------------------------------------------- */

static const mc_runtime_screen_column_t columns[] = {
    { "name", "Name", MC_RUNTIME_SCREEN_ALIGN_LEFT, 8, TRUE, MC_RUNTIME_SCREEN_COLUMN_TEXT },
    { "ok", NULL, MC_RUNTIME_SCREEN_ALIGN_CENTER, 3, FALSE, MC_RUNTIME_SCREEN_COLUMN_CHECK },
    { "size", "Size", MC_RUNTIME_SCREEN_ALIGN_RIGHT, 6, FALSE, MC_RUNTIME_SCREEN_COLUMN_TEXT },
};

static mc_runtime_screen_table_t table = {
    sizeof (mc_runtime_screen_table_t), columns, G_N_ELEMENTS (columns), TABLE_ROWS, 5,
};

static mc_runtime_dialog_control_t c_label = { .type = MC_RUNTIME_DIALOG_LABEL,
                                               .id = "lbl",
                                               .text = "First label" };
static mc_runtime_dialog_control_t c_input = { .type = MC_RUNTIME_DIALOG_INPUT,
                                               .id = "in",
                                               .value = "typed" };
static mc_runtime_dialog_control_t c_check = { .type = MC_RUNTIME_DIALOG_CHECKBOX,
                                               .id = "chk",
                                               .label = "Flag" };
static mc_runtime_dialog_control_t c_table = { .type = MC_RUNTIME_DIALOG_TABLE,
                                               .id = "tbl",
                                               .table = &table };
static mc_runtime_dialog_control_t c_text = { .type = MC_RUNTIME_DIALOG_TEXT,
                                              .id = "txt",
                                              .text = "Text line one\nText line two" };
static mc_runtime_dialog_control_t c_sep = { .type = MC_RUNTIME_DIALOG_SEPARATOR, .id = "sep" };
static mc_runtime_dialog_control_t c_state = { .type = MC_RUNTIME_DIALOG_STATUS,
                                               .id = "st",
                                               .text = "Second status" };

static mc_runtime_screen_cell_spec_t row0[] = {
    { 20, 0, &c_label },
    { 0, 1, &c_input },
    { 12, 0, &c_check },
};
static mc_runtime_screen_cell_spec_t row1[] = {
    { 0, 2, &c_table },
    { 0, 1, &c_text },
};
static mc_runtime_screen_cell_spec_t row2[] = { { 0, 1, &c_sep } };
static mc_runtime_screen_cell_spec_t row3[] = { { 0, 1, &c_state } };

static mc_runtime_screen_row_t rows[] = {
    { 1, 0, row0, G_N_ELEMENTS (row0) },
    { 0, 1, row1, G_N_ELEMENTS (row1) },
    { 1, 0, row2, G_N_ELEMENTS (row2) },
    { 1, 0, row3, G_N_ELEMENTS (row3) },
};

static mc_runtime_screen_key_t keys[] = {
    { "f2", "Snap", "snap" },  { "f3", "Change", "update" }, { "f4", NULL, "resize" },
    { "f5", "Help", "help" },  { "f6", "Ask", "closereq" },  { "f7", "Shut", "shut" },
    { "ctrl-x", NULL, "ext" }, { "f10", "Quit", "close" },   { NULL, "None", "nothing" },
};

static mc_runtime_screen_t spec = {
    sizeof (mc_runtime_screen_t),
    "The screen",
    NULL,
    "[Screen]",
    "Status line",
    rows,
    G_N_ELEMENTS (rows),
    keys,
    G_N_ELEMENTS (keys),
    NULL,
    MC_RUNTIME_SCREEN_PALETTE_DIALOG,
};

static gboolean screen_dispatch (mc_runtime_plugin_context_t *context, guint64 screen_id,
                                 mc_runtime_screen_operation_t operation,
                                 const mc_runtime_screen_request_t *request,
                                 mc_runtime_screen_response_t *response, const char **error);
static void screen_response_free (mc_runtime_plugin_context_t *context,
                                  mc_runtime_screen_response_t *response);

static mc_runtime_screen_descriptor_t descriptor = {
    sizeof (mc_runtime_screen_descriptor_t),
    1,
    SCREEN_ID,
    &spec,
    screen_dispatch,
    screen_response_free,
};

/* --------------------------------------------------------------------------------------------- */

static void
snap (void)
{
    GString *s = g_string_new ("");
    int row;

    for (row = 0; row < LINES; row++)
    {
        char *line = screen_row (row);

        g_string_append_printf (s, "%2d|%s\n", row, line);
        g_free (line);
    }
    g_ptr_array_add (snaps, g_string_free (s, FALSE));
}

/* --------------------------------------------------------------------------------------------- */

static const char *
snapped (guint i)
{
    ck_assert_uint_lt (i, snaps->len);
    return g_ptr_array_index (snaps, i);
}

/* --------------------------------------------------------------------------------------------- */

#define ck_snap_has(i, text)                                                                       \
    ck_assert_msg (strstr (snapped (i), (text)) != NULL, "not in snap %d: %s\n%s", (int) (i),      \
                   (text), snapped (i))

/* --------------------------------------------------------------------------------------------- */

static void
patch_answer (const char *control, const char *text, const char *value)
{
    mc_runtime_screen_patch_t patch = { 0 };
    const char *error = NULL;

    patch.struct_size = sizeof (patch);
    patch.control_id = control;
    patch.text = text;
    patch.value = value;
    if (runtime_screen_update (NULL, SCREEN_ID, &patch, &error))
        g_string_append_printf (answers, "%s ok;", control != NULL ? control : "-");
    else
        g_string_append_printf (answers, "%s %s;", control != NULL ? control : "-", error);
}

/* --------------------------------------------------------------------------------------------- */

/* the package changes what the screen shows */
static void
package_update (void)
{
    mc_runtime_screen_patch_t patch = { 0 };
    const char *error = NULL;

    patch_answer (NULL, "Changed status", NULL);
    patch_answer ("lbl", "New label", NULL);
    patch_answer ("st", "New state", NULL);
    patch_answer ("in", NULL, "retyped");
    patch_answer ("chk", NULL, "true");
    patch_answer ("txt", "Other text", NULL);
    patch_answer ("sep", "nothing to change", NULL);
    patch_answer ("nope", "x", NULL);

    // the table: dropped, its rows counted again and the cursor on the fourth
    patch.struct_size = sizeof (patch);
    patch.control_id = "tbl";
    patch.invalidate = TRUE;
    patch.has_row_count = TRUE;
    patch.row_count = TABLE_ROWS - 2;
    patch.has_row = TRUE;
    patch.row = 3;
    ck_assert (runtime_screen_update (NULL, SCREEN_ID, &patch, &error));
    // a patch too short for the screen to read
    patch.struct_size = 1;
    ck_assert (!runtime_screen_update (NULL, SCREEN_ID, &patch, &error));
    g_string_append_printf (answers, "short %s;", error);
    ck_assert (!runtime_screen_update (NULL, SCREEN_ID, NULL, &error));
    // a screen of the id is running already
    ck_assert (!runtime_screen_run (NULL, &descriptor, &error));
    g_string_append_printf (answers, "again %s;", error);
}

/* --------------------------------------------------------------------------------------------- */

static void
package_resize (void)
{
    // the size the terminal has: the screen laid out again all the same
    dialog_change_screen_size ();
}

/* --------------------------------------------------------------------------------------------- */

static void
rows_answer (const mc_runtime_screen_request_t *request, mc_runtime_screen_response_t *response)
{
    gint64 last = table_rows_count >= 0 ? table_rows_count : TABLE_ROWS;
    guint n = 0, i;
    mc_runtime_screen_cell_t *cells;

    if (request->first < last)
        n = (guint) MIN ((gint64) request->count, last - request->first);
    cells = g_new0 (mc_runtime_screen_cell_t, (gsize) n * 3 + 1);
    for (i = 0; i < n; i++)
    {
        gint64 r = request->first + i;

        cells[i * 3].text = g_strdup_printf ("row%02d", (int) r);
        cells[i * 3].color = r == 1 ? "yellow;blue" : r == 2 ? "red" : NULL;
        cells[i * 3 + 1].text = g_strdup (r % 2 == 0 ? "1" : "0");
        cells[i * 3 + 2].text = g_strdup_printf ("%d", (int) r * 10);
    }
    response->cells = cells;
    response->rows_count = n;
    response->columns_count = 3;
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
screen_dispatch (mc_runtime_plugin_context_t *context, guint64 screen_id,
                 mc_runtime_screen_operation_t operation,
                 const mc_runtime_screen_request_t *request, mc_runtime_screen_response_t *response,
                 const char **error)
{
    const char *where = request->control_id != NULL ? request->control_id : "-";

    (void) context;
    (void) error;
    ck_assert_uint_eq (screen_id, SCREEN_ID);

    switch (operation)
    {
    case MC_RUNTIME_SCREEN_ROWS:
        g_string_append_printf (told, "rows %s %d %u\n", where, (int) request->first,
                                request->count);
        rows_answer (request, response);
        break;
    case MC_RUNTIME_SCREEN_SET_CHECKED:
        g_string_append_printf (told, "check %d %d %d\n", (int) request->row, request->column,
                                request->value);
        break;
    case MC_RUNTIME_SCREEN_KEY:
        g_string_append_printf (told, "key %s %s %d\n", request->key_name, where,
                                (int) request->row);
        // the package takes q, the rest goes on
        response->handled = request->key_name != NULL && strcmp (request->key_name, "q") == 0;
        break;
    case MC_RUNTIME_SCREEN_ENTER:
        g_string_append_printf (told, "enter %s %d\n", where, (int) request->row);
        break;
    case MC_RUNTIME_SCREEN_ROW_CHANGED:
        g_string_append_printf (told, "row %d\n", (int) request->row);
        break;
    case MC_RUNTIME_SCREEN_RESIZE:
        g_string_append_printf (told, "resize %ux%u\n", request->columns, request->lines);
        break;
    case MC_RUNTIME_SCREEN_CLOSE:
        g_string_append (told, "close\n");
        break;
    case MC_RUNTIME_SCREEN_ACTION:
        g_string_append_printf (told, "action %s %s %d %d\n", request->action, where,
                                (int) request->row, request->column);
        if (strcmp (request->action, "snap") == 0)
            snap ();
        else if (strcmp (request->action, "update") == 0)
            package_update ();
        else if (strcmp (request->action, "resize") == 0)
            package_resize ();
        else if (strcmp (request->action, "closereq") == 0)
            response->close = TRUE;
        else if (strcmp (request->action, "shut") == 0)
        {
            const char *e = NULL;

            ck_assert (runtime_screen_close (NULL, SCREEN_ID, &e));
            // closing already: nothing more to do
            ck_assert (runtime_screen_close (NULL, SCREEN_ID, &e));
        }
        else if (strcmp (request->action, "fail") == 0)
            return FALSE;
        break;
    default:
        break;
    }
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

static void
screen_response_free (mc_runtime_plugin_context_t *context, mc_runtime_screen_response_t *response)
{
    guint i;

    (void) context;
    responses_freed++;
    if (response->cells != NULL)
    {
        for (i = 0; i < response->rows_count * response->columns_count; i++)
            g_free ((char *) response->cells[i].text);
        g_free ((void *) response->cells);
    }
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
help_asked (const gchar *group, const gchar *name, gpointer init_data, gpointer data)
{
    const ev_help_t *help = data;

    (void) group;
    (void) name;
    (void) init_data;
    g_string_append_printf (helps, "%s;", help->node);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

/* A screen nobody answers waits for a key for ever */
static void
hung (int sig)
{
    int row;

    (void) sig;
    fprintf (stderr, "the test hangs: the screen\n");
    for (row = 0; row < LINES; row++)
    {
        char *line = screen_row (row);

        fprintf (stderr, "%2d|%s\n", row, line);
        g_free (line);
    }
    fprintf (stderr, "told:\n%s", told->str);
    abort ();
}

/* --------------------------------------------------------------------------------------------- */

static void
setup (void)
{
    screen_open (SCR_ROWS, SCR_COLS);
    ck_assert (mc_event_init (NULL));
    ck_assert (mc_event_add (MCEVENT_GROUP_CORE, "help", help_asked, NULL, NULL));
    told = g_string_new ("");
    helps = g_string_new ("");
    answers = g_string_new ("");
    snaps = g_ptr_array_new_with_free_func (g_free);
    responses_freed = 0;
    table_rows_count = TABLE_ROWS;
    table.row_count = TABLE_ROWS;
    spec.focus = NULL;
    spec.palette = MC_RUNTIME_SCREEN_PALETTE_DIALOG;
    signal (SIGALRM, hung);
    alarm (10);
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    alarm (0);
    g_ptr_array_free (snaps, TRUE);
    g_string_free (told, TRUE);
    g_string_free (helps, TRUE);
    g_string_free (answers, TRUE);
    (void) mc_event_deinit (NULL);
    screen_close ();
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
run (const char *keys_typed)
{
    const char *error = NULL;
    gboolean ok;

    screen_type (keys_typed);
    ok = runtime_screen_run (NULL, &descriptor, &error);
    ck_assert_msg (ok, "%s", error);
    return ok;
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* the screen as it comes: the status line, the cells of every row, the table with its rows and
   the keys on the bar; F10 closes it, and the package is told */
START_TEST (test_shown)
{
    run (T_F2 T_F10);
    ck_snap_has (0, "Status line");
    ck_snap_has (0, "First label");
    ck_snap_has (0, "typed");
    ck_snap_has (0, "[ ] Flag");
    ck_snap_has (0, "Name");
    ck_snap_has (0, "Size");
    ck_snap_has (0, "row00");
    ck_snap_has (0, "Text line one");
    ck_snap_has (0, "Second status");
    ck_snap_has (0, "Snap");
    ck_snap_has (0, "Quit");
    ck_assert_msg (strstr (told->str, "rows tbl 0 5\n") != NULL, "%s", told->str);
    ck_assert_msg (g_str_has_suffix (told->str, "close\n"), "%s", told->str);
    ck_assert_int_gt (responses_freed, 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the table: the row moved is told, Space on its check column is told, Enter is told, a key it
   does not take goes to the package with where it was; End pulls the last page */
START_TEST (test_table)
{
    run (T_DOWN T_RIGHT " " T_ENTER "q"
                        "z" T_CTRLX T_END T_F2 T_F10);
    ck_assert_msg (strstr (told->str, "row 1\n") != NULL, "%s", told->str);
    ck_assert_msg (strstr (told->str, "check 1 1 1\n") != NULL, "%s", told->str);
    ck_assert_msg (strstr (told->str, "enter tbl 1\n") != NULL, "%s", told->str);
    ck_assert_msg (strstr (told->str, "key q tbl 1\n") != NULL, "%s", told->str);
    ck_assert_msg (strstr (told->str, "key z tbl 1\n") != NULL, "%s", told->str);
    ck_assert_msg (strstr (told->str, "action ext tbl 1 ") != NULL, "%s", told->str);
    ck_assert_msg (strstr (told->str, "rows tbl 10 5\n") != NULL, "%s", told->str);
    ck_snap_has (0, "row11");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the text cell scrolls but takes no letter: that goes to the package, from the text */
START_TEST (test_text)
{
    run (T_TAB T_DOWN "y" T_F10);
    ck_assert_msg (strstr (told->str, "key y txt -1\n") != NULL, "%s", told->str);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the package changes the screen while it runs: every kind of cell, the status line, the
   table; a control it does not have, a short patch and a second screen of the id refused */
START_TEST (test_update)
{
    run (T_F3 T_F2 T_F10);
    ck_assert_str_eq (answers->str,
                      "- ok;lbl ok;st ok;in ok;chk ok;txt ok;sep ok;"
                      "nope no_such_control;short invalid_argument;"
                      "again already_running;");
    ck_snap_has (0, "Changed status");
    ck_snap_has (0, "New label");
    ck_snap_has (0, "New state");
    ck_snap_has (0, "retyped");
    ck_snap_has (0, "[x] Flag");
    ck_snap_has (0, "Other text");
    ck_snap_has (0, "row03");
    ck_assert (strstr (snapped (0), "row11") == NULL);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F1 and the help action open the help of the screen; the size of the terminal looked at again
   lays it out again and tells the package */
START_TEST (test_help_and_resize)
{
    run (T_F1 T_F5 T_F4 T_F2 T_F10);
    ck_assert_str_eq (helps->str, "[Screen];[Screen];");
    ck_assert_msg (strstr (told->str, "resize 80x24\n") != NULL, "%s", told->str);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the package closes the screen: by its answer, or by the call while it runs */
START_TEST (test_package_closes)
{
    const char *error = NULL;

    run (T_F6);
    ck_assert_msg (g_str_has_suffix (told->str, "close\n"), "%s", told->str);
    g_string_truncate (told, 0);
    run (T_F7);
    ck_assert_msg (g_str_has_suffix (told->str, "close\n"), "%s", told->str);
    // gone: nothing to change or close
    ck_assert (!runtime_screen_close (NULL, SCREEN_ID, &error));
    ck_assert_str_eq (error, "closed");
    error = NULL;
    ck_assert (!runtime_screen_update (NULL, SCREEN_ID, NULL, &error));
    ck_assert_str_eq (error, "closed");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the colors of the editor, the input focused first */
START_TEST (test_editor_palette)
{
    spec.palette = MC_RUNTIME_SCREEN_PALETTE_EDITOR;
    spec.focus = "in";
    run ("q" T_F10);
    ck_assert_msg (strstr (told->str, "key q in -1\n") == NULL, "%s", told->str);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a table that does not say how many rows it has: the rows asked for until a page is short */
START_TEST (test_rows_unknown)
{
    table.row_count = -1;
    table_rows_count = 7;
    run (T_F2 T_END T_F2 T_F10);
    ck_snap_has (0, "row00");
    ck_snap_has (1, "row06");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* what is not a screen is refused, and nothing is shown */
START_TEST (test_refused)
{
    mc_runtime_screen_descriptor_t d = descriptor;
    mc_runtime_screen_t s = spec;
    mc_runtime_screen_row_t r[1];
    mc_runtime_screen_cell_spec_t cells[2];
    mc_runtime_dialog_control_t button = { .type = MC_RUNTIME_DIALOG_BUTTON, .id = "b" };
    mc_runtime_dialog_control_t no_id = { .type = MC_RUNTIME_DIALOG_LABEL };
    mc_runtime_dialog_control_t no_table = { .type = MC_RUNTIME_DIALOG_TABLE, .id = "t" };
    const char *error = NULL;

#define ck_refused(desc, what)                                                                     \
    do                                                                                             \
    {                                                                                              \
        error = NULL;                                                                              \
        ck_assert (!runtime_screen_run (NULL, (desc), &error));                                    \
        ck_assert_str_eq (error, (what));                                                          \
    }                                                                                              \
    while (0)

    ck_refused (NULL, "invalid_argument");
    d.struct_size = 1;
    ck_refused (&d, "invalid_argument");
    d = descriptor;
    d.dispatch = NULL;
    ck_refused (&d, "invalid_argument");
    d = descriptor;
    d.spec = &s;
    s.rows_count = 0;
    ck_refused (&d, "invalid_argument");
    s.rows_count = 1;
    s.keys_count = 65;
    ck_refused (&d, "invalid_argument");
    s.keys_count = 0;
    s.rows = r;
    r[0] = rows[0];
    r[0].cells_count = 0;
    ck_refused (&d, "invalid_row");
    r[0].cells = cells;
    r[0].cells_count = 1;
    cells[0] = row0[0];
    cells[0].control = &button;
    ck_refused (&d, "unsupported_control");
    cells[0].control = &no_id;
    ck_refused (&d, "invalid_control");
    cells[0].control = &no_table;
    ck_refused (&d, "invalid_table");
    cells[0] = row0[0];
    cells[1] = row0[0];
    r[0].cells_count = 2;
    ck_refused (&d, "duplicate_control");
    ck_assert_str_eq (told->str, "");
#undef ck_refused
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_set_timeout (tc_core, 30);
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_shown);
    tcase_add_test (tc_core, test_table);
    tcase_add_test (tc_core, test_text);
    tcase_add_test (tc_core, test_update);
    tcase_add_test (tc_core, test_help_and_resize);
    tcase_add_test (tc_core, test_package_closes);
    tcase_add_test (tc_core, test_editor_palette);
    tcase_add_test (tc_core, test_rows_unknown);
    tcase_add_test (tc_core, test_refused);

    return mctest_run_all (tc_core);
}
