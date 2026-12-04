/*
   The terminal of the editor on the screen, closer: the output marked and taken by the keys and
   by the mouse, the cursor moved over it, the view scrolled and cleared, a text pasted, the line
   the shell is typing read and cleared, the search typed on the top row, the window resized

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

#define TEST_SUITE_NAME "/screen/mcterm"

#include "tests/mctest.h"

#include "lib/shell.h"

#include "tests/screen/editor.h"

#include "lib/plugin-service.h"

#include "src/mcterm/mcterm.h"

/* --------------------------------------------------------------------------------------------- */

/* the terminal, a module of its own in bluerig, built into the test */
const mc_editor_plugin_t *mc_editor_plugin_register (void);

/* the shell of the user, as bluerig finds it */
static mc_shell_t shell = { SHELL_NONE, NULL, NULL, NULL };

/* --------------------------------------------------------------------------------------------- */

/* sh in a home of the test, at the prompt "$ " */
static void
setup (void)
{
    editor_setup ("work");
    g_free (shell.path);
    shell.path = g_find_program_in_path ("sh");
    shell.type = SHELL_SH;
    shell.name = "sh";
    mc_global.shell = &shell;
    g_setenv ("PS1", "$ ", TRUE);
    ck_assert (g_chdir (top) == 0);
    (void) mc_editor_plugin_add (mc_editor_plugin_register ());
    editor_start ();
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    mc_global.shell = NULL;
    editor_teardown ();
}

/* --------------------------------------------------------------------------------------------- */

/* the terminal of the window in front */
static WMcTerm *
term (void)
{
    Widget *win = WIDGET (GROUP (dlg)->current->data);

    return (WMcTerm *) GROUP (win)->current->data;
}

/* --------------------------------------------------------------------------------------------- */

/* the output of the probe, the prompt again under it */
static gboolean
ready_shown (void)
{
    int row;
    char *next;
    gboolean there;

    if (!screen_find ("|ready ", &row, NULL))
        return FALSE;
    next = screen_row (row + 1);
    there = strstr (next, "|$ ") != NULL;
    g_free (next);
    return there;
}

/* --------------------------------------------------------------------------------------------- */

/* Ctrl-O: the shell in a window, at its prompt */
static void
open_shell (void)
{
    int i;

    key (XCTRL ('o'));
    ck_wait_for ("|$ ");
    /* the sh of busybox drops what is typed first after the startup line of the terminal: a
       line that says it was read whole, typed again until it is */
    for (i = 0; i < 5 && !ready_shown (); i++)
    {
        type ("\025echo re''ady\r");
        (void) pump (ready_shown, 2);
    }
    ck_assert (ready_shown ());
    // what the shell said of its directory when the title does not show it, to see why
    if (!shown ("-[~/work"))
    {
        const char *raw = mcterm_osc7_raw (term ());
        char *seen = raw != NULL ? g_strescape (raw, NULL) : g_strdup ("(none)");

        fprintf (stderr, "OSC 7: %s, home %s\n", seen, home);
        g_free (seen);
    }
}

/* --------------------------------------------------------------------------------------------- */

/* a command of the terminal, as its button bar gives it */
static void
act (long command)
{
    (void) send_message (WIDGET (term ()), NULL, MSG_ACTION, command, NULL);
    idle ();
}

/* --------------------------------------------------------------------------------------------- */

/* the mouse at @row, @col of the terminal */
static void
mouse (mouse_msg_t msg, int row, int col, int count)
{
    Widget *w = WIDGET (term ());
    mouse_event_t event;

    memset (&event, 0, sizeof (event));
    event.msg = msg;
    event.y = row;
    event.x = col;
    event.buttons = GPM_B_LEFT;
    event.count = count;
    w->mouse_callback (w, msg, &event);
    idle ();
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
prompt_after_40 (void)
{
    int row;
    char *next;
    gboolean there;

    if (!screen_find ("|line-40 ", &row, NULL))
        return FALSE;
    next = screen_row (row + 1);
    there = strstr (next, "|$ ") != NULL;
    g_free (next);
    return there;
}

/* --------------------------------------------------------------------------------------------- */

/* line-1 to line-40, more than the window shows */
static void
forty_lines (void)
{
    open_shell ();
    type ("for i in $(seq 40); do echo line-$i; done\r");
    if (!pump (prompt_after_40, 10))
        screen_dump ();
    ck_assert_msg (prompt_after_40 (), "no prompt after line-40");
}

/* the prompt on the row under @after */
static const char *after = NULL;

static gboolean
prompt_after (void)
{
    int row;
    char *next;
    gboolean there;

    if (!screen_find (after, &row, NULL))
        return FALSE;
    next = screen_row (row + 1);
    there = strstr (next, "|$ ") != NULL;
    g_free (next);
    return there;
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
sent_shown (void)
{
    // "se''nt" as typed is not "sent"
    return shown ("sent ");
}

/* --------------------------------------------------------------------------------------------- */

/* the line of the prompt with nothing typed after it */
static gboolean
line_wiped (void)
{
    int row;
    char *text = NULL, *rest, *end;
    gboolean empty;

    // the last prompt: the line of the probe is above it
    for (row = SCREEN_ROWS - 1; row >= 0; row--)
    {
        text = screen_row (row);
        if (strstr (text, "|$ ") != NULL)
            break;
        g_free (text);
        text = NULL;
    }
    if (text == NULL)
        return FALSE;
    rest = strstr (text, "|$ ") + 3;
    // the right side of the frame, and the scroll bar on it
    end = strrchr (rest, '|');
    if (end == NULL)
        end = rest + strlen (rest);
    empty = strspn (rest, " ") >= (size_t) (end - rest) - 1;
    g_free (text);
    return empty;
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* the output marked by the shifted keys and taken; all of it; the mark dropped */
START_TEST (test_mark_keys)
{
    forty_lines ();
    key (KEY_UP | KEY_M_SHIFT);
    key (KEY_UP | KEY_M_SHIFT);
    ck_assert (mcterm_mark_active (term ()));
    act (CK_MarkLeft);
    act (CK_MarkRight);
    act (CK_MarkToHome);
    act (CK_MarkToEnd);
    act (CK_MarkPageUp);
    act (CK_MarkPageDown);
    act (CK_MarkDown);
    act (CK_MarkUp);
    act (CK_Store);
    ck_assert (!mcterm_mark_active (term ()));
    // nothing marked: the key does nothing
    act (CK_Store);
    act (CK_MarkAll);
    ck_assert (mcterm_mark_active (term ()));
    act (CK_Unmark);
    ck_assert (!mcterm_mark_active (term ()));
    act (CK_Unmark);
    ck_shown ("|$ ");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the cursor over the output: by a character, a row, a jump, to the ends of a row; the view
   scrolled by a row, a page, to the top and the bottom; cleared */
START_TEST (test_cursor_and_scroll)
{
    WMcTerm *t;
    int history = 0, back = 0;

    forty_lines ();
    t = term ();
    act (CK_Up);
    act (CK_Up);
    act (CK_Left);
    act (CK_Right);
    act (CK_WordRight);
    act (CK_WordLeft);
    act (CK_End);
    act (CK_Home);
    act (CK_Down);
    // the view back at the prompt, then two rows up
    act (CK_Bottom);
    act (CK_ScrollUp);
    act (CK_ScrollUp);
    ck_assert (mcterm_scroll_state (t, &history, &back));
    ck_assert_int_eq (back, 2);
    act (CK_ScrollDown);
    act (CK_Top);
    act (CK_PageDown);
    act (CK_Bottom);
    act (CK_PageDown);
    ck_assert (mcterm_scroll_state (t, &history, &back));
    ck_assert_int_eq (back, 0);
    act (CK_Clear);
    ck_assert (!shown ("|line-40 "));
    ck_shown ("|$ ");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* with a panel over the terminal its keys are someone else's */
START_TEST (test_no_scroll)
{
    WMcTerm *t;

    forty_lines ();
    t = term ();
    mcterm_set_scroll_allowed (t, FALSE);
    act (CK_Store);
    act (CK_MarkAll);
    act (CK_MarkLeft);
    act (CK_Left);
    act (CK_Clear);
    act (CK_FilterWord);
    act (CK_FilterToggle);
    act (CK_Search);
    ck_assert (!mcterm_mark_active (t));
    ck_shown ("|line-40 ");
    mcterm_set_scroll_allowed (t, TRUE);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the mouse: a click, a drag over rows and past the edges, a word, a row; the wheel */
START_TEST (test_mouse)
{
    WMcTerm *t;
    int history = 0, back = 0;

    forty_lines ();
    t = term ();
    mouse (MSG_MOUSE_DOWN, 2, 1, GPM_SINGLE);
    mouse (MSG_MOUSE_DRAG, 4, 5, GPM_SINGLE);
    ck_assert (mcterm_mark_active (t));
    mouse (MSG_MOUSE_DRAG, -1, 5, GPM_SINGLE);
    mouse (MSG_MOUSE_DRAG, 100, 5, GPM_SINGLE);
    mouse (MSG_MOUSE_UP, 3, 5, GPM_SINGLE);
    mouse (MSG_MOUSE_DOWN, 2, 1, GPM_DOUBLE);
    mouse (MSG_MOUSE_DOWN, 2, 1, GPM_TRIPLE);
    ck_assert (mcterm_mark_active (t));
    mouse (MSG_MOUSE_SCROLL_UP, 2, 1, GPM_SINGLE);
    ck_assert (mcterm_scroll_state (t, &history, &back));
    ck_assert (back > 0);
    mouse (MSG_MOUSE_SCROLL_DOWN, 2, 1, GPM_SINGLE);
    ck_assert (mcterm_scroll_state (t, &history, &back));
    ck_assert_int_eq (back, 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a text pasted; the line the shell is typing read, where its cursor is, cleared; a line and a
   text sent; a word completed */
START_TEST (test_shell_line)
{
    WMcTerm *t;
    GString *paste = g_string_new ("echo pas''ted");
    char *line;

    open_shell ();
    t = term ();
    (void) send_message (WIDGET (t), NULL, MSG_PASTE, 0, paste);
    g_string_free (paste, TRUE);
    ck_wait_for ("|$ echo pas''ted");
    line = mcterm_shell_line_text (t);
    ck_assert_str_eq (line, "echo pas''ted");
    ck_assert_int_eq (mcterm_shell_line_point (t), 13);
    g_free (line);
    ck_assert (!mcterm_shell_line_is_empty (t));
    mcterm_clear_shell_line (t);
    // the shell wipes the line on the screen, then the terminal has nothing typed there
    ck_assert (pump (line_wiped, 10));
    ck_assert_ptr_null (mcterm_shell_line_text (t));
    ck_assert (mcterm_send_line (t, "echo se''nt"));
    /* the echo of the line is off while it is written; when the tty reads it by then, the line,
       or its newline, is not on the screen and the output follows the prompt or the line */
    ck_assert (pump (sent_shown, 10));
    // the next one when the shell is back at its prompt
    after = "sent ";
    ck_assert (pump (prompt_after, 10));
    ck_assert (mcterm_send_text (t, "echo te''xt\r"));
    ck_wait_for ("|text ");
    after = "|text ";
    ck_assert (pump (prompt_after, 10));
    ck_assert (mcterm_send_key (t, 'x'));
    ck_assert (mcterm_send_tab_complete (t, "ech"));
    ck_wait_for ("|$ xech");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the search on the top row: typed, a character taken back, moved, given up */
START_TEST (test_query_keys)
{
    forty_lines ();
    key (ALT ('s'));
    type ("line-1");
    key (KEY_BACKSPACE);
    ck_shown ("|/line- ");
    // a character nothing matches with is not taken
    type ("q");
    ck_shown ("|/line- ");
    key ('\n');
    ck_assert (!shown ("|/line-"));

    // filtering: the page keys walk the rows that match, the typing goes on
    key (ALT ('S'));
    type ("line-1");
    ck_shown ("|Filter: line-1 ");
    key (KEY_PPAGE);
    ck_shown ("|Filter: line-1 ");
    key (ESC_CHAR);
    ck_assert (!shown ("|Filter: line-1"));
    key (KEY_F (5));

    // any other key ends it; a panel over it too
    key (ALT ('s'));
    type ("line");
    key (KEY_UP);
    ck_assert (!shown ("|/line"));
    key (ALT ('s'));
    type ("line");
    mcterm_set_scroll_allowed (term (), FALSE);
    key ('x');
    mcterm_set_scroll_allowed (term (), TRUE);
    ck_assert (!shown ("|/line"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the window narrower and lower: the output flows again */
START_TEST (test_resize)
{
    Widget *w;
    WRect r;

    forty_lines ();
    w = WIDGET (term ());
    r = w->rect;
    r.cols -= 10;
    r.lines -= 2;
    widget_set_size_rect (w, &r);
    idle ();
    ck_assert_int_eq (w->rect.cols, r.cols);
    ck_shown ("|line-40 ");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a running program by its name, cut to a width; a hint when nothing runs */
static gboolean
sleep_runs (void)
{
    char *name = mcterm_running_command (term (), 40);
    gboolean runs = name != NULL && strstr (name, "sleep") != NULL;

    g_free (name);
    return runs;
}

/* --------------------------------------------------------------------------------------------- */

/* the prompt again under the ^C of the program stopped */
static gboolean
prompt_after_interrupt (void)
{
    int row;
    char *next;
    gboolean there;

    if (!screen_find ("|^C", &row, NULL))
        return FALSE;
    next = screen_row (row + 1);
    there = strstr (next, "|$ ") != NULL;
    g_free (next);
    return there;
}

/* --------------------------------------------------------------------------------------------- */

/* a line sent unseen, the shell then at its prompt; the name of what runs, short and long; the
   row of the prompt drawn elsewhere; a key given as a hotkey; the last search again */
START_TEST (test_api)
{
    WMcTerm *t;
    char *name;

    open_shell ();
    t = term ();
    ck_assert (mcterm_send_internal_line (t, "mkdir sub && cd sub"));
    ck_wait_for ("[~/work/sub]");
    ck_assert (mcterm_wait_for_prompt (t, 2000) || mcterm_shell_at_prompt (t));

    // more than four words: the name and dots, cut to the width
    mcterm_set_command_hint (t, "make -j8 all install now");
    name = mcterm_running_command (t, 8);
    ck_assert_str_eq (name, "make ...");
    g_free (name);
    name = mcterm_running_command (t, 6);
    ck_assert_str_eq (name, "mak...");
    g_free (name);
    name = mcterm_running_command (t, 2);
    ck_assert_str_eq (name, "..");
    g_free (name);
    name = mcterm_running_command (t, 0);
    ck_assert_str_eq (name, "");
    g_free (name);

    // job control on: the program runs in a process group of its own, in front
    type ("set -m; sleep 5 1 2 3\r");
    ck_assert (pump (sleep_runs, 10));
    key (XCTRL ('c'));
    ck_assert (pump (prompt_after_interrupt, 10));

    mcterm_draw_prompt_row (t, 0, "editor", 0);

    widget_set_state (WIDGET (t), WST_FOCUSED, TRUE);
    ck_assert_int_eq (send_message (WIDGET (t), NULL, MSG_HOTKEY, 'z', NULL), MSG_HANDLED);
    ck_assert_int_eq (send_message (WIDGET (t), NULL, MSG_HOTKEY, XCTRL ('o'), NULL),
                      MSG_NOT_HANDLED);
    ck_wait_for ("|$ z");

    type ("\025echo one\r");
    ck_wait_for ("|one ");
    key (ALT ('s'));
    type ("one");
    key ('\n');
    // pressed twice with nothing typed: what was looked for last; again: the next one
    key (ALT ('s'));
    key (ALT ('s'));
    ck_shown ("|/one ");
    key (ALT ('s'));
    // the other key: the same text as a filter; again: the next row of it
    key (ALT ('S'));
    ck_shown ("|Filter: one ");
    key (ALT ('S'));
    key (ESC_CHAR);
    ck_assert (!shown ("|Filter: one"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the signal "finished" of the service: the status of the command */
static int finished_status = -1;

static void
on_finished (const char *name, const char *signal, GVariant *args, void *user_data)
{
    (void) name;
    (void) user_data;
    if (strcmp (signal, "finished") == 0)
        (void) g_variant_lookup (args, "status", "i", &finished_status);
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
finished (void)
{
    return finished_status >= 0;
}

/* --------------------------------------------------------------------------------------------- */

/* the method @method of the service terminal with @args; NULL and the message of @error kept */
static char *call_error = NULL;

static GVariant *
call (const char *method, GVariant *args)
{
    GError *error = NULL;
    GVariant *reply = mc_service_call ("terminal", method, args, &error);

    g_clear_pointer (&call_error, g_free);
    if (reply == NULL)
    {
        call_error = g_strdup (error != NULL ? error->message : "");
        g_clear_error (&error);
    }
    return reply;
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
args_run (const char *command)
{
    GVariantDict d;

    g_variant_dict_init (&d, NULL);
    if (command != NULL)
        g_variant_dict_insert (&d, "command", "s", command);
    g_variant_dict_insert (&d, "cwd", "s", top);
    return g_variant_dict_end (&d);
}

/* --------------------------------------------------------------------------------------------- */

/* run: a command in a shell made for it, its end signalled with its status; none; while one runs;
   while something is typed; a method there is not */
START_TEST (test_service_run)
{
    guint id = mc_service_connect ("terminal", on_finished, NULL);
    GVariant *reply;

    // the shell made and read whole first: the sh of busybox drops what comes first
    open_shell ();

    reply = call ("run", args_run ("exit_with () { return $1; }; exit_with 3"));
    ck_assert_msg (reply != NULL, "%s", call_error);
    g_variant_unref (reply);
    ck_assert (pump (finished, 10));
    ck_assert_int_eq (finished_status, 3);

    ck_assert_ptr_null (call ("run", args_run (NULL)));
    ck_assert_ptr_nonnull (strstr (call_error, "no command"));

    reply = call ("run", args_run ("sleep 3"));
    ck_assert_ptr_nonnull (reply);
    g_variant_unref (reply);
    ck_assert_ptr_null (call ("run", args_run ("echo no")));
    ck_assert_ptr_nonnull (strstr (call_error, "runs a command"));
    finished_status = -1;
    ck_assert (pump (finished, 10));

    type ("typed");
    // the line of sleep may be off the screen: the echo of what is sent is off a while
    ck_wait_for ("$ typed");
    ck_assert_ptr_null (call ("run", args_run ("echo no")));
    ck_assert_ptr_nonnull (strstr (call_error, "typed on the line"));

    ck_assert_ptr_null (call ("nothing", NULL));
    ck_assert_ptr_nonnull (strstr (call_error, "no method"));
    mc_service_disconnect (id);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the keys typed in the terminal of a program, offered to the service named first */
static int keys_offered = 0;

static GVariant *
probe_call (void *data, const char *method, GVariant *args, GError **error)
{
    GVariantDict d;
    int k = 0;

    (void) data;
    (void) error;
    ck_assert_str_eq (method, "program_key");
    (void) g_variant_lookup (args, "key", "i", &k);
    keys_offered++;
    g_variant_dict_init (&d, NULL);
    g_variant_dict_insert (&d, "taken", "b", k == 'a');
    return g_variant_dict_end (&d);
}

/* --------------------------------------------------------------------------------------------- */

/* program: the terminal of a program, its tty written to; its keys to the service of the program
   and to the program; shown again, with the focus and without; asked whether it is in front */
START_TEST (test_service_program)
{
    GVariantDict d;
    GVariant *reply;
    const char *tty = NULL;
    gboolean current = TRUE;
    FILE *f;

    ck_assert_ptr_null (call ("show_program", NULL));
    ck_assert (mc_service_register ("probe", probe_call, NULL, NULL));
    g_variant_dict_init (&d, NULL);
    g_variant_dict_insert (&d, "keys_to", "s", "probe");
    reply = call ("program", g_variant_dict_end (&d));
    ck_assert_msg (reply != NULL, "%s", call_error);
    ck_assert (g_variant_lookup (reply, "tty", "&s", &tty));
    f = fopen (tty, "w");
    ck_assert_ptr_nonnull (f);
    fputs ("from the program\r\n", f);
    fclose (f);
    g_variant_unref (reply);
    ck_wait_for ("|from the program ");

    reply = call ("program_current", NULL);
    ck_assert (g_variant_lookup (reply, "current", "b", &current));
    ck_assert (!current);
    g_variant_unref (reply);

    g_variant_dict_init (&d, NULL);
    g_variant_dict_insert (&d, "focus", "b", TRUE);
    reply = call ("show_program", g_variant_dict_end (&d));
    ck_assert_ptr_nonnull (reply);
    g_variant_unref (reply);
    reply = call ("program_current", NULL);
    ck_assert (g_variant_lookup (reply, "current", "b", &current));
    ck_assert (current);
    g_variant_unref (reply);

    // a taken by the service, b to the program
    key ('a');
    key ('b');
    ck_assert_int_eq (keys_offered, 2);

    // made again: cleared
    reply = call ("program", NULL);
    ck_assert_ptr_nonnull (reply);
    g_variant_unref (reply);
    reply = call ("show_program", NULL);
    ck_assert_ptr_nonnull (reply);
    g_variant_unref (reply);
    mc_service_unregister ("probe");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

static gboolean
shell_runs (void)
{
    return !mcterm_shell_at_prompt (term ());
}

/* --------------------------------------------------------------------------------------------- */

/* the window closed while its shell runs a command: kept on No, closed on Yes; a text pasted into
   the window */
START_TEST (test_close_busy)
{
    GString *paste = g_string_new ("echo pas''ted");

    open_shell ();
    (void) send_message (GROUP (dlg)->current->data, NULL, MSG_PASTE, 0, paste);
    g_string_free (paste, TRUE);
    // a paste is typed, not run
    ck_wait_for ("|$ echo pas''ted");
    type ("\r");
    ck_wait_for ("|pasted ");
    after = "|pasted ";
    ck_assert (pump (prompt_after, 10));
    // sent by the terminal: sh has no hook before a command to say it runs one
    ck_assert (mcterm_send_line (term (), "sleep 5"));
    ck_assert (shell_runs ());
    answer ("Stop it?", "\033n");
    (void) send_message (dlg, WIDGET (menubar_find (dlg)), MSG_ACTION, CK_Close, NULL);
    ck_assert (answered ());
    ck_shown ("-[~/work");
    answer ("Stop it?", "\033y");
    (void) send_message (dlg, WIDGET (menubar_find (dlg)), MSG_ACTION, CK_Close, NULL);
    ck_assert (answered ());
    idle ();
    ck_assert (!shown ("-[~/work"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    // a shell, its output and its prompt take longer than the default of check
    tcase_set_timeout (tc_core, 30);

    tcase_add_test (tc_core, test_mark_keys);
    tcase_add_test (tc_core, test_cursor_and_scroll);
    tcase_add_test (tc_core, test_no_scroll);
    tcase_add_test (tc_core, test_mouse);
    tcase_add_test (tc_core, test_shell_line);
    tcase_add_test (tc_core, test_query_keys);
    tcase_add_test (tc_core, test_resize);
    tcase_add_test (tc_core, test_api);
    tcase_add_test (tc_core, test_service_run);
    tcase_add_test (tc_core, test_service_program);
    tcase_add_test (tc_core, test_close_busy);

    return mctest_run_all (tc_core);
}

/* --------------------------------------------------------------------------------------------- */
