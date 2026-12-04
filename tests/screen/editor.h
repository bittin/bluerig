/*
   The editor of bluerig for the screen tests: its screen with the plugins, made as bluerig makes
   it, in a home of the test, driven by keys; what it shows read back from the screen.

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

#ifndef MC__TESTS_SCREEN_EDITOR_H
#define MC__TESTS_SCREEN_EDITOR_H

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <glib/gstdio.h>

#include "lib/widget.h"
#include "lib/editor-plugin.h"
#include "lib/charsets.h"
#include "lib/fileloc.h"
#include "lib/mcconfig.h"

#include "src/editor/edit.h"
#include "src/editor/edit-impl.h"
#include "src/events_init.h"
#include "src/keymap.h"
#include "src/setup.h"

#include "tests/screen/screen.h"

/*** typedefs(not structures) and defined constants **********************************************/

#define SCREEN_ROWS 30
#define SCREEN_COLS 100

/* the keys of an xterm, as a dialog run by the code under test reads them from the terminal */
#define T_F2    "\033OQ"
#define T_F7    "\033[18~"
#define T_F8    "\033[19~"
#define T_F10   "\033[21~"
#define T_DOWN  "\033OB"
#define T_ENTER "\r"

/* @text on the screen; else the screen there is, to see why */
#define ck_shown(text)                                                                             \
    do                                                                                             \
    {                                                                                              \
        if (!shown (text))                                                                         \
            screen_dump ();                                                                        \
        ck_assert_msg (shown (text), "not on the screen: %s", (text));                             \
    }                                                                                              \
    while (0)

/*** file scope variables ************************************************************************/

/* the home of the test, and the directory of its files in it */
static char *home = NULL;
static char *top = NULL;
/* The home of the tests of a process that runs more than one, as with CK_FORK=no: GLib finds the
   directories of the user once, and a test after the first would look in a home gone */
static char *home_of_process = NULL;
/* the screen of the editor */
static WDialog *dlg = NULL;

/*** file scope functions ************************************************************************/

static inline void
screen_dump (void)
{
    int row;

    for (row = 0; row < SCREEN_ROWS; row++)
    {
        char *line = screen_row (row);

        fprintf (stderr, "%2d|%s\n", row, line);
        g_free (line);
    }
}

/* --------------------------------------------------------------------------------------------- */

/* A dialog nobody answers waits for a key for ever: the screen it shows, and the end */
static inline void
hung (int sig)
{
    (void) sig;
    fprintf (stderr, "the test hangs: the screen\n");
    screen_dump ();
    // the home of the test goes with it here too: the end skips the teardown
    if (home != NULL)
    {
        const char *argv[] = { "rm", "-rf", home, NULL };

        (void) g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL,
                             NULL, NULL, NULL);
    }
    abort ();
}

/* --------------------------------------------------------------------------------------------- */

static inline gboolean
shown (const char *text)
{
    return screen_find (text, NULL, NULL);
}

/* --------------------------------------------------------------------------------------------- */

/* The calls the plugins asked for, as the editor makes them when it is idle */
static inline void
idle (void)
{
    int i;

    for (i = 0; i < 100 && widget_get_state (WIDGET (dlg), WST_IDLE); i++)
        send_message (dlg, NULL, MSG_IDLE, 0, NULL);
}

/* --------------------------------------------------------------------------------------------- */

static inline void
key (int k)
{
    dlg_process_event (dlg, k, NULL);
    idle ();
}

/* --------------------------------------------------------------------------------------------- */

static inline void
type (const char *text)
{
    for (; *text != '\0'; text++)
        key ((unsigned char) *text);
}

/* --------------------------------------------------------------------------------------------- */

/* What the processes the plugins started write, read as the editor reads it waiting for a key,
   until @done says so; FALSE when it does not in @seconds */
static inline gboolean
pump (gboolean (*done) (void), int seconds)
{
    const gint64 end = g_get_monotonic_time () + (gint64) seconds * G_USEC_PER_SEC;

    while (!done ())
    {
        Gpm_Event event = { 0 };

        if (g_get_monotonic_time () > end)
            return FALSE;
        event.x = -1;
        (void) tty_get_event (&event, FALSE, FALSE);
        idle ();
        g_usleep (5000);
    }
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

/* The answers to the dialogs that come while pump () reads what a process wrote: the keys
   typed then would be read by pump () before the dialog is there */
static struct
{
    const char *text;
    const char *keys;
} answers[8];
static int answers_given = 0, answers_count = 0;
static int answer_pipe[2] = { -1, -1 };

/* --------------------------------------------------------------------------------------------- */

static inline void
answers_stop (void)
{
    if (answer_pipe[0] >= 0)
    {
        delete_select_channel (answer_pipe[0]);
        close (answer_pipe[0]);
        close (answer_pipe[1]);
        answer_pipe[0] = answer_pipe[1] = -1;
    }
}

/* --------------------------------------------------------------------------------------------- */

/* The loop that waits for a key runs it, that of the editor and that of a dialog: the next answer
   typed once its dialog is on the screen */
static inline int
answers_ready (int fd, void *data)
{
    (void) fd;
    (void) data;
    if (answers_given < answers_count && shown (answers[answers_given].text))
    {
        screen_type (answers[answers_given].keys);
        answers_given++;
        if (answers_given == answers_count)
            answers_stop ();
        return 1;
    }
    // a pipe never read is always ready: not all the time of the processor
    g_usleep (2000);
    return 0;
}

/* --------------------------------------------------------------------------------------------- */

/* @keys typed when a dialog with @text comes, after the answers asked for before */
static inline void
answer (const char *text, const char *keys)
{
    ck_assert (answers_count < (int) G_N_ELEMENTS (answers));
    answers[answers_count].text = text;
    answers[answers_count].keys = keys;
    answers_count++;
    if (answer_pipe[0] < 0)
    {
        ck_assert (pipe (answer_pipe) == 0);
        ck_assert (write (answer_pipe[1], "", 1) == 1);
        add_select_channel (answer_pipe[0], answers_ready, NULL);
    }
}

/* --------------------------------------------------------------------------------------------- */

/* every answer given */
static inline gboolean
answered (void)
{
    return answers_given == answers_count;
}

/* --------------------------------------------------------------------------------------------- */

static const char *wait_text = NULL;

static inline gboolean
wait_text_shown (void)
{
    return shown (wait_text);
}

/* --------------------------------------------------------------------------------------------- */

/* @text on the screen once what was started has written enough; else the screen there is */
#define ck_wait_for(text)                                                                          \
    do                                                                                             \
    {                                                                                              \
        wait_text = (text);                                                                        \
        if (!pump (wait_text_shown, 10))                                                           \
            screen_dump ();                                                                        \
        ck_assert_msg (shown (text), "never on the screen: %s", (text));                           \
    }                                                                                              \
    while (0)

/* --------------------------------------------------------------------------------------------- */

/* The cursor of the tree of the project, on its first row, down to the file @name: the names are
   in the order of the collation of the system, which differs from one system to another */
static inline void
tree_down_to (const char *name)
{
    char *needle = g_strdup_printf (" %s ", name);
    int first, col, row;

    ck_assert (screen_find ("-[~/", &first, &col));
    for (row = first + 1; row < SCREEN_ROWS; row++)
    {
        char *text = screen_text (row, col, SCREEN_COLS - col);
        const gboolean found = strstr (text, needle) != NULL;

        g_free (text);
        if (found)
            break;
    }
    if (row == SCREEN_ROWS)
        screen_dump ();
    ck_assert_msg (row < SCREEN_ROWS, "not in the tree: %s", name);
    for (row -= first + 1; row > 0; row--)
        key (KEY_DOWN);
    g_free (needle);
}

/* --------------------------------------------------------------------------------------------- */

/* A ctags of the machine of the kind the plugins run, Universal or Exuberant: the ctags of BSD and
   macOS knows none of their options */
static inline gboolean
ctags_usable (void)
{
    const char *argv[] = { "ctags", "--version", NULL };
    char *out = NULL;
    gboolean usable;

    if (!g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL,
                       NULL, NULL, &out, NULL, NULL, NULL))
        return FALSE;
    usable = out != NULL
        && (strstr (out, "Universal Ctags") != NULL || strstr (out, "Exuberant Ctags") != NULL);
    g_free (out);
    return usable;
}

static inline void
put (const char *rel, const char *text)
{
    char *path = g_build_filename (top, rel, (char *) NULL);
    char *dir = g_path_get_dirname (path);

    ck_assert (g_mkdir_with_parents (dir, 0700) == 0);
    ck_assert (g_file_set_contents (path, text, -1, NULL));
    g_free (dir);
    g_free (path);
}

/* --------------------------------------------------------------------------------------------- */

static inline char *
get (const char *rel)
{
    char *path = g_build_filename (top, rel, (char *) NULL);
    char *text = NULL;

    ck_assert (g_file_get_contents (path, &text, NULL, NULL));
    g_free (path);
    return text;
}

/* --------------------------------------------------------------------------------------------- */

/* A home of its own, the directory @name of the files in it, the settings the program gives the
   editor, the screen; the editor itself not yet */
static inline void
editor_setup (const char *name)
{
    char *xdg;

    // the settings of the user are not those of the test
    // in /tmp when there is one: the temporary directory of macOS has so long a name that a
    // dialog with a path in it is cut at the left
    if (home_of_process != NULL)
    {
        // made again where it was, empty
        ck_assert (g_mkdir (home_of_process, 0700) == 0);
        home = g_strdup (home_of_process);
    }
    else
    {
        xdg =
            g_build_filename (g_file_test ("/tmp", G_FILE_TEST_IS_DIR) ? "/tmp" : g_get_tmp_dir (),
                              "bluerig-screen-XXXXXX", (char *) NULL);
        ck_assert (g_mkdtemp (xdg) != NULL);
        // the real path, as a shell says where it is: on macOS /tmp and /var are links to /private
        home = realpath (xdg, NULL);
        ck_assert (home != NULL);
        g_free (xdg);
        home_of_process = g_strdup (home);
    }
    g_setenv ("HOME", home, TRUE);
    xdg = g_build_filename (home, ".config", (char *) NULL);
    g_setenv ("XDG_CONFIG_HOME", xdg, TRUE);
    g_free (xdg);
    xdg = g_build_filename (home, ".local", "share", (char *) NULL);
    g_setenv ("XDG_DATA_HOME", xdg, TRUE);
    g_free (xdg);
    xdg = g_build_filename (home, ".cache", (char *) NULL);
    g_setenv ("XDG_CACHE_HOME", xdg, TRUE);
    g_free (xdg);
    top = g_build_filename (home, name, (char *) NULL);
    ck_assert (g_mkdir (top, 0700) == 0);

    // what the settings of the program give the editor
    edit_options.filesize_threshold = (char *) "64M";
    // the colors of the text are not what is checked: no file of the rules of the syntax
    edit_options.syntax_highlighting = FALSE;
    // the text in UTF-8, as on the terminal of the test
    mc_global.sysconfig_dir = (char *) TEST_SHARE_DIR;
    // the files of bluerig there: git-menu.ini, presets.ini
    mc_global.share_data_dir = (char *) TEST_MISC_DIR;
    load_codepages_list ();
    mc_global.source_codepage = mc_global.display_codepage = get_codepage_index ("UTF-8");
    // a file is saved without a question
    edit_options.confirm_save = FALSE;
    // what main () makes: no macros of the user
    macros_list = g_array_new (TRUE, FALSE, sizeof (macros_t));
    // the keys bluerig has when the user changed none
    keymap_load (FALSE);
    // what main () answers: the help, the clipboard
    ck_assert (events_init (NULL));
    // the ini of the user, as load_setup () opens it: the settings of the plugins kept there
    {
        char *ini = mc_config_get_full_path (MC_CONFIG_FILE);

        mc_global.main_config = mc_config_init (ini, FALSE);
        g_free (ini);
    }
    screen_open (SCREEN_ROWS, SCREEN_COLS);
    signal (SIGALRM, hung);
    alarm (20);
}

/* --------------------------------------------------------------------------------------------- */

/* The screen of the editor with the plugins registered by then, and the empty window bluerig
   starts with when it is given no file; the calls the plugins asked for made */
static inline void
editor_start (void)
{
    edit_arg_t *empty = edit_arg_new (NULL, 0);

    dlg = edit_dialog_new ();
    ck_assert (edit_load_file_from_filename (dlg, empty));
    edit_arg_free (empty);
    dlg_init (dlg);
    idle ();
}

/* --------------------------------------------------------------------------------------------- */

static inline void
editor_teardown (void)
{
    alarm (0);
    answers_stop ();
    answers_given = answers_count = 0;
    if (dlg != NULL)
    {
        dlg_run_done (dlg);
        // a screen not closed is still in the list of the screens, dlg_init () put it there:
        // not the next test's
        if (!widget_get_state (WIDGET (dlg), WST_CLOSED))
            dialog_switch_remove (dlg);
        widget_destroy (WIDGET (dlg));
        dlg = NULL;
    }
    screen_close ();
    (void) events_deinit (NULL);
    mc_config_deinit (mc_global.main_config);
    mc_global.main_config = NULL;
    keymap_free ();
    free_codepages_list ();
    g_array_free (macros_list, TRUE);
    macros_list = NULL;
    g_free (top);
    top = NULL;
    // the home of the test goes with it
    {
        const char *argv[] = { "rm", "-rf", home, NULL };

        (void) g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL,
                             NULL, NULL, NULL);
    }
    g_free (home);
    home = NULL;
}

/* --------------------------------------------------------------------------------------------- */

#endif /* MC__TESTS_SCREEN_EDITOR_H */
