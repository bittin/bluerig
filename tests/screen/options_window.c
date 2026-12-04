/*
   The dialogs of the menu Options of the editor on the screen: the keys, the plugins, the look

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

#define TEST_SUITE_NAME "/screen/options"

#include "tests/mctest.h"

#include "tests/screen/editor.h"

#include "src/setup.h"  // CONFIG_APP_SECTION

static void
setup (void)
{
    editor_setup ("text");
    editor_start ();
}

static void
teardown (void)
{
    editor_teardown ();
}

#define T_F12 "\033[24~"
#define T_F5  "\033[15~"
#define T_F4  "\033OS"
#define T_UP  "\033OA"

/* --------------------------------------------------------------------------------------------- */

/* F9 o and the item of the menu Options with @hotkey; the answers asked for before given, the
   dialog gone at the end */
static void
options (const char *hotkey)
{
    key (KEY_F (9));
    type ("o");
    type (hotkey);
    ck_assert (answered ());
}

/* --------------------------------------------------------------------------------------------- */

/* the file @rel of the settings of the user, or NULL */
static char *
config_file (const char *rel)
{
    char *path = g_build_filename (home, ".config", "bluerig", rel, (char *) NULL);
    char *text = NULL;

    (void) g_file_get_contents (path, &text, NULL, NULL);
    g_free (path);
    return text;
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* Key bindings: Enter on an action and a key bound elsewhere, the question, Yes: the key in place
   of those it had; Save keeps it in the keymap of the user */
START_TEST (test_bindings)
{
    char *keymap;

    // the capture reads the terminal itself: the key typed with the Enter that starts it
    answer ("Key bindings", T_ENTER T_F12);
    answer ("f12 is already bound to Save as", T_ENTER);
    answer ("| *BackSpace      |f12 ", "\033s");
    answer ("Key bindings", "\033c");
    options ("b");
    keymap = config_file ("keymap.ini");
    ck_assert_ptr_nonnull (keymap);
    ck_assert_msg (strstr (keymap, "BackSpace") != NULL && strstr (keymap, "f12") != NULL, "%s",
                   keymap);
    g_free (keymap);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Key bindings: the key bound elsewhere refused, nothing saved */
START_TEST (test_bindings_refused)
{
    answer ("Key bindings", T_ENTER T_F12);
    answer ("f12 is already bound to Save as", "\t" T_ENTER);
    answer ("| BackSpace       |Backspace ", "\033c");
    options ("b");
    ck_assert_ptr_null (config_file ("keymap.ini"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The keys to the row of spell in Manage Plugins and a space on it: the rows are Lua, when built,
   then the editor plugins as they were registered, which differs with the build */
static char *
spell_keys (void)
{
    GString *keys = g_string_new (NULL);
    const GSList *l;

#ifdef ENABLE_LUA_PLUGIN
    g_string_append (keys, T_DOWN);
#endif
    for (l = mc_editor_plugin_list (); l != NULL; l = g_slist_next (l))
    {
        const mc_editor_plugin_t *p = (const mc_editor_plugin_t *) l->data;

        if (p->name == NULL)
            continue;
        if (strcmp (p->name, "spell") == 0)
            break;
        g_string_append (keys, T_DOWN);
    }
    ck_assert_ptr_nonnull (l);
    g_string_append_c (keys, ' ');
    return g_string_free (keys, FALSE);
}

/* --------------------------------------------------------------------------------------------- */

/* Manage plugins: Space turns spell off, and plugins.ini keeps it; Space again on */
START_TEST (test_plugins)
{
    char *prefs;
    char *to_spell = spell_keys ();

    answer ("Manage Plugins", to_spell);
    answer ("| [ ] |editor  |spell ", "\033c");
    options ("p");
    prefs = config_file ("plugins.ini");
    ck_assert_ptr_nonnull (prefs);
    ck_assert_msg (strstr (prefs, "editor/spell") != NULL, "%s", prefs);
    g_free (prefs);

    answer ("| [ ] |editor  |spell ", to_spell);
    answer ("| [x] |editor  |spell ", "\033c");
    options ("p");
    prefs = config_file ("plugins.ini");
    ck_assert_msg (prefs == NULL || strstr (prefs, "editor/spell") == NULL, "%s", prefs);
    g_free (prefs);
    g_free (to_spell);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Manage plugins: F4 on a plugin without settings says so */
START_TEST (test_plugins_no_settings)
{
    answer ("Manage Plugins", T_DOWN T_F4);
    answer ("This plugin has no settings.", T_ENTER);
    answer ("Manage Plugins", "\033c");
    options ("p");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Learn keys: the keys of the terminal shown; Close */
START_TEST (test_learn)
{
    answer ("[F5   ] \\e[15~", "\033c");
    options ("k");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Key sniffer: Capture key, F5 pressed: its action */
START_TEST (test_sniffer)
{
    answer ("Key sniffer", "\t" T_ENTER T_F5);
    // Capture key and Close both have the hotkey c: F10 closes
    answer ("Action:   editor/Copy", T_F10);
    options ("n");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Appearance: another skin chosen and OK: the ini of the user keeps it */
START_TEST (test_appearance)
{
    char *skin;

    answer ("Appearance", T_ENTER);
    answer ("< Default >", T_DOWN T_DOWN T_DOWN T_ENTER);
    answer ("[ dark ", "\t\t" T_ENTER);
    options ("a");
    skin = mc_config_get_string (mc_global.main_config, CONFIG_APP_SECTION, "skin", "");
    ck_assert_str_eq (skin, "dark");
    g_free (skin);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Appearance: Cancel keeps the skin there was */
START_TEST (test_appearance_cancel)
{
    answer ("Appearance", T_ENTER);
    answer ("< Default >", T_DOWN T_DOWN T_DOWN T_ENTER);
    answer ("[ dark ", "\033c");
    options ("a");
    {
        char *skin = mc_config_get_string (mc_global.main_config, CONFIG_APP_SECTION, "skin", "");

        // read, the skin of bluerig puts its default there
        ck_assert_str_eq (skin, "default");
        g_free (skin);
    }
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_bindings);
    tcase_add_test (tc_core, test_bindings_refused);
    tcase_add_test (tc_core, test_plugins);
    tcase_add_test (tc_core, test_plugins_no_settings);
    tcase_add_test (tc_core, test_learn);
    tcase_add_test (tc_core, test_sniffer);
    tcase_add_test (tc_core, test_appearance);
    tcase_add_test (tc_core, test_appearance_cancel);

    return mctest_run_all (tc_core);
}
