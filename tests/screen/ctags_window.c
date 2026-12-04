/*
   The ctags of the editor on the screen: the index of a project, a definition gone to and back,
   the symbols found by name, the references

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

#define TEST_SUITE_NAME "/screen/ctags"

#include "tests/mctest.h"

#include "tests/screen/editor.h"

#include "lib/plugin-service.h"

/* --------------------------------------------------------------------------------------------- */

static gboolean
indexed (void)
{
    char *tags = g_build_filename (top, ".bluerig", "tags", (char *) NULL);
    const gboolean there = g_file_test (tags, G_FILE_TEST_IS_REGULAR);

    g_free (tags);
    return there;
}

static void
setup (void)
{
    editor_setup ("proj");
    put ("main.c", "#include \"util.h\"\n\nint\nmain (void)\n{\n    return twice (2);\n}\n");
    put ("util.c", "#include \"util.h\"\n\nint\ntwice (int x)\n{\n    return 2 * x;\n}\n");
    put ("util.h", "int twice (int x);\n");
    // a name main.c does not have: only the index knows it
    put ("zz.c", "int\nthrice (int x)\n{\n    return 3 * x;\n}\n");
    put ("Makefile", "all:\n\t@true\n");
    // the commands of ctags with no key of their own get them from the keymap of the user
    put ("../.config/bluerig/ctags.keymap", "CtagsMenu = alt-z\n");
    edit_set_startup_option ("debug", top);
    editor_start ();
}

static void
teardown (void)
{
    editor_teardown ();
}

/* main.c opened from the tree, its index built; the cursor on "twice" */
static void
open_main (void)
{
    int i;

    key (ALT ('T'));
    tree_down_to ("main.c");
    key ('\n');
    ck_shown ("[main.c]");
    ck_assert (pump (indexed, 10));
    for (i = 0; i < 5; i++)
        key (KEY_DOWN);
    key (KEY_HOME);
    for (i = 0; i < 12; i++)
        key (KEY_RIGHT);
}

/* Navigate > Go to definition */
static void
go_to_definition (void)
{
    key (KEY_F (9));
    type ("n");
    type ("d");
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* The index of the project built when a file of it is opened; the definition of the name under the
   cursor; Alt-minus back to where it was asked, Alt-plus there again */
START_TEST (test_goto)
{
    open_main ();
    go_to_definition ();
    ck_shown ("[util.c]");
    ck_shown ("4/8");
    key (ALT ('-'));
    ck_shown ("[main.c]");
    ck_shown ("6/8");
    key (ALT ('+'));
    ck_shown ("[util.c]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A name no tag has: said so */
START_TEST (test_not_found)
{
    open_main ();
    key (KEY_HOME);
    key (KEY_RIGHT);
    key (KEY_RIGHT);
    key (KEY_RIGHT);
    key (KEY_RIGHT);
    key (KEY_RIGHT);
    answer ("Symbol 'return' not found in any loaded repository.", T_ENTER);
    go_to_definition ();
    ck_assert (answered ());
    ck_shown ("[main.c]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Alt-H: the places gone through, one gone to again */
START_TEST (test_history)
{
    open_main ();
    go_to_definition ();
    answer ("| main.c:6 ", "\033OA" T_ENTER);
    key (ALT ('h'));
    ck_assert (answered ());
    ck_shown ("[main.c]");
    ck_shown ("6/8");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Ctrl-\: the declarations of the name, always to choose from */
START_TEST (test_find_declaration)
{
    open_main ();
    answer ("Find Declaration", T_ENTER);
    key (XCTRL ('\\'));
    ck_assert (answered ());
    ck_shown ("[util.c]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Alt-Q: a symbol of the project by a part of its name */
START_TEST (test_search_symbol)
{
    open_main ();
    key (KEY_HOME);
    // nothing under the cursor: the name typed
    answer ("Search Symbol", "\177\177\177\177\177tw" T_ENTER);
    key (ALT ('q'));
    ck_assert (answered ());
    ck_shown ("[util.c]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Alt-Y: the symbols of the file in front */
START_TEST (test_symbols_in_file)
{
    open_main ();
    go_to_definition ();
    answer ("Symbols in Current File", T_F10);
    key (ALT ('y'));
    ck_assert (answered ());
    ck_shown ("[util.c]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Alt-G: where the name is used, the first place gone to */
START_TEST (test_references)
{
    open_main ();
    // the files come in the order of the index: the first row is either of them
    answer ("Find References", T_ENTER);
    key (ALT ('g'));
    ck_assert (answered ());
    if (shown ("[util.c]"))
        ck_shown ("4/8");
    else
    {
        ck_shown ("[main.c]");
        ck_shown ("6/8");
    }
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Shift-Tab: a name begun, completed from the index: it is in another file */
START_TEST (test_complete)
{
    open_main ();
    key (KEY_UP);
    key (KEY_END);
    key ('\n');
    type ("thr");
    key (KEY_M_SHIFT | '\t');
    ck_shown ("|thrice ");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the keys of the items of the menu of ctags (Alt-Z here), from the top or the bottom */
#define M_END          "\033OF"
#define M_HOME         "\033OH"
#define T_TAB          "\t"
#define M_UP           "\033OA"
#define M_REINDEX      M_END M_UP T_ENTER
#define M_REPOSITORIES M_END M_UP M_UP T_ENTER
#define M_LOAD_TAGS    M_END M_UP M_UP M_UP T_ENTER
#define M_SEARCH_FILE  M_HOME T_DOWN T_DOWN T_DOWN T_DOWN T_DOWN T_DOWN T_DOWN T_DOWN T_ENTER

/* The menu of ctags, an item of it chosen by @keys */
static void
ctags_menu (const char *keys)
{
    answer ("| Go to declaration", keys);
}

/* --------------------------------------------------------------------------------------------- */

/* Search file: the files whose name starts so, one row each, from the root of the project; the
   first one gone to */
START_TEST (test_search_file)
{
    open_main ();
    ctags_menu (M_SEARCH_FILE);
    answer ("File name or path:", "util" T_ENTER);
    answer ("| util.c ", T_ENTER);
    key (ALT ('z'));
    ck_assert (answered ());
    ck_shown ("[util.c]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The repositories loaded: the index of the project */
START_TEST (test_repositories)
{
    open_main ();
    ctags_menu (M_REPOSITORIES);
    answer ("/proj/.bluerig/tags", T_ENTER);
    key (ALT ('z'));
    ck_assert (answered ());
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The index made again, in the background */
START_TEST (test_reindex)
{
    open_main ();
    ctags_menu (M_REINDEX);
    answer ("/proj in the background.", T_ENTER);
    key (ALT ('z'));
    ck_assert (answered ());
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A tags file of somewhere else loaded: a repository of its own */
START_TEST (test_load_tags)
{
    char *dir = g_build_filename (home, "ext", (char *) NULL);
    char *command, *keys;

    command = g_strdup_printf ("mkdir -p '%s' && cd '%s' && echo 'int far_away;' > ext.c && "
                               "ctags -f tags ext.c",
                               dir, dir);
    ck_assert (system (command) == 0);
    open_main ();
    ctags_menu (M_LOAD_TAGS);
    keys = g_strdup_printf ("%s/tags" T_ENTER, dir);
    answer ("Tags file path:", keys);
    answer ("Loaded 1 symbols from", T_ENTER);
    key (ALT ('z'));
    ck_assert (answered ());
    ctags_menu (M_REPOSITORIES);
    answer ("/ext/tags", T_ENTER);
    key (ALT ('z'));
    ck_assert (answered ());
    g_free (keys);
    g_free (command);
    g_free (dir);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

#define M_MEMBERS                                                                                  \
    M_HOME T_DOWN T_DOWN T_DOWN T_DOWN T_DOWN T_DOWN T_DOWN T_DOWN T_DOWN T_DOWN T_ENTER

/* Class/struct members: the scope asked for, its fields with their types under it; Enter goes to
   the one of the cursor */
START_TEST (test_members)
{
    put ("shape.h", "struct point\n{\n    /* across */\n    int x;\n    // up\n    long y;\n};\n");
    open_main ();
    ctags_menu (M_MEMBERS);
    answer ("Scope name (class, struct", "point" T_ENTER);
    // the row of the scope first, its fields under it
    answer ("|long ", T_DOWN T_DOWN T_ENTER);
    key (ALT ('z'));
    ck_assert (answered ());
    ck_shown ("[shape.h]");
    ck_shown ("6/8");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Configuration: it opens on its first field, two Tabs to the first box; a box checked and OK
   keeps it; the dialog has it checked when it comes again */
START_TEST (test_config)
{
    open_main ();
    ctags_menu (M_END T_ENTER);
    answer ("[ ] Case sensitive filter", T_TAB T_TAB " " T_ENTER);
    key (ALT ('z'));
    ck_assert (answered ());
    ctags_menu (M_END T_ENTER);
    answer ("[x] Case sensitive filter", T_F10);
    key (ALT ('z'));
    ck_assert (answered ());
}
END_TEST

/* the method @method of the service ctags with a{sv} of the root, @key and @value; NULL, the
   message of the error kept */
static char *call_error = NULL;

static GVariant *
call (const char *method, const char *key, const char *value)
{
    GVariantDict d;
    GError *error = NULL;
    GVariant *reply;

    g_variant_dict_init (&d, NULL);
    g_variant_dict_insert (&d, "root", "s", top);
    if (key != NULL)
        g_variant_dict_insert (&d, key, "s", value);
    reply = mc_service_call ("ctags", method, g_variant_dict_end (&d), &error);
    g_clear_pointer (&call_error, g_free);
    if (reply == NULL)
    {
        call_error = g_strdup (error != NULL ? error->message : "");
        g_clear_error (&error);
    }
    return reply;
}

/* --------------------------------------------------------------------------------------------- */

/* the first symbol of the reply: its name, kind, file and line; the reply unreferenced */
static void
ck_first_symbol (GVariant *reply, const char *name, const char *kind, const char *file, int line)
{
    GVariant *symbols;
    const char *n, *k, *f;
    gint32 l;

    ck_assert_msg (reply != NULL, "%s", call_error);
    symbols = g_variant_lookup_value (reply, "symbols", G_VARIANT_TYPE ("a(sssi)"));
    ck_assert_ptr_nonnull (symbols);
    ck_assert_int_ge (g_variant_n_children (symbols), 1);
    g_variant_get_child (symbols, 0, "(&s&s&si)", &n, &k, &f, &l);
    ck_assert_str_eq (n, name);
    ck_assert_str_eq (k, kind);
    ck_assert_msg (g_str_has_suffix (f, file), "%s", f);
    ck_assert_int_eq (l, line);
    g_variant_unref (symbols);
    g_variant_unref (reply);
}

/* --------------------------------------------------------------------------------------------- */

/* The service ctags: the symbols of the index by a part of their name, the outline of a text,
   the options of ctags for the project, the index made again; what is wrong said */
START_TEST (test_service)
{
    GVariantDict d;
    GVariant *reply;
    const char *options;
    const char text[] = "int\nfour (void)\n{\n    return 4;\n}\n";

    open_main ();
    ck_first_symbol (call ("symbols", "query", "twi"), "twice", "func", "/util.c", 4);

    g_variant_dict_init (&d, NULL);
    g_variant_dict_insert (&d, "file", "s", "x.c");
    g_variant_dict_insert_value (
        &d, "text", g_variant_new_fixed_array (G_VARIANT_TYPE_BYTE, text, sizeof (text) - 1, 1));
    ck_first_symbol (mc_service_call ("ctags", "outline", g_variant_dict_end (&d), NULL), "four",
                     "func", "x.c", 2);

    reply = call ("options", NULL, NULL);
    ck_assert_ptr_nonnull (reply);
    ck_assert (g_variant_lookup (reply, "options", "&s", &options));
    ck_assert_str_eq (options, "--sort=yes --fields=+ln");
    g_variant_unref (reply);
    // other options: the index is made again with them
    g_variant_unref (call ("set_options", "options", "--sort=yes --fields=+lnS"));
    reply = call ("options", NULL, NULL);
    ck_assert (g_variant_lookup (reply, "options", "&s", &options));
    ck_assert_str_eq (options, "--sort=yes --fields=+lnS");
    g_variant_unref (reply);

    reply = call ("reindex", NULL, NULL);
    ck_assert_ptr_nonnull (reply);
    g_variant_unref (reply);
    ck_assert_ptr_null (call ("nope", NULL, NULL));
    ck_assert_str_eq (call_error, "ctags: no method nope, or not its arguments");
}
END_TEST

/* The tags file of the project's own, at its root: Reindex runs ctags into it again, at once */
START_TEST (test_reindex_own_tags)
{
    char *command = g_strdup_printf ("cd '%s' && ctags -f tags --fields=+ln *.c *.h", top);

    ck_assert (system (command) == 0);
    g_free (command);
    key (ALT ('T'));
    tree_down_to ("main.c");
    key ('\n');
    ck_shown ("[main.c]");
    ctags_menu (M_REINDEX);
    answer ("Reindexed: ", T_ENTER);
    key (ALT ('z'));
    ck_assert (answered ());
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

static gboolean
fresh_known (void)
{
    GVariant *reply = call ("symbols", "query", "fresh");
    GVariant *symbols = g_variant_lookup_value (reply, "symbols", G_VARIANT_TYPE ("a(sssi)"));
    const gboolean known = symbols != NULL && g_variant_n_children (symbols) > 0;

    if (symbols != NULL)
        g_variant_unref (symbols);
    g_variant_unref (reply);
    return known;
}

/* --------------------------------------------------------------------------------------------- */

/* A file of the project saved: its index made again quietly, the new name in it */
START_TEST (test_saved_reindexed)
{
    open_main ();
    ck_assert (!fresh_known ());
    key (KEY_M_CTRL | KEY_END);
    type ("\nint\nfresh (void)\n{\n    return 1;\n}\n");
    key (KEY_F (2));
    ck_assert (pump (fresh_known, 10));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    // the index is made by a ctags of the machine
    if (ctags_usable ())
    {
        tcase_add_test (tc_core, test_members);
        tcase_add_test (tc_core, test_config);
        tcase_add_test (tc_core, test_service);
        tcase_add_test (tc_core, test_reindex_own_tags);
        tcase_add_test (tc_core, test_saved_reindexed);
        tcase_add_test (tc_core, test_goto);
        tcase_add_test (tc_core, test_not_found);
        tcase_add_test (tc_core, test_history);
        tcase_add_test (tc_core, test_find_declaration);
        tcase_add_test (tc_core, test_search_symbol);
        tcase_add_test (tc_core, test_search_file);
        tcase_add_test (tc_core, test_symbols_in_file);
        tcase_add_test (tc_core, test_references);
        tcase_add_test (tc_core, test_complete);
        tcase_add_test (tc_core, test_repositories);
        tcase_add_test (tc_core, test_reindex);
        tcase_add_test (tc_core, test_load_tags);
    }

    return mctest_run_all (tc_core);
}
