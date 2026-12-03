/*
   The user menu of the editor on the screen: its entries, its conditions, the commands run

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

#define TEST_SUITE_NAME "/screen/usermenu"

#include "tests/mctest.h"

#include "tests/screen/editor.h"

#include "src/execute.h"

/* the shell the commands of the menu run in */
static mc_shell_t shell = { SHELL_SH, NULL, NULL, NULL };

/* the menu of the user: an entry for every file, one for C files only, one that gives the
   editor a block */
static const char menu[] = "a   Write the name of the file\n"
                           "    echo %f > %d/out.txt\n"
                           "\n"
                           "+ f *.c\n"
                           "c   Only for C\n"
                           "    echo c > out.txt\n"
                           "\n"
                           "i   Insert a line\n"
                           "    echo inserted > %b\n";

/* a note opened in the directory of the work; the shell; no pause after a command */
static void
setup (void)
{
    edit_arg_t *arg;
    char *path;

    editor_setup ("work");
    put ("note.txt", "the note\n");
    put ("../.config/bluerig/menu", menu);
    shell.path = g_find_program_in_path ("sh");
    mc_global.shell = &shell;
    pause_after_run = pause_never;
    ck_assert (g_chdir (top) == 0);
    editor_start ();
    path = g_build_filename (top, "note.txt", (char *) NULL);
    arg = edit_arg_new (path, 0);
    ck_assert (edit_load_file_from_filename (dlg, arg));
    edit_arg_free (arg);
    g_free (path);
    idle ();
}

static void
teardown (void)
{
    editor_teardown ();
    mc_global.shell = NULL;
    MC_PTR_FREE (shell.path);
}

/* F11, the answers asked for before given */
static void
user_menu (void)
{
    key (KEY_F (11));
    ck_assert (answered ());
}

/* --------------------------------------------------------------------------------------------- */

/* @rel in the directory of the work opened in the editor */
static void
open_file (const char *rel)
{
    edit_arg_t *arg;
    char *path = g_build_filename (top, rel, (char *) NULL);

    arg = edit_arg_new (path, 0);
    ck_assert (edit_load_file_from_filename (dlg, arg));
    edit_arg_free (arg);
    g_free (path);
    idle ();
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* the entries for the file: the hotkey runs one in the shell, %f and %d given; the editor back */
START_TEST (test_run)
{
    char *out;

    answer ("| a   Write the name of the file |", "a");
    user_menu ();
    out = get ("out.txt");
    // %f in the editor is the whole path
    ck_assert (g_str_has_suffix (out, "/work/note.txt\n"));
    g_free (out);
    ck_shown ("the note");
    ck_assert (!shown ("User menu"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* what the command writes to the block file %b comes into the text */
START_TEST (test_block)
{
    answer ("User menu", "i");
    user_menu ();
    ck_shown ("inserted");
    ck_shown ("the note");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the entry with the condition of C files there in a C file only; F10 runs nothing */
START_TEST (test_condition)
{
    put ("main.c", "int main;\n");
    open_file ("main.c");
    answer ("| c   Only for C ", T_DOWN T_ENTER);
    user_menu ();
    ck_assert (g_file_test ("out.txt", G_FILE_TEST_EXISTS));

    ck_assert (g_unlink ("out.txt") == 0);
    answer ("| c   Only for C ", T_F10);
    user_menu ();
    ck_assert (!g_file_test ("out.txt", G_FILE_TEST_EXISTS));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the menu in the directory of the work comes before that of the user */
START_TEST (test_local_menu)
{
    put (".bluerig.menu", "l   The local one\n    echo local > out.txt\n");
    ck_assert (g_chmod (".bluerig.menu", 0600) == 0);
    answer ("| l   The local one ", "l");
    user_menu ();
    {
        char *out = get ("out.txt");

        ck_assert_str_eq (out, "local\n");
        g_free (out);
    }
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a menu with no entry for the file says so */
START_TEST (test_no_entries)
{
    put ("../.config/bluerig/menu", "+ f *.c\nc   Only for C\n    echo c\n");
    answer ("No suitable entries found", T_ENTER);
    user_menu ();
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_run);
    tcase_add_test (tc_core, test_block);
    tcase_add_test (tc_core, test_condition);
    tcase_add_test (tc_core, test_local_menu);
    tcase_add_test (tc_core, test_no_entries);

    return mctest_run_all (tc_core);
}
