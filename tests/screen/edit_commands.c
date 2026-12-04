/*
   The commands of the editor on a text: each row of a table, a text, where the cursor is, the
   options set, the commands one by one, and the text and the cursor they leave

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

#define TEST_SUITE_NAME "/screen/edit_commands"

#include "tests/mctest.h"

#include "tests/screen/editor.h"

#include "src/editor/editwidget.h"  // struct WEdit

/*** file scope macro definitions ****************************************************************/

/* a character typed, among the commands */
#define CH(c) (0x40000000L | (unsigned char) (c))
/* the end of the commands */
#define END G_MINLONG

/* the options of a row */
#define O_NOPERSIST (1 << 0)  // a key typed over a block replaces it
#define O_BEYOND    (1 << 1)  // the cursor goes past the end of a line
#define O_BTABS     (1 << 2)  // backspace through the indent at once
#define O_NOHALF    (1 << 3)  // no half tabs of four spaces
#define O_PARA      (1 << 4)  // paragraphs formatted while typed
#define O_TYPEWRAP  (1 << 5)  // a line broken when typed past the margin
#define O_NOINDENT  (1 << 6)  // Enter does not indent
#define O_OVERWRITE (1 << 7)  // typed over the text

/*** file scope variables ************************************************************************/

// clang-format off
static const struct cmd_ds
{
    const char *name;
    int options;
    const char *text;
    off_t start;
    long cmds[16];
    const char *expected;
    off_t cursor;  // -1: not checked
    long line;     // -1: not checked
} cmd_ds[] = {
    { "backspace through tabs", O_BTABS, "\t\tx", 2, { CK_BackSpace, END }, "x", 0, -1 },
    { "backspace a half tab", 0, "        x", 8, { CK_BackSpace, END }, "    x", 4, -1 },
    { "delete a half tab", 0, "        x", 0, { CK_Delete, END }, "    x", 0, -1 },
    { "no half tabs", O_NOHALF, "        x", 8, { CK_BackSpace, CK_Delete, END }, "       ", 7, -1 },
    { "typed over a block", O_NOPERSIST, "abcdef", 0,
      { CK_MarkRight, CK_MarkRight, CH ('X'), END }, "Xcdef", 1, -1 },
    { "backspace over a block", O_NOPERSIST, "abcdef", 0,
      { CK_MarkRight, CK_MarkRight, CK_BackSpace, END }, "cdef", 0, -1 },
    { "delete over a block", O_NOPERSIST, "abcdef", 0,
      { CK_MarkRight, CK_MarkRight, CK_Delete, END }, "cdef", 0, -1 },
    { "tab shifts a block", O_NOPERSIST, "a\nb\n", 0,
      { CK_MarkDown, CK_MarkDown, CK_Tab, END }, "\ta\n\tb\n", -1, -1 },
    { "complete shifts a block back", O_NOPERSIST, "\ta\n\tb\n", 0,
      { CK_MarkDown, CK_MarkDown, CK_Complete, END }, "a\nb\n", -1, -1 },
    { "typed past the end", O_BEYOND, "ab\n", 2,
      { CK_Right, CK_Right, CH ('x'), END }, "ab  x\n", 5, -1 },
    { "backspace past the end", O_BEYOND, "ab\n", 2,
      { CK_Right, CK_Right, CK_BackSpace, CH ('x'), END }, "ab x\n", 4, -1 },
    { "delete past the end", O_BEYOND, "ab\ncd", 2, { CK_Right, CK_Delete, END }, "ab cd", 3, -1 },
    /* the spaces up to the cursor, then the line break as the end of the word */
    { "word deleted past the end", O_BEYOND, "ab\ncd", 2,
      { CK_Right, CK_DeleteToWordEnd, END }, "ab cd", 3, -1 },
    { "tab past the end", O_BEYOND, "ab\n", 2, { CK_Right, CK_Tab, END }, "ab \t\n", 4, -1 },
    { "left past the end", O_BEYOND, "ab\n", 2,
      { CK_Right, CK_Right, CK_Left, CH ('x'), END }, "ab x\n", 4, -1 },
    { "a block copied past the end", O_BEYOND, "ab\n", 0,
      { CK_MarkRight, CK_MarkRight, CK_End, CK_Right, CK_Copy, END }, "ab ab\n", -1, -1 },
    { "overwrite", O_OVERWRITE, "abc\n", 0,
      { CH ('x'), CH ('y'), CH ('z'), CH ('w'), END }, "xyzw\n", 4, -1 },
    /* the line breaks after the space, which stays at its end */
    { "typewriter wrap", O_TYPEWRAP, "", 0,
      { CH ('a'), CH ('a'), CH (' '), CH ('b'), CH ('b'), CH ('b'), CH ('b'), END },
      "aa \nbbbb", -1, 1 },
    { "typewriter wrap with no space", O_TYPEWRAP, "", 0,
      { CH ('a'), CH ('a'), CH ('a'), CH ('a'), CH ('a'), CH ('a'), END }, "aaaaa\na", -1, 1 },
    { "typewriter wrap by tab", O_TYPEWRAP, "aaaa", 4, { CK_Tab, END }, "aaaa\t\n", -1, 1 },
    { "paragraph formatted when typed", O_PARA, "", 0,
      { CH ('a'), CH ('a'), CH (' '), CH ('b'), CH ('b'), CH (' '), CH ('c'), CH ('c'), END },
      "aa bb\ncc", -1, -1 },
    { "paragraph formatted on delete", O_PARA, "aa\nbb", 2,
      { CK_Delete, CK_BackSpace, END }, "abb", -1, -1 },
    { "paragraph formatted on tab and enter", O_PARA | O_NOINDENT, "aa bb", 5,
      { CK_Tab, CK_Enter, CH ('c'), END }, "aa bb\t\nc", 8, 1 },
    { "column marked to the right and down", 0, "abc\ndef\nghi\n", 0,
      { CK_MarkColumnRight, CK_MarkColumnRight, CK_MarkColumnDown, CK_Remove, END },
      "c\nf\nghi\n", -1, -1 },
    /* from the third column to the first: the block is the first */
    { "column marked left and up", 0, "abc\ndef\nghi\n", 6,
      { CK_MarkColumnLeft, CK_MarkColumnLeft, CK_MarkColumnUp, CK_Remove, END },
      "c\nf\nghi\n", -1, -1 },
    { "column marked by pages", 0, "a\nb\nc\n", 0,
      { CK_MarkColumnPageDown, CK_MarkColumnPageUp, CK_MarkColumnParagraphDown,
        CK_MarkColumnParagraphUp, CK_MarkColumnScrollDown, CK_MarkColumnScrollUp, END },
      "a\nb\nc\n", -1, 0 },
    { "column mark undone", 0, "abc\ndef\n", 0,
      { CK_MarkColumn, CK_Down, CK_Right, CK_MarkColumn, CK_Mark, CK_Mark, CK_Unmark, CK_Undo,
        CK_Undo, CK_Undo, CK_Redo, CK_Redo, END },
      "abc\ndef\n", -1, -1 },
    { "a word and a line marked out of a column", 0, "ab cd\n", 0,
      { CK_MarkColumn, CK_Right, CK_MarkColumn, CK_MarkWord, CK_MarkColumn, CK_MarkColumn,
        CK_MarkLine, CK_Remove, END },
      "\n", 0, -1 },
    { "scroll", 0, "a\nb\nc\nd\n", 0,
      { CK_ScrollDown, CK_ScrollDown, CK_ScrollUp, END }, "a\nb\nc\nd\n", -1, 1 },
    { "a block moved", 0, "abc def", 0,
      { CK_Mark, CK_Right, CK_Right, CK_Right, CK_Mark, CK_End, CK_Move, END }, " defabc", -1, -1 },
    { "a block copied and removed", 0, "abc", 0,
      { CK_Mark, CK_Right, CK_Mark, CK_End, CK_Copy, CK_Remove, END }, "bca", -1, -1 },
    { "a column moved", 0, "ab\ncd\n", 0,
      { CK_MarkColumn, CK_Right, CK_Down, CK_MarkColumn, CK_Up, CK_End, CK_Move, END },
      "ba\ndc\n", -1, -1 },
    { "a column copied", 0, "ab\ncd\n", 0,
      { CK_MarkColumn, CK_Right, CK_Down, CK_MarkColumn, CK_Up, CK_End, CK_Copy, END },
      "aba\ncdc\n", -1, -1 },
    { "bookmarks", 0, "a\nb\nc\nd\ne\n", 0,
      { CK_Down, CK_Bookmark, CK_Down, CK_Down, CK_Bookmark, CK_Top, CK_BookmarkNext,
        CK_BookmarkNext, CK_BookmarkPrev, END },
      "a\nb\nc\nd\ne\n", -1, 1 },
    { "a bookmark taken off", 0, "a\nb\nc\n", 0,
      { CK_Bookmark, CK_Bookmark, CK_Down, CK_Bookmark, CK_BookmarkFlush, CK_Top,
        CK_BookmarkNext, END },
      "a\nb\nc\n", -1, 0 },
    { "undo of moves and a block", 0, "abc\ndef\n", 0,
      { CK_Right, CK_Left, CK_Mark, CK_Down, CK_Mark, CK_Delete, CK_Undo, CK_Undo, CK_Undo,
        CK_Undo, CK_Redo, CK_Redo, CK_Redo, CK_Redo, END },
      "abc\nef\n", 4, 1 },
    { "undo of a scroll", 0, "a\nb\nc\nd\ne\nf\ng\n", 0,
      { CK_ScrollDown, CK_ScrollDown, CH ('x'), CK_Undo, CK_Undo, CK_Redo, END },
      "a\nb\nc\nd\ne\nf\ng\n", 4, 2 },
    { "a fold over a bracket", 0, "f {\n a;\n b;\n}\nx\n", 0,
      { CK_FoldToggle, CK_Down, CK_Up, CK_End, CK_Right, CK_Left, CK_Left, END },
      "f {\n a;\n b;\n}\nx\n", -1, 0 },
    { "a fold left from below", 0, "f {\n a;\n b;\n}\nx\n", 0,
      { CK_FoldToggle, CK_Down, CK_Left, CK_Right, CK_Right, END },
      "f {\n a;\n b;\n}\nx\n", -1, -1 },
    { "a fold past the end", O_BEYOND, "f {\n a;\n}\nx\n", 0,
      { CK_FoldToggle, CK_End, CK_Right, CK_Right, CK_Right, CK_Right, CK_Left, CK_Left, CK_Left,
        CK_Down, CK_Left, END },
      "f {\n a;\n}\nx\n", -1, -1 },
    { "a fold of a block undone", 0, "a\nb\nc\nd\n", 0,
      { CK_Mark, CK_Down, CK_Down, CK_Mark, CK_FoldToggle, CK_Down, CK_Up, CK_FoldToggle,
        CK_UnfoldAll, END },
      "a\nb\nc\nd\n", -1, 0 },
    { "a filter by the word", 0, "ab\ncd\nab x\n", 0,
      { CK_FilterWord, CK_Down, CK_FilterToggle, CK_FilterToggle, CK_FilterToggle, END },
      "ab\ncd\nab x\n", -1, -1 },
    { "the extended keymap", 0, "a", 0, { CK_ExtendedKeyMap, END }, "a", 0, -1 },
};
// clang-format on

/*** file scope functions ************************************************************************/

static void
setup (void)
{
    editor_setup ("files");
    editor_start ();
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    editor_teardown ();
}

/* --------------------------------------------------------------------------------------------- */

/* the options of @options set; FALSE back for those not named */
static void
options_set (int options)
{
    edit_options.persistent_selections = (options & O_NOPERSIST) == 0;
    edit_options.cursor_beyond_eol = (options & O_BEYOND) != 0;
    edit_options.backspace_through_tabs = (options & O_BTABS) != 0;
    edit_options.fake_half_tabs = (options & O_NOHALF) == 0;
    edit_options.auto_para_formatting = (options & O_PARA) != 0;
    edit_options.typewriter_wrap = (options & O_TYPEWRAP) != 0;
    edit_options.return_does_auto_indent = (options & O_NOINDENT) == 0;
    edit_options.word_wrap_line_length = (options & (O_PARA | O_TYPEWRAP)) != 0 ? 5 : 72;
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

START_PARAMETRIZED_TEST (test_commands, cmd_ds)
{
    WEdit *e;
    GString *got;
    off_t i;
    int k;

    put ("t.txt", data->text);
    {
        char *path = g_build_filename (top, "t.txt", (char *) NULL);
        edit_arg_t *arg = edit_arg_new (path, 0);

        ck_assert (edit_load_file_from_filename (dlg, arg));
        edit_arg_free (arg);
        g_free (path);
    }
    e = edit_find_editor (dlg);
    options_set (data->options);
    e->overwrite = (data->options & O_OVERWRITE) != 0 ? 1 : 0;
    edit_cursor_move (e, data->start - e->buffer.curs1);
    // the column of the cursor, as a key that moved it leaves it
    edit_update_curs_col (e);
    e->prev_col = e->curs_col;

    for (k = 0; data->cmds[k] != END; k++)
    {
        if ((data->cmds[k] & 0x40000000L) != 0)
            edit_execute_key_command (e, CK_InsertChar, (int) (data->cmds[k] & 0xff));
        else
            edit_execute_key_command (e, data->cmds[k], -1);
        widget_draw (WIDGET (dlg));
    }

    got = g_string_new ("");
    for (i = 0; i < e->buffer.size; i++)
        g_string_append_c (got, (char) edit_buffer_get_byte (&e->buffer, i));
    {
        char *shown_text = g_strescape (got->str, NULL);

        if (data->expected == NULL)
            fprintf (stderr, "%s: [%s] cursor %ld line %ld\n", data->name, shown_text,
                     (long) e->buffer.curs1, (long) e->buffer.curs_line);
        else
            ck_assert_msg (strcmp (got->str, data->expected) == 0, "%s: [%s]", data->name,
                           shown_text);
        g_free (shown_text);
    }
    if (data->cursor >= 0)
        ck_assert_msg (e->buffer.curs1 == data->cursor, "%s: cursor %ld", data->name,
                       (long) e->buffer.curs1);
    if (data->line >= 0)
        ck_assert_msg (e->buffer.curs_line == data->line, "%s: line %ld", data->name,
                       (long) e->buffer.curs_line);
    g_string_free (got, TRUE);
}
END_PARAMETRIZED_TEST

/* --------------------------------------------------------------------------------------------- */

/* the text of the window in front written with the line breaks @lb */
static char *
written (LineBreaks lb)
{
    WEdit *e = edit_find_editor (dlg);
    FILE *f = tmpfile ();
    char buf[64];
    size_t n;

    ck_assert_ptr_nonnull (f);
    e->lb = lb;
    ck_assert_int_eq (edit_write_stream (e, f), e->buffer.size);
    rewind (f);
    n = fread (buf, 1, sizeof (buf) - 1, f);
    buf[n] = '\0';
    fclose (f);
    e->lb = LB_ASIS;
    return g_strdup (buf);
}

/* --------------------------------------------------------------------------------------------- */

/* a text of every kind of line break written as Unix and as Mac */
START_TEST (test_line_breaks)
{
    char *got;

    type ("a");
    edit_insert (edit_find_editor (dlg), '\r');
    edit_insert (edit_find_editor (dlg), '\n');
    type ("b");
    edit_insert (edit_find_editor (dlg), '\r');
    edit_insert (edit_find_editor (dlg), '\r');
    type ("c\n\nd");
    edit_insert (edit_find_editor (dlg), '\r');

    got = written (LB_UNIX);
    ck_assert_str_eq (got, "a\nb\n\nc\n\nd\n");
    g_free (got);
    got = written (LB_MAC);
    ck_assert_str_eq (got, "a\rb\r\rc\r\rd\r");
    g_free (got);
    got = written (LB_WIN);
    ck_assert_str_eq (got, "a\r\nb\r\n\r\nc\r\n\r\nd\r\n");
    g_free (got);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a compressed file inserted through its filter, and a plain one; the cursor after it, or before,
   the length of it either way; a block of it when blocks do not persist */
START_TEST (test_insert_packed)
{
    WEdit *e = edit_find_editor (dlg);
    char *path = g_build_filename (top, "in.txt", (char *) NULL);
    char *packed = g_strconcat (path, ".gz", (char *) NULL);
    char *cmd = g_strdup_printf ("gzip -k %s", path);

    put ("in.txt", "packed\n");
    ck_assert_int_eq (system (cmd), 0);
    ck_assert_int_eq (edit_insert_file (e, packed), 7);
    ck_assert_int_eq (e->buffer.curs1, 0);
    // the cursor after it: the length all the same
    edit_options.cursor_after_inserted_block = TRUE;
    ck_assert_int_eq (edit_insert_file (e, packed), 7);
    ck_assert_int_eq (e->buffer.curs1, 7);
    ck_assert_int_eq (edit_insert_file (e, path), 7);
    ck_assert_int_eq (e->buffer.curs1, 14);
    edit_options.cursor_after_inserted_block = FALSE;
    edit_options.persistent_selections = FALSE;
    e->column_highlight = 1;
    ck_assert_int_eq (edit_insert_file (e, path), 7);
    ck_assert_int_eq (e->column_highlight, 0);
    ck_assert (e->mark1 != e->mark2);
    edit_options.persistent_selections = TRUE;
    ck_assert_int_eq (e->buffer.size, 28);

    // what gzip cannot unpack
    put ("bad.gz", "not packed");
    g_free (packed);
    packed = g_build_filename (top, "bad.gz", (char *) NULL);
    answer ("Error reading from pipe", T_ENTER);
    ck_assert_int_eq (edit_insert_file (e, packed), -1);
    ck_assert (answered ());
    g_free (cmd);
    g_free (packed);
    g_free (path);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Undo when the log of the changes was lost; the history of the clipboard, not there */
START_TEST (test_messages)
{
    WEdit *e = edit_find_editor (dlg);

    type ("x");
    e->undo_stack_pointer = e->undo_stack_bottom;
    answer ("change log was overwritten", T_ENTER);
    edit_execute_key_command (e, CK_Undo, -1);
    ck_assert (answered ());
    answer ("not implemented", T_ENTER);
    edit_execute_key_command (e, CK_History, -1);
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

    mctest_add_parameterized_test (tc_core, test_commands, cmd_ds);
    tcase_add_test (tc_core, test_line_breaks);
    tcase_add_test (tc_core, test_insert_packed);
    tcase_add_test (tc_core, test_messages);

    return mctest_run_all (tc_core);
}

/* --------------------------------------------------------------------------------------------- */
