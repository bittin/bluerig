/*
   The spelling of the editor on the screen: a word looked up, the suggestions, the language, the
   dictionary of the user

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

#define TEST_SUITE_NAME "/screen/spell"

#include "tests/mctest.h"

#include "tests/screen/editor.h"

/* --------------------------------------------------------------------------------------------- */

static void
setup (void)
{
    edit_arg_t *arg;
    char *path;

    editor_setup ("text");
    put ("note.txt", "helo wrld and more\n");
    put ("../.config/bluerig/spell.keymap", "SpellCheck = alt-z\nSpellCheckSelectLang = alt-l\n");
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
}

/* --------------------------------------------------------------------------------------------- */

/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* Ctrl-P on a word spelled wrong: the suggestions, the first one put in its place */
START_TEST (test_word_replace)
{
    answer ("Misspelled: helo", T_ENTER);
    key (XCTRL ('p'));
    ck_assert (answered ());
    ck_shown ("hello wrld and more");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Another suggestion picked from the list */
START_TEST (test_word_other)
{
    answer ("|helot ", T_DOWN T_ENTER);
    key (XCTRL ('p'));
    ck_assert (answered ());
    ck_shown ("helot wrld and more");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Cancel: the word stays */
START_TEST (test_word_cancel)
{
    answer ("Misspelled: helo", T_F10);
    key (XCTRL ('p'));
    ck_assert (answered ());
    ck_shown ("helo wrld and more");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A word spelled right: nothing to ask */
START_TEST (test_word_right)
{
    key (KEY_END);
    key (KEY_LEFT);
    key (XCTRL ('p'));
    ck_shown ("helo wrld and more");
    ck_assert (!shown ("Check word"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Add word: the word in the dictionary of the user, not asked about again */
START_TEST (test_add_word)
{
    answer ("Misspelled: helo", "a");
    answer ("Word to add to the dictionary", T_ENTER);
    key (XCTRL ('p'));
    ck_assert (answered ());
    ck_shown ("helo wrld and more");
    key (XCTRL ('p'));
    ck_assert (!shown ("Check word"));
    // in the dictionary of the user, in the home of the test
    {
        char *path = g_build_filename (home, ".aspell.en.pws", (char *) NULL);
        char *dict = NULL;

        ck_assert (g_file_get_contents (path, &dict, NULL, NULL));
        ck_assert_msg (strstr (dict, "\nhelo\n") != NULL, "no helo in %s", dict);
        g_free (dict);
        g_free (path);
    }
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The whole text checked: each word spelled wrong asked about in turn, replaced or skipped */
START_TEST (test_whole_text)
{
    answer ("Misspelled: helo", T_ENTER);
    // Skip: what comes first for it depends on the dictionary
    answer ("Misspelled: wrld", "s");
    key (ALT ('z'));
    ck_assert (answered ());
    ck_shown ("hello wrld and more");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The languages of the engine to choose from */
START_TEST (test_language)
{
    answer ("Select language", T_DOWN T_ENTER);
    key (ALT ('l'));
    ck_assert (answered ());
    answer ("Language: en (aspell)", T_F10);
    key (XCTRL ('p'));
    ck_assert (answered ());
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The language NONE: the spelling is off, and the check of the text says so */
START_TEST (test_language_none)
{
    answer ("Select language", T_ENTER);
    answer ("Spell checking is off.", T_ENTER);
    key (ALT ('l'));
    key (ALT ('z'));
    ck_assert (answered ());
    ck_shown ("helo wrld and more");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Options > Plugin info, the answers to it given before: Enter on the row of Spell, its settings */
static void
plugin_info (void)
{
    key (KEY_F (9));
    type ("o");
    type ("u");
}

/* --------------------------------------------------------------------------------------------- */

/* A language typed with no dictionary: what is installed is said */
START_TEST (test_settings_no_dictionary)
{
    answer ("Plugin info", T_DOWN T_DOWN T_ENTER);
    // Tab to the language, "en" rubbed out
    answer ("Spell plugin settings", "\t\177\177zz" T_ENTER);
    answer ("Aspell has no dictionary for \"zz\".", T_ENTER);
    plugin_info ();
    ck_assert (answered ());
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A language picked with Select...: NONE, and OK; the spelling is off then */
START_TEST (test_settings_select)
{
    answer ("Plugin info", T_DOWN T_DOWN T_ENTER);
    answer ("Spell plugin settings", "\t\t" T_ENTER);
    answer ("Select language", T_ENTER);
    // from Select... to OK
    answer ("Language: NONE", "\t" T_ENTER);
    plugin_info ();
    ck_assert (answered ());
    answer ("Spell checking is off.", T_ENTER);
    key (XCTRL ('p'));
    ck_assert (answered ());
}
END_TEST

/* aspell with an English dictionary, as the plugin finds it by default */
static gboolean
have_aspell_en (void)
{
    const char *argv[] = { "aspell", "dump", "dicts", NULL };
    char *out = NULL;
    int status = 0;
    gboolean there;

    there =
        g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL,
                      NULL, NULL, &out, NULL, &status, NULL)
        && g_spawn_check_wait_status (status, NULL) && out != NULL
        && (g_str_has_prefix (out, "en\n") || strstr (out, "\nen\n") != NULL);
    g_free (out);
    return there;
}

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    // the words spelled wrong are those of an English dictionary of aspell
    if (have_aspell_en ())
    {
        tcase_add_test (tc_core, test_word_replace);
        tcase_add_test (tc_core, test_word_other);
        tcase_add_test (tc_core, test_word_cancel);
        tcase_add_test (tc_core, test_word_right);
        tcase_add_test (tc_core, test_add_word);
        tcase_add_test (tc_core, test_whole_text);
        tcase_add_test (tc_core, test_language);
        tcase_add_test (tc_core, test_language_none);
        tcase_add_test (tc_core, test_settings_no_dictionary);
        tcase_add_test (tc_core, test_settings_select);
    }

    return mctest_run_all (tc_core);
}
