/*
   src/plugins/git - the window Git on the screen of the editor, in a work tree of the test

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

#define TEST_SUITE_NAME "/screen/git"

#include "tests/mctest.h"

#include <signal.h>
#include <stdlib.h>
#include <unistd.h>
#include <glib/gstdio.h>

#include "lib/widget.h"
#include "lib/editor-plugin.h"
#include "lib/charsets.h"

#include "src/editor/edit.h"
#include "src/editor/edit-impl.h"
#include "src/setup.h"

#include "tests/screen/screen.h"

/* --------------------------------------------------------------------------------------------- */

#define SCREEN_ROWS 30
#define SCREEN_COLS 100

static void key (int k);

/* the comparison of files, a module of its own in bluerig, built into the test */
const mc_editor_plugin_t *mc_editor_plugin_register (void);

static char *home = NULL;
static char *top = NULL;
static WDialog *dlg = NULL;

/* --------------------------------------------------------------------------------------------- */

static void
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
static void
hung (int sig)
{
    (void) sig;
    fprintf (stderr, "the test hangs: the screen\n");
    abort ();
}

/* --------------------------------------------------------------------------------------------- */

/* What git says in the work tree of the test, its last newline cut */
static char *
capture (const char *args)
{
    char *command = g_strdup_printf ("git -C '%s' %s", top, args);
    char *out = NULL;
    int status = 0;

    ck_assert (g_spawn_command_line_sync (command, &out, NULL, &status, NULL));
    ck_assert_msg (status == 0, "%s: %d", command, status);
    g_free (command);
    return g_strchomp (out);
}

/* --------------------------------------------------------------------------------------------- */

static void
type (const char *text)
{
    for (; *text != '\0'; text++)
        key ((unsigned char) *text);
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
shown (const char *text)
{
    return screen_find (text, NULL, NULL);
}

/* --------------------------------------------------------------------------------------------- */

/* @text on the screen; else the screen there is, to see why */
#define ck_shown(text)                                                                             \
    do                                                                                             \
    {                                                                                              \
        if (!shown (text))                                                                         \
            screen_dump ();                                                                        \
        ck_assert_msg (shown (text), "not on the screen: %s", (text));                             \
    }                                                                                              \
    while (0)

#define ck_git(args, expected)                                                                     \
    do                                                                                             \
    {                                                                                              \
        char *got = capture (args);                                                                \
                                                                                                   \
        ck_assert_str_eq (got, (expected));                                                        \
        g_free (got);                                                                              \
    }                                                                                              \
    while (0)

/* the keys of an xterm, as a dialog run by the window Git reads them from the terminal */
#define T_F7    "\033[18~"
#define T_F8    "\033[19~"
#define T_F10   "\033[21~"
#define T_ENTER "\r"

/* --------------------------------------------------------------------------------------------- */

/* git in the work tree of the test, which has to do what it is told */
static void
git (const char *args)
{
    char *command = g_strdup_printf ("git -C '%s' %s", top, args);
    int status = system (command);

    ck_assert_msg (status == 0, "%s: %d", command, status);
    g_free (command);
}

/* --------------------------------------------------------------------------------------------- */

static void
put (const char *rel, const char *text)
{
    char *path = g_build_filename (top, rel, (char *) NULL);

    ck_assert (g_file_set_contents (path, text, -1, NULL));
    g_free (path);
}

/* --------------------------------------------------------------------------------------------- */

static void
commit (const char *rel, const char *text, const char *message)
{
    char *args;

    put (rel, text);
    args = g_strdup_printf ("add '%s'", rel);
    git (args);
    g_free (args);
    args = g_strdup_printf ("commit -q -m '%s'", message);
    git (args);
    g_free (args);
}

/* --------------------------------------------------------------------------------------------- */

static char *
get (const char *rel)
{
    char *path = g_build_filename (top, rel, (char *) NULL);
    char *text = NULL;

    ck_assert (g_file_get_contents (path, &text, NULL, NULL));
    g_free (path);
    return text;
}

/* --------------------------------------------------------------------------------------------- */

/* The calls the plugins asked for, as the editor makes them when it is idle */
static void
idle (void)
{
    int i;

    for (i = 0; i < 100 && widget_get_state (WIDGET (dlg), WST_IDLE); i++)
        send_message (dlg, NULL, MSG_IDLE, 0, NULL);
}

/* --------------------------------------------------------------------------------------------- */

static void
key (int k)
{
    dlg_process_event (dlg, k, NULL);
    idle ();
}

/* --------------------------------------------------------------------------------------------- */

static void
setup (void)
{
    char *xdg;

    // the settings of the user are not those of the test
    home = g_dir_make_tmp ("git-window-XXXXXX", NULL);
    ck_assert (home != NULL);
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
    g_setenv ("GIT_CONFIG_NOSYSTEM", "1", TRUE);
    g_setenv ("GIT_AUTHOR_NAME", "Test", TRUE);
    g_setenv ("GIT_AUTHOR_EMAIL", "test@example.org", TRUE);
    g_setenv ("GIT_COMMITTER_NAME", "Test", TRUE);
    g_setenv ("GIT_COMMITTER_EMAIL", "test@example.org", TRUE);

    top = g_build_filename (home, "repo", (char *) NULL);
    ck_assert (g_mkdir (top, 0700) == 0);
    git ("init -q -b master");
    git ("config user.name Test");
    git ("config user.email test@example.org");
    put ("a.txt", "one\ntwo\n");
    git ("add a.txt");
    git ("commit -q -m first");
    put ("a.txt", "one\nTWO\n");

    // what the settings of the program give the editor
    edit_options.filesize_threshold = (char *) "64M";
    // the colors of the text are not what is checked: no file of the rules of the syntax
    edit_options.syntax_highlighting = FALSE;
    // the text in UTF-8, as on the terminal of the test
    mc_global.sysconfig_dir = (char *) TEST_SHARE_DIR;
    // the files of bluerig there: git-menu.ini
    mc_global.share_data_dir = (char *) TEST_MISC_DIR;
    load_codepages_list ();
    mc_global.source_codepage = mc_global.display_codepage = get_codepage_index ("UTF-8");
    // a file is saved without a question
    edit_options.confirm_save = FALSE;
    // what main () makes: no macros of the user
    macros_list = g_array_new (TRUE, FALSE, sizeof (macros_t));
    screen_open (SCREEN_ROWS, SCREEN_COLS);
    signal (SIGALRM, hung);
    alarm (20);
}

/* --------------------------------------------------------------------------------------------- */

/* bluerig -G @open [@commit]: the editor with the plugins, the window Git opened as it asks */
static void
start (const char *open, const char *commit)
{
    edit_set_startup_option ("git", top);
    edit_set_startup_option ("git-open", open);
    if (commit != NULL)
        edit_set_startup_option ("git-commit", commit);
    (void) mc_editor_plugin_add (mc_editor_plugin_register ());
    dlg = edit_dialog_new ();
    dlg_init (dlg);
    idle ();
}

/* --------------------------------------------------------------------------------------------- */

static void
setup_status (void)
{
    setup ();
    start ("status", NULL);
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    alarm (0);
    if (dlg != NULL)
    {
        dlg_run_done (dlg);
        widget_destroy (WIDGET (dlg));
        dlg = NULL;
    }
    screen_close ();
    free_codepages_list ();
    g_array_free (macros_list, TRUE);
    macros_list = NULL;
    g_free (top);
    g_free (home);
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* bluerig -G: the window Git on the screen, the changed file in its list, its diff beside */
START_TEST (test_open)
{
    ck_shown ("[ 1 Status ] [ 2 Log ] [ 3 Graph ]");
    ck_shown ("Not staged (1)");
    ck_shown ("M a.txt");
    ck_shown ("Staged (0)");
    ck_shown ("a.txt (Index)");
    ck_shown ("TWO");
    ck_shown ("# On branch master");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F8 asks in a dialog of its own, which reads the terminal: the answer typed before */
START_TEST (test_discard)
{
    char *text;

    screen_type ("y");
    key (KEY_F (8));
    text = get ("a.txt");
    ck_assert_str_eq (text, "one\ntwo\n");
    g_free (text);
    ck_shown ("Not staged (0)");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* No to the question: the change stays */
START_TEST (test_discard_no)
{
    char *text;

    screen_type ("n");
    key (KEY_F (8));
    text = get ("a.txt");
    ck_assert_str_eq (text, "one\nTWO\n");
    g_free (text);
    ck_shown ("M a.txt");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A file git does not track goes: it is deleted */
START_TEST (test_discard_untracked)
{
    char *path;

    put ("b.txt", "new\n");
    key (KEY_F (5));
    ck_shown ("? b.txt");
    key (KEY_END);
    screen_type ("y");
    key (KEY_F (8));
    path = g_build_filename (top, "b.txt", (char *) NULL);
    ck_assert (!g_file_test (path, G_FILE_TEST_EXISTS));
    g_free (path);
    ck_shown ("Not staged (1)");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Space stages the file under the cursor, then commits it with the message typed */
START_TEST (test_stage_commit)
{
    key (' ');
    ck_git ("diff --cached --name-only", "a.txt");
    ck_shown ("Staged (1)");
    key ('c');
    type ("second");
    ck_shown ("second");
    key (KEY_F (2));
    ck_git ("log -1 --format=%s", "second");
    ck_git ("status --porcelain", "");
    ck_shown ("Staged (0)");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a stages them all; space, the cursor gone to the staged ones, takes the file back */
START_TEST (test_stage_all_unstage)
{
    put ("b.txt", "new\n");
    key (KEY_F (5));
    key ('a');
    ck_git ("diff --cached --name-only", "a.txt\nb.txt");
    ck_shown ("Staged (2)");
    // nothing left to stage: the cursor is on the staged ones
    key (KEY_HOME);
    key (' ');
    ck_git ("diff --cached --name-only", "b.txt");
    ck_shown ("Staged (1)");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A commit with nothing staged asks to stage all */
START_TEST (test_commit_stage_all)
{
    key ('c');
    type ("all");
    screen_type ("y");
    key (KEY_F (2));
    ck_git ("log -1 --format=%s", "all");
    ck_git ("show --name-only --format= HEAD", "a.txt");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F3 amends: the message of the last commit to change, the staged change goes in it */
START_TEST (test_amend)
{
    key (' ');
    key (KEY_F (3));
    ck_shown ("first");
    type ("amended ");
    key (KEY_F (2));
    ck_git ("log -1 --format=%s", "amended first");
    ck_git ("rev-list --count HEAD", "1");
    ck_git ("show HEAD:a.txt", "one\nTWO");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The tab Log: the commits, Enter on one its files, Left back to the commits */
START_TEST (test_log)
{
    commit ("b.txt", "b\n", "add b");
    key (KEY_F (5));
    key ('2');
    ck_shown ("add b");
    ck_shown ("first");
    key ('\n');
    ck_shown ("b.txt");
    key (KEY_LEFT);
    ck_shown ("add b");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* r in the log rewords the commit under the cursor */
START_TEST (test_reword)
{
    commit ("b.txt", "b\n", "add b");
    key (KEY_F (5));
    key ('2');
    key ('r');
    ck_shown ("add b");
    type ("now ");
    key (KEY_F (2));
    ck_git ("log -1 --format=%s", "now add b");
    ck_git ("rev-list --count HEAD", "2");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The tab Graph: a branch and its merge */
START_TEST (test_graph)
{
    git ("stash -q");
    git ("switch -q -c side");
    commit ("s.txt", "s\n", "on side");
    git ("switch -q master");
    commit ("m.txt", "m\n", "on master");
    git ("merge -q --no-ff -m merged side");
    key (KEY_F (5));
    key ('3');
    ck_shown ("merged");
    ck_shown ("on side");
    ck_shown ("on master");
    // the commits of the branch merged come right after the merge
    key (KEY_DOWN);
    key ('\n');
    ck_shown ("A s.txt");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* b, the branches: F7 makes one from the branch under the cursor */
START_TEST (test_branch_new)
{
    screen_type (T_F7 "feature\r" T_F10);
    key ('b');
    ck_git ("branch --format=%(refname:short) --list feature", "feature");
    ck_git ("branch --show-current", "master");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Enter on a branch found by the filter switches to it */
START_TEST (test_branch_switch)
{
    git ("branch other");
    screen_type ("other\r");
    key ('b');
    ck_git ("branch --show-current", "other");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F8 deletes a branch, after a question */
START_TEST (test_branch_delete)
{
    git ("branch other");
    screen_type ("other" T_F8 "y" T_F10);
    key ('b');
    ck_git ("branch --format=%(refname:short) --list other", "");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F6, the push: its dialog, cancelled, pushes nothing */
START_TEST (test_push_cancel)
{
    char *bare = g_build_filename (home, "bare.git", (char *) NULL);
    char *args = g_strdup_printf ("remote add origin '%s'", bare);

    git (args);
    g_free (args);
    args = g_strdup_printf ("git init -q --bare '%s'", bare);
    ck_assert (system (args) == 0);
    screen_type (T_F10);
    key (KEY_F (6));
    ck_git ("--git-dir=../bare.git rev-parse --all", "");
    g_free (args);
    g_free (bare);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Enter into the diff, its keys, Esc out of it */
START_TEST (test_diff_keys)
{
    key ('\n');
    ck_shown ("a.txt (Index)");
    key (KEY_DOWN);
    key (KEY_NPAGE);
    key (KEY_HOME);
    key (XCTRL ('s'));
    ck_shown ("TWO");
    key (ESC_CHAR);
    ck_shown ("M a.txt");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The message of the commit of the work tree as the test has it: F11 in it with the key of an
   item of the menu typed before */
static void
message_menu (const char *keys)
{
    screen_type (keys);
    key (KEY_F (11));
}

/* --------------------------------------------------------------------------------------------- */

/* F11 s: the line Signed-off-by of the user at the end of the message */
START_TEST (test_menu_signoff)
{
    key (' ');
    key ('c');
    type ("signed");
    message_menu ("s");
    ck_shown ("Signed-off-by: Test <test@example.org>");
    key (KEY_F (2));
    ck_git ("log -1 --format=%B", "signed\n\nSigned-off-by: Test <test@example.org>");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F11 f: Fixes of the commit named */
START_TEST (test_menu_fixes)
{
    char *line, *sha;

    sha = capture ("log -1 --abbrev=12 --format=%h");
    line = g_strdup_printf ("Fixes: %s (\"first\")", sha);
    key (' ');
    key ('c');
    type ("fix");
    message_menu ("fHEAD" T_ENTER);
    ck_shown (line);
    g_free (line);
    g_free (sha);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F11 c: Co-authored-by of an author of the history but the user */
START_TEST (test_menu_coauthor)
{
    git ("commit -q --allow-empty --author='Other <other@example.org>' -m other");
    key (KEY_F (5));
    key (' ');
    key ('c');
    type ("together");
    message_menu ("c" T_ENTER);
    ck_shown ("Co-authored-by: Other <other@example.org>");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F11 c with nobody else in the history: it says so */
START_TEST (test_menu_coauthor_none)
{
    key ('c');
    message_menu ("c" T_ENTER);
    ck_assert (!shown ("Co-authored-by:"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F11 l: the shape of the message checked, the answer in a message */
START_TEST (test_menu_check)
{
    key ('c');
    type ("a subject line that is far too long for a subject line of a commit, much too long");
    message_menu ("l" T_ENTER);
    ck_shown ("much too long");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F11 r in a reword: the message the commit has back */
START_TEST (test_menu_restore)
{
    key ('2');
    key ('r');
    type ("changed ");
    ck_shown ("changed first");
    message_menu ("r");
    ck_assert (!shown ("changed first"));
    ck_shown ("first");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The menu of the user: commands, what they print put in the message, a trailer, the message */
START_TEST (test_menu_commands)
{
    char *dir = g_build_filename (home, ".config", "bluerig", (char *) NULL);
    char *ini = g_build_filename (dir, "git-menu.ini", (char *) NULL);

    ck_assert (g_mkdir_with_parents (dir, 0700) == 0);
    ck_assert (g_file_set_contents (
        ini,
        "[x]\nlabel = Reviewed\ncommand = echo 'Reviewed-by: A Reviewer <a@example.org>'\n"
        "output = trailer\n"
        "[u]\nlabel = New\ncommand = echo 'new words'\noutput = replace\n"
        "[i]\nlabel = Insert\ncommand = printf mode=$BLUERIG_GIT_MODE\n"
        "[e]\nlabel = Fails\ncommand = echo broken >&2; exit 3\n",
        -1, NULL));
    key (' ');
    key ('c');
    type ("words ");
    message_menu ("i");
    ck_shown ("words mode=commit");
    message_menu ("x");
    ck_shown ("Reviewed-by: A Reviewer <a@example.org>");
    // the message replaced, its trailers kept
    message_menu ("u");
    ck_shown ("new words");
    ck_assert (!shown ("mode=commit"));
    // a command that fails changes nothing: what it said in a message
    message_menu ("e" T_ENTER);
    ck_shown ("new words");
    key (KEY_F (2));
    ck_git ("log -1 --format=%B", "new words\n\nReviewed-by: A Reviewer <a@example.org>");
    g_free (ini);
    g_free (dir);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Ten lines, the first and the last changed in the work tree: two changes in its diff */
static void
two_changes (void)
{
    git ("checkout -q -- a.txt");
    commit ("a.txt", "1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n", "ten");
    put ("a.txt", "ONE\n2\n3\n4\n5\n6\n7\n8\n9\nTEN\n");
    key (KEY_F (5));
}

/* --------------------------------------------------------------------------------------------- */

/* F5 in the diff stages the change of the cursor alone */
START_TEST (test_diff_stage_change)
{
    two_changes ();
    key ('\n');
    key (KEY_F (5));
    ck_git ("show :a.txt", "ONE\n2\n3\n4\n5\n6\n7\n8\n9\n10");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Shift-F5 in the diff copies the lines of the index over the change of the cursor */
START_TEST (test_diff_restore_change)
{
    char *text;

    two_changes ();
    key ('\n');
    screen_type ("y");
    key (KEY_F (15));
    text = get ("a.txt");
    ck_assert_str_eq (text, "1\n2\n3\n4\n5\n6\n7\n8\n9\nTEN\n");
    g_free (text);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A conflict of a merge: the file in the diff with its sides, the side chosen, F2 writes it */
START_TEST (test_merge_conflict)
{
    char *text, *line;

    git ("checkout -q -- a.txt");
    git ("switch -q -c side");
    commit ("a.txt", "one\nSIDE\n", "side");
    git ("switch -q master");
    commit ("a.txt", "one\nMASTER\n", "master");
    // the merge stops on the conflict
    line = g_strdup_printf ("git -C '%s' merge -q side >/dev/null 2>&1", top);
    ck_assert (system (line) != 0);
    g_free (line);
    key (KEY_F (5));
    ck_shown ("U a.txt");
    key ('\n');
    key (KEY_F (6));
    key (KEY_F (2));
    text = get ("a.txt");
    ck_assert_str_eq (text, "one\nSIDE\n");
    g_free (text);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F10 closes the window Git */
START_TEST (test_close)
{
    key (KEY_F (10));
    ck_assert (!shown ("1 Status"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* bluerig -G --commit: the message straight away, a stage of all asked first; the editor goes
   with the commit */
START_TEST (test_start_commit)
{
    screen_type ("y");
    start ("commit", NULL);
    ck_shown ("# On branch master");
    type ("at once");
    key (KEY_F (2));
    ck_git ("log -1 --format=%s", "at once");
    ck_git ("status --porcelain", "");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* bluerig -G --amend: the message of the last commit */
START_TEST (test_start_amend)
{
    start ("amend", NULL);
    ck_shown ("first");
    type ("re-");
    key (KEY_F (2));
    ck_git ("log -1 --format=%s", "re-first");
    ck_git ("rev-list --count HEAD", "1");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* bluerig -G --reword COMMIT: the message of that commit */
START_TEST (test_start_reword)
{
    commit ("b.txt", "b\n", "add b");
    start ("reword", "HEAD~1");
    ck_shown ("first");
    type ("the ");
    key (KEY_F (2));
    ck_git ("log -1 --format=%s HEAD~1", "the first");
    ck_git ("log -1 --format=%s", "add b");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* bluerig -G --show COMMIT: the log, the files of the commit open */
START_TEST (test_start_show)
{
    commit ("b.txt", "b\n", "add b");
    start ("show", "HEAD~1");
    ck_shown ("Commit ");
    ck_shown ("A a.txt");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* bluerig -G --log: the tab Log first */
START_TEST (test_start_log)
{
    start ("log", NULL);
    ck_shown ("first");
    key ('1');
    ck_shown ("M a.txt");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A commit that is not there: said so, and nothing else opened */
START_TEST (test_start_show_none)
{
    screen_type (T_ENTER);
    start ("show", "nosuchcommit");
    ck_assert (!shown ("A a.txt"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    Suite *suite;
    SRunner *runner;
    TCase *tc_core, *tc_start;
    int failed;

    // the window Git opened on Status before each test
    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup_status, teardown);
    tcase_add_test (tc_core, test_open);
    tcase_add_test (tc_core, test_discard);
    tcase_add_test (tc_core, test_discard_no);
    tcase_add_test (tc_core, test_discard_untracked);
    tcase_add_test (tc_core, test_stage_commit);
    tcase_add_test (tc_core, test_stage_all_unstage);
    tcase_add_test (tc_core, test_commit_stage_all);
    tcase_add_test (tc_core, test_amend);
    tcase_add_test (tc_core, test_log);
    tcase_add_test (tc_core, test_reword);
    tcase_add_test (tc_core, test_graph);
    tcase_add_test (tc_core, test_branch_new);
    tcase_add_test (tc_core, test_branch_switch);
    tcase_add_test (tc_core, test_branch_delete);
    tcase_add_test (tc_core, test_push_cancel);
    tcase_add_test (tc_core, test_diff_keys);
    tcase_add_test (tc_core, test_menu_signoff);
    tcase_add_test (tc_core, test_menu_fixes);
    tcase_add_test (tc_core, test_menu_coauthor);
    tcase_add_test (tc_core, test_menu_coauthor_none);
    tcase_add_test (tc_core, test_menu_check);
    tcase_add_test (tc_core, test_menu_restore);
    tcase_add_test (tc_core, test_menu_commands);
    tcase_add_test (tc_core, test_diff_stage_change);
    tcase_add_test (tc_core, test_diff_restore_change);
    tcase_add_test (tc_core, test_merge_conflict);
    tcase_add_test (tc_core, test_close);

    // the way bluerig -G is started, the test opens the window itself
    tc_start = tcase_create ("Start");
    tcase_add_checked_fixture (tc_start, setup, teardown);
    tcase_add_test (tc_start, test_start_commit);
    tcase_add_test (tc_start, test_start_amend);
    tcase_add_test (tc_start, test_start_reword);
    tcase_add_test (tc_start, test_start_show);
    tcase_add_test (tc_start, test_start_log);
    tcase_add_test (tc_start, test_start_show_none);

    suite = suite_create (TEST_SUITE_NAME);
    suite_add_tcase (suite, tc_core);
    suite_add_tcase (suite, tc_start);
    runner = srunner_create (suite);
    srunner_set_log (runner, "-");
    srunner_run_all (runner, CK_ENV);
    failed = srunner_ntests_failed (runner);
    srunner_free (runner);

    return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* --------------------------------------------------------------------------------------------- */
