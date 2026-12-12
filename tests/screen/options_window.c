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

#include "src/keymap.h"  // editor_map
#include "src/setup.h"   // CONFIG_APP_SECTION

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
#define T_DEL "\033[3~"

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
    answer ("Key bindings", T_DOWN T_ENTER T_F12);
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
    answer ("Key bindings", T_DOWN T_ENTER T_F12);
    answer ("f12 is already bound to Save as", "\t" T_ENTER);
    answer ("| BackSpace       |Backspace ", "\033c");
    options ("b");
    ck_assert_ptr_null (config_file ("keymap.ini"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The keys to the row of @action in the first table of Key bindings, then @keys: the rows are by
   the names of the actions, a row for each key of one */
static char *
binding_keys (const char *action, const char *keys)
{
    GPtrArray *seen = g_ptr_array_new ();
    GString *all = g_string_new (NULL);
    const char *name;
    guint i;
    size_t k;

    for (k = 0; editor_map[k].key != 0; k++)
    {
        name = keybind_lookup_actionname (editor_map[k].command);
        if (name != NULL)
        {
            if (g_ascii_strcasecmp (name, action) < 0)
                g_string_append (all, T_DOWN);
            g_ptr_array_add (seen, (gpointer) name);
        }
    }
    for (i = 0; (name = keymap_section_action ("editor", i)) != NULL; i++)
        if (!g_ptr_array_find_with_equal_func (seen, name, g_str_equal, NULL)
            && g_ascii_strcasecmp (name, action) < 0)
            g_string_append (all, T_DOWN);
    g_ptr_array_free (seen, TRUE);
    g_string_append (all, keys);
    return g_string_free (all, FALSE);
}

/* --------------------------------------------------------------------------------------------- */

/* Key bindings: Ctrl-X, which two actions have by default, given to Cut: both lose it, one of them
   its only key, and Ctrl-X cuts */
START_TEST (test_bindings_taken)
{
    char *keys = binding_keys ("Cut", T_ENTER "\030");
    char *keymap;

    ck_assert_int_eq (keybind_lookup_keymap_command (editor_map, XCTRL ('x')), CK_WordRight);
    answer ("Key bindings", keys);
    answer ("already bound to Extended key prefix, Word right", T_ENTER);
    answer ("*Cut", "\033s");
    answer ("Key bindings", "\033c");
    options ("b");
    g_free (keys);

    keymap = config_file ("keymap.ini");
    ck_assert_ptr_nonnull (keymap);
    ck_assert_msg (strstr (keymap, "ExtendedKeyMap=\n") != NULL, "%s", keymap);
    g_free (keymap);
    ck_assert_int_eq (keybind_lookup_keymap_command (editor_map, XCTRL ('x')), CK_Cut);
    ck_assert_ptr_null (keybind_lookup_keymap_shortcut (editor_map, CK_ExtendedKeyMap));

    type ("taken");
    ck_shown ("taken");
    key (KEY_M_SHIFT | KEY_HOME);
    key (XCTRL ('x'));
    ck_assert (!shown ("taken"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Key bindings: the only key of an action deleted: it does not come back, and the action stays in
   the table */
START_TEST (test_bindings_deleted)
{
    char *keys = binding_keys ("DeleteLine", T_DEL "\033s");

    ck_assert_ptr_nonnull (keybind_lookup_keymap_shortcut (editor_map, CK_DeleteLine));
    answer ("Key bindings", keys);
    answer ("*DeleteLine", "\033c");
    options ("b");
    g_free (keys);
    ck_assert_ptr_null (keybind_lookup_keymap_shortcut (editor_map, CK_DeleteLine));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Key bindings: an action with no key is in the table, and takes one */
START_TEST (test_bindings_unbound)
{
    char *keys = binding_keys ("Date", T_ENTER T_F12);

    answer ("Key bindings", keys);
    answer ("f12 is already bound to Save as", T_ENTER);
    answer ("*Date", "\033s");
    answer ("Key bindings", "\033c");
    options ("b");
    g_free (keys);
    ck_assert_int_eq (keybind_lookup_keymap_command (editor_map, KEY_F (12)), CK_Date);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* "Action =" in the keymap of the user takes the default keys of a command of a plugin away too;
   one not named keeps its own */
START_TEST (test_bindings_plugin_empty)
{
    static const keymap_command_t commands[] = {
        { "TestOptionsGo", "Go", "f5; ctrl-t" },
        { "TestOptionsStop", "Stop", "f6" },
        { NULL, NULL, NULL },
    };
    char *path = g_build_filename (home, ".config", "bluerig", "keymap.ini", (char *) NULL);
    const global_keymap_t *map;

    keymap_register_section ("testoptions", "&Test", commands);
    map = keymap_section_map ("testoptions");
    ck_assert_int_eq (keybind_lookup_keymap_command (map, XCTRL ('t')),
                      keybind_lookup_action ("TestOptionsGo"));

    ck_assert (g_file_set_contents (path, "[testoptions]\nTestOptionsGo=\n", -1, NULL));
    g_free (path);
    keymap_save_old_maps ();
    keymap_free ();
    keymap_load (TRUE);
    keymap_refresh_widgets ();

    map = keymap_section_map ("testoptions");
    ck_assert_int_eq (keybind_lookup_keymap_command (map, KEY_F (5)), CK_IgnoreKey);
    ck_assert_int_eq (keybind_lookup_keymap_command (map, XCTRL ('t')), CK_IgnoreKey);
    ck_assert_int_eq (keybind_lookup_keymap_command (map, KEY_F (6)),
                      keybind_lookup_action ("TestOptionsStop"));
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
    // Close by its hotkey, not that of Capture key
    answer ("Action:   editor/Copy", "l");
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
    tcase_add_test (tc_core, test_bindings_taken);
    tcase_add_test (tc_core, test_bindings_deleted);
    tcase_add_test (tc_core, test_bindings_unbound);
    tcase_add_test (tc_core, test_bindings_plugin_empty);
    tcase_add_test (tc_core, test_plugins);
    tcase_add_test (tc_core, test_plugins_no_settings);
    tcase_add_test (tc_core, test_learn);
    tcase_add_test (tc_core, test_sniffer);
    tcase_add_test (tc_core, test_appearance);
    tcase_add_test (tc_core, test_appearance_cancel);

    return mctest_run_all (tc_core);
}
