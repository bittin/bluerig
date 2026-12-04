/*
   The commands of the file of the editor on the screen: Save, Save as with its line breaks, the
   save modes, a save with sudo, a block saved and a file inserted, Goto line, the question on
   closing a modified file, the history of undo, the files of the menu and of the syntax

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

#define TEST_SUITE_NAME "/screen/editcmd"

#include "tests/mctest.h"

#include <sys/stat.h>

#include "tests/screen/editor.h"

#include "src/editor/editwidget.h"  // struct WEdit

/*** file scope functions ************************************************************************/

static void
setup (void)
{
    editor_setup ("files");
    // what the settings of the program give: backups end in ~
    edit_options.backup_ext = g_strdup ("~");
    edit_options.save_mode = EDIT_QUICK_SAVE;
    editor_start ();
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    editor_teardown ();
    g_free (edit_options.backup_ext);
    edit_options.backup_ext = NULL;
    edit_options.save_mode = EDIT_QUICK_SAVE;
}

/* --------------------------------------------------------------------------------------------- */

/* the window of the editor in front */
static WEdit *
editor (void)
{
    return edit_find_editor (dlg);
}

/* --------------------------------------------------------------------------------------------- */

/* a command as the menu gives it: to the dialog, else to the window in front */
static void
cmd (long command)
{
    (void) send_message (dlg, WIDGET (menubar_find (dlg)), MSG_ACTION, command, NULL);
    idle ();
}

/* --------------------------------------------------------------------------------------------- */

/* the text of the window in front */
static char *
text (void)
{
    const WEdit *e = editor ();
    GString *s = g_string_new ("");
    off_t i;

    for (i = 0; i < e->buffer.size; i++)
        g_string_append_c (s, (char) edit_buffer_get_byte (&e->buffer, i));
    return g_string_free (s, FALSE);
}

/* --------------------------------------------------------------------------------------------- */

#define ck_text(expected)                                                                          \
    do                                                                                             \
    {                                                                                              \
        char *t_ = text ();                                                                        \
                                                                                                   \
        ck_assert_str_eq (t_, (expected));                                                         \
        g_free (t_);                                                                               \
    }                                                                                              \
    while (0)

#define ck_file(rel, expected)                                                                     \
    do                                                                                             \
    {                                                                                              \
        char *f_ = get (rel);                                                                      \
                                                                                                   \
        ck_assert_str_eq (f_, (expected));                                                         \
        g_free (f_);                                                                               \
    }                                                                                              \
    while (0)

/* --------------------------------------------------------------------------------------------- */

/* the file @rel of the directory of the test opened in a window of its own */
static void
open_file (const char *rel)
{
    char *path = g_build_filename (top, rel, (char *) NULL);
    edit_arg_t *arg = edit_arg_new (path, 0);

    ck_assert (edit_load_file_from_filename (dlg, arg));
    edit_arg_free (arg);
    g_free (path);
    idle ();
}

/* --------------------------------------------------------------------------------------------- */

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

#define T_TAB "\t"
#define T_ESC "\033\033"

/* Save as a new file; as a file that is there, overwritten or not; as a directory; with the line
   breaks of Windows */
START_TEST (test_save_as)
{
    char *keys;

    type ("one\ntwo");
    keys = g_strconcat (top, "/saved.txt" T_ENTER, (char *) NULL);
    answer ("Save As", keys);
    cmd (CK_SaveAs);
    ck_assert (answered ());
    g_free (keys);
    ck_file ("saved.txt", "one\ntwo");
    ck_assert (!editor ()->modified);

    put ("there.txt", "old");
    type ("!");
    keys = g_strconcat ("\025", top, "/there.txt" T_ENTER, (char *) NULL);
    answer ("Save As", keys);
    answer ("A file already exists", "\033c");
    cmd (CK_SaveAs);
    ck_assert (answered ());
    ck_file ("there.txt", "old");
    answer ("Save As", keys);
    answer ("A file already exists", T_ENTER);
    cmd (CK_SaveAs);
    ck_assert (answered ());
    g_free (keys);
    ck_file ("there.txt", "one\ntwo!");

    keys = g_strconcat ("\025", top, T_ENTER, (char *) NULL);
    answer ("Save As", keys);
    answer ("not a regular file", T_ENTER);
    cmd (CK_SaveAs);
    ck_assert (answered ());
    g_free (keys);

    keys = g_strconcat ("\025", top, "/dos.txt" T_TAB "w" T_ENTER, (char *) NULL);
    answer ("Save As", keys);
    cmd (CK_SaveAs);
    ck_assert (answered ());
    g_free (keys);
    ck_file ("dos.txt", "one\r\ntwo!");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Save of a file as it is: quick; safe, through a file of its own; with a backup; through the
   filter of a compressed file */
START_TEST (test_save_modes)
{
    char *packed;

    put ("a.txt", "a\n");
    open_file ("a.txt");
    type ("1");
    cmd (CK_Save);
    ck_file ("a.txt", "1a\n");

    edit_options.save_mode = EDIT_SAFE_SAVE;
    type ("2");
    cmd (CK_Save);
    ck_file ("a.txt", "12a\n");

    edit_options.save_mode = EDIT_DO_BACKUP;
    type ("3");
    cmd (CK_Save);
    ck_file ("a.txt", "123a\n");
    ck_file ("a.txt~", "12a\n");

    // a new file needs no safe save
    edit_options.save_mode = EDIT_SAFE_SAVE;
    packed = g_strconcat ("\025", top, "/a.txt.gz" T_ENTER, (char *) NULL);
    answer ("Save As", packed);
    cmd (CK_SaveAs);
    ck_assert (answered ());
    g_free (packed);
    {
        char *argv[] = { (char *) "gzip", (char *) "-dc", NULL, NULL };
        char *out = NULL;

        argv[2] = g_build_filename (top, "a.txt.gz", (char *) NULL);
        ck_assert (g_spawn_sync (NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, &out, NULL,
                                 NULL, NULL));
        ck_assert_str_eq (out, "123a\n");
        g_free (out);
        g_free (argv[2]);
    }
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a file with another name too: detached or not, or the save given up; a file changed on the disk
   meanwhile: saved anyway or not */
START_TEST (test_save_questions)
{
    char *a = g_build_filename (top, "a.txt", (char *) NULL);
    char *b = g_build_filename (top, "b.txt", (char *) NULL);

    put ("a.txt", "a\n");
    ck_assert_int_eq (link (a, b), 0);
    open_file ("a.txt");
    type ("1");
    answer ("hard-links", "\033c");
    cmd (CK_Save);
    ck_assert (answered ());
    ck_file ("b.txt", "a\n");
    answer ("hard-links", "\033y");
    cmd (CK_Save);
    ck_assert (answered ());
    ck_file ("a.txt", "1a\n");
    ck_file ("b.txt", "a\n");

    // someone else wrote it a second later
    sleep (1);
    put ("a.txt", "theirs\n");
    type ("2");
    answer ("modified in the meantime", T_ENTER);
    cmd (CK_Save);
    ck_assert (answered ());
    ck_file ("a.txt", "theirs\n");
    answer ("modified in the meantime", "\033y");
    cmd (CK_Save);
    ck_assert (answered ());
    ck_file ("a.txt", "12a\n");
    g_free (b);
    g_free (a);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a file the user may not write: saved with sudo, its password asked; a wrong one, tried again;
   given up */
START_TEST (test_save_sudo)
{
    char *bin = g_build_filename (home, "bin", (char *) NULL);
    char *sudo = g_build_filename (bin, "sudo", (char *) NULL);
    char *path;

    // sudo of the test: the password on the first line, then tee -- FILE
    ck_assert_int_eq (g_mkdir (bin, 0700), 0);
    ck_assert (g_file_set_contents (sudo,
                                    "#!/bin/sh\n"
                                    "read pw\n"
                                    "[ \"$pw\" = secret ] || exit 1\n"
                                    "chmod u+w \"$6\" && cat > \"$6\"\n",
                                    -1, NULL));
    ck_assert_int_eq (chmod (sudo, 0700), 0);
    path = g_strconcat (bin, ":", g_getenv ("PATH"), (char *) NULL);
    g_setenv ("PATH", path, TRUE);
    g_free (path);

    put ("ro.txt", "ro\n");
    path = g_build_filename (top, "ro.txt", (char *) NULL);
    ck_assert_int_eq (chmod (path, 0444), 0);
    open_file ("ro.txt");
    type ("x");
    answer ("Save with sudo", "wrong" T_ENTER);
    answer ("Wrong password", T_ENTER);
    answer ("Save with sudo", "secret" T_ENTER);
    cmd (CK_Save);
    ck_assert (answered ());
    ck_file ("ro.txt", "xro\n");
    ck_assert (!editor ()->modified);
    g_free (path);
    g_free (sudo);
    g_free (bin);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the save with sudo given up: after a wrong password, and at once */
START_TEST (test_save_sudo_cancel)
{
    char *path;

    put ("ro.txt", "ro\n");
    path = g_build_filename (top, "ro.txt", (char *) NULL);
    ck_assert_int_eq (chmod (path, 0444), 0);
    // a sudo that takes no password
    {
        char *bin = g_build_filename (home, "bin", (char *) NULL);
        char *sudo = g_build_filename (bin, "sudo", (char *) NULL);
        char *search = g_strconcat (bin, ":", g_getenv ("PATH"), (char *) NULL);

        ck_assert_int_eq (g_mkdir (bin, 0700), 0);
        ck_assert (g_file_set_contents (sudo, "#!/bin/sh\ncat > /dev/null\nexit 1\n", -1, NULL));
        ck_assert_int_eq (chmod (sudo, 0700), 0);
        g_setenv ("PATH", search, TRUE);
        g_free (search);
        g_free (sudo);
        g_free (bin);
    }
    open_file ("ro.txt");
    type ("y");
    answer ("Save with sudo", "wrong" T_ENTER);
    answer ("Wrong password", "\033c");
    cmd (CK_Save);
    ck_assert (answered ());

    ck_file ("ro.txt", "ro\n");

    answer ("Save with sudo", "\033c");
    cmd (CK_Save);
    ck_assert (answered ());
    g_free (path);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the dialog of the save modes: a backup with an extension of its own */
START_TEST (test_save_mode_dialog)
{
    answer ("Edit Save Mode", "\033d" T_TAB "\025.bak" T_ENTER);
    cmd (CK_OptionsSaveMode);
    ck_assert (answered ());
    ck_assert_int_eq (edit_options.save_mode, EDIT_DO_BACKUP);
    ck_assert_str_eq (edit_options.backup_ext, ".bak");
    answer ("Edit Save Mode", "\033q" T_ESC);
    cmd (CK_OptionsSaveMode);
    ck_assert (answered ());
    ck_assert_int_eq (edit_options.save_mode, EDIT_DO_BACKUP);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a block saved to a file; a file inserted; one that is not there */
START_TEST (test_block_and_insert)
{
    char *keys;

    put ("in.txt", "inserted");
    type ("abcdef");
    key (KEY_HOME);
    key (KEY_RIGHT);
    cmd (CK_Mark);
    key (KEY_RIGHT);
    key (KEY_RIGHT);
    cmd (CK_Mark);
    keys = g_strconcat ("\025", top, "/block.txt" T_ENTER, (char *) NULL);
    answer ("Save block", keys);
    cmd (CK_BlockSave);
    ck_assert (answered ());
    g_free (keys);
    ck_file ("block.txt", "bc");

    key (KEY_END);
    keys = g_strconcat ("\025", top, "/in.txt" T_ENTER, (char *) NULL);
    answer ("Insert file", keys);
    cmd (CK_InsertFile);
    ck_assert (answered ());
    g_free (keys);
    ck_text ("abcdefinserted");

    answer ("Insert file", "\025/no/such/file" T_ENTER);
    answer ("Cannot insert file", T_ENTER);
    cmd (CK_InsertFile);
    ck_assert (answered ());

    // with no block nothing is asked
    cmd (CK_Mark);
    cmd (CK_Mark);
    cmd (CK_BlockSave);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Goto line: a line, a line from the end, what is no number, nothing */
START_TEST (test_goto)
{
    type ("1\n2\n3\n4\n5\n6");
    answer ("Goto line", "3" T_ENTER);
    cmd (CK_Goto);
    ck_assert_int_eq (editor ()->buffer.curs_line, 2);
    // -1 is the last line, -2 the one before
    answer ("Goto line", "\025-2" T_ENTER);
    cmd (CK_Goto);
    ck_assert_int_eq (editor ()->buffer.curs_line, 4);
    answer ("Goto line", "\025x" T_ENTER);
    cmd (CK_Goto);
    ck_assert_int_eq (editor ()->buffer.curs_line, 4);
    answer ("Goto line", "\025" T_ENTER);
    cmd (CK_Goto);
    ck_assert (answered ());
    ck_assert_int_eq (editor ()->buffer.curs_line, 4);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a modified file closed: Cancel keeps it, Yes saves it, No drops the changes */
START_TEST (test_close_modified)
{
    put ("a.txt", "a\n");
    open_file ("a.txt");
    type ("1");
    answer ("was modified", "\033c");
    cmd (CK_Close);
    ck_assert (answered ());
    ck_assert_ptr_nonnull (strstr (editor ()->filename, "/a.txt"));
    answer ("was modified", "\033y");
    cmd (CK_Close);
    ck_assert (answered ());
    ck_file ("a.txt", "1a\n");

    // the window of no name: No
    type ("lost");
    answer ("[NoName]", "\033n");
    cmd (CK_Close);
    ck_assert (answered ());
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the history of undo: nothing; the changes, undone up to one chosen and done again */
START_TEST (test_undo_history)
{
    answer ("Nothing to undo", T_ENTER);
    cmd (CK_UndoHistory);
    ck_assert (answered ());

    type ("abc");
    type ("\n");
    type ("def");
    key (KEY_BACKSPACE);
    // the newest change is chosen: up to the line break undone
    answer ("Undo History", "\033OA\033OA" T_ENTER);
    cmd (CK_UndoHistory);
    ck_assert (answered ());
    ck_text ("abc");
    // the last of the changes undone done again
    answer ("Undo History", "\033OF" T_ENTER);
    cmd (CK_UndoHistory);
    ck_assert (answered ());
    ck_text ("abc\nde");
    // closed with nothing chosen
    answer ("Undo History", T_ESC);
    cmd (CK_UndoHistory);
    ck_assert (answered ());
    ck_text ("abc\nde");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a file that ends with no line break, when that is checked: saved on Continue, not on Cancel; a
   save confirmed or not */
START_TEST (test_save_checks)
{
    put ("a.txt", "a\n");
    open_file ("a.txt");
    key (KEY_END);
    key (KEY_DOWN);
    type ("b");
    edit_options.check_nl_at_eof = TRUE;
    answer ("does not end with a newline", "\033c");
    cmd (CK_Save);
    ck_assert (answered ());
    ck_file ("a.txt", "a\n");
    answer ("does not end with a newline", T_ENTER);
    cmd (CK_Save);
    ck_assert (answered ());
    ck_file ("a.txt", "a\nb");
    edit_options.check_nl_at_eof = FALSE;

    edit_options.confirm_save = TRUE;
    type ("c");
    answer ("Confirm save file", "\033c");
    cmd (CK_Save);
    ck_assert (answered ());
    ck_file ("a.txt", "a\nb");
    answer ("Confirm save file", T_ENTER);
    cmd (CK_Save);
    ck_assert (answered ());
    ck_file ("a.txt", "a\nbc");
    edit_options.confirm_save = FALSE;
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the files of the menu and of the syntax opened to be edited: that of the directory, that of the
   user, and none; the user's Syntax made from nothing */
START_TEST (test_menu_and_syntax_files)
{
    char *old = g_get_current_dir ();
    char *path;

    ck_assert_int_eq (chdir (top), 0);
    answer ("Which menu file", "\033l");
    cmd (CK_EditUserMenu);
    ck_assert (answered ());
    ck_assert_ptr_nonnull (strstr (editor ()->filename, "/files/.bluerig.menu"));
    answer ("Which menu file", "\033u");
    cmd (CK_EditUserMenu);
    ck_assert (answered ());
    ck_assert_ptr_nonnull (strstr (editor ()->filename, "/.config/bluerig/menu"));
    answer ("Which menu file", T_ESC);
    cmd (CK_EditUserMenu);
    ck_assert (answered ());

    cmd (CK_EditSyntaxFile);
    path = mc_config_get_full_path (EDIT_SYNTAX_FILE);
    ck_assert_str_eq (editor ()->filename, path);
    ck_assert (g_file_test (path, G_FILE_TEST_IS_REGULAR));
    // there already: opened as it is
    cmd (CK_EditSyntaxFile);
    ck_assert_str_eq (editor ()->filename, path);
    g_free (path);
    ck_assert_int_eq (chdir (old), 0);
    g_free (old);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a file opened by its name in the chooser of files; nothing chosen */
START_TEST (test_load)
{
    char *keys;

    put ("loaded.txt", "loaded\n");
    // the list has the focus: Shift-Tab to the line of the path
    keys = g_strconcat ("\033[Z\025", top, "/loaded.txt" T_ENTER, (char *) NULL);
    answer ("Load", keys);
    cmd (CK_EditFile);
    ck_assert (answered ());
    g_free (keys);
    ck_text ("loaded\n");
    answer ("Load", T_ESC);
    cmd (CK_EditFile);
    ck_assert (answered ());
    ck_text ("loaded\n");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the switches of the view: each one turned and turned back */
START_TEST (test_view_switches)
{
    const gboolean syntax = edit_options.syntax_highlighting;
    const gboolean margin = edit_options.show_right_margin;
    const gboolean control = edit_options.show_control_chars;
    const gboolean numbers = edit_options.line_state;

    type ("a\tb  \n");
    cmd (CK_SyntaxOnOff);
    ck_assert (edit_options.syntax_highlighting != syntax);
    cmd (CK_SyntaxOnOff);
    cmd (CK_ShowTabTws);
    cmd (CK_ShowTabTws);
    cmd (CK_ShowMargin);
    ck_assert (edit_options.show_right_margin != margin);
    cmd (CK_ShowMargin);
    cmd (CK_ShowControlChars);
    ck_assert (edit_options.show_control_chars != control);
    cmd (CK_ShowControlChars);
    cmd (CK_ShowNumbers);
    ck_assert (edit_options.line_state != numbers);
    ck_assert_int_eq (edit_options.line_state_width,
                      edit_options.line_state ? LINE_STATE_WIDTH : 0);
    cmd (CK_ShowNumbers);
    cmd (CK_Refresh);
    ck_assert (edit_options.syntax_highlighting == syntax);
    ck_assert (edit_options.line_state == numbers);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a block copied to the clipboard file, cut to it, and pasted from it; with no block nothing */
START_TEST (test_clipboard_file)
{
    char *clip = mc_config_get_full_path (EDIT_HOME_CLIP_FILE);
    char *got = NULL;

    {
        char *dir = g_path_get_dirname (clip);

        ck_assert_int_eq (g_mkdir_with_parents (dir, 0700), 0);
        g_free (dir);
    }
    type ("hello world");
    key (KEY_HOME);
    cmd (CK_Mark);
    key (KEY_RIGHT);
    key (KEY_RIGHT);
    key (KEY_RIGHT);
    key (KEY_RIGHT);
    key (KEY_RIGHT);
    cmd (CK_Mark);
    cmd (CK_Store);
    ck_assert (g_file_get_contents (clip, &got, NULL, NULL));
    ck_assert_str_eq (got, "hello");
    g_free (got);
    ck_text ("hello world");

    cmd (CK_Mark);
    key (KEY_LEFT);
    key (KEY_LEFT);
    key (KEY_LEFT);
    key (KEY_LEFT);
    key (KEY_LEFT);
    cmd (CK_Mark);
    cmd (CK_Cut);
    ck_text (" world");
    key (KEY_END);
    cmd (CK_Paste);
    ck_text (" worldhello");

    // no block: nothing stored
    cmd (CK_Store);
    cmd (CK_Cut);
    ck_text (" worldhello");
    g_free (clip);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the codepage of the text chosen; the choice given up */
START_TEST (test_codepage)
{
    answer ("Choose codepage", T_ESC);
    cmd (CK_SelectCodepage);
    ck_assert (answered ());
    answer ("Choose codepage", T_ENTER);
    cmd (CK_SelectCodepage);
    ck_assert (answered ());
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);

    tcase_add_test (tc_core, test_save_as);
    tcase_add_test (tc_core, test_save_modes);
    tcase_add_test (tc_core, test_save_questions);
    tcase_add_test (tc_core, test_save_sudo);
    tcase_add_test (tc_core, test_save_sudo_cancel);
    tcase_add_test (tc_core, test_save_mode_dialog);
    tcase_add_test (tc_core, test_block_and_insert);
    tcase_add_test (tc_core, test_goto);
    tcase_add_test (tc_core, test_close_modified);
    tcase_add_test (tc_core, test_undo_history);
    tcase_add_test (tc_core, test_save_checks);
    tcase_add_test (tc_core, test_menu_and_syntax_files);
    tcase_add_test (tc_core, test_load);
    tcase_add_test (tc_core, test_view_switches);
    tcase_add_test (tc_core, test_clipboard_file);
    tcase_add_test (tc_core, test_codepage);

    return mctest_run_all (tc_core);
}

/* --------------------------------------------------------------------------------------------- */
