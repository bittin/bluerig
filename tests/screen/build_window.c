/*
   src/plugins/build - the build of a project on the screen of the editor, bluerig -D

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

#define TEST_SUITE_NAME "/screen/build"

#include "tests/mctest.h"

#include "tests/screen/editor.h"

#include "lib/plugin-service.h"

/* the keys of an xterm the tests type into the dialogs */
#define T_TAB "\t"
#define T_F3  "\033OR"
#define T_F4  "\033OS"
#define T_INS "\033[2~"
#define T_DEL "\033[3~"

/* --------------------------------------------------------------------------------------------- */

/* the windows of text, a module of its own in bluerig, built into the test */
const mc_editor_plugin_t *mc_editor_plugin_register (void);

/* --------------------------------------------------------------------------------------------- */

/* A project of C: two sources, a header, a directory */
static void
setup (void)
{
    editor_setup ("proj");
    put ("main.c", "#include \"util.h\"\n\nint\nmain (void)\n{\n    return twice (2);\n}\n");
    put ("util.c", "#include \"util.h\"\n\nint\ntwice (int x)\n{\n    return 2 * x;\n}\n");
    put ("util.h", "int twice (int x);\n");
    put ("lib/extra.c", "int extra;\n");
    // a build that fails as gcc does, without a compiler
    put ("Makefile",
         "all:\n"
         "\t@echo 'main.c: In function main:'\n"
         "\t@echo 'main.c:6:12: error: y undeclared'\n"
         "\t@echo 'util.c:4:1: warning: unused x'\n"
         "\t@exit 1\n");
}

/* --------------------------------------------------------------------------------------------- */

/* bluerig -D: the editor with the project of the directory */
static void
setup_open (void)
{
    setup ();
    edit_set_startup_option ("debug", top);
    (void) mc_editor_plugin_add (mc_editor_plugin_register ());
    editor_start ();
}

/* --------------------------------------------------------------------------------------------- */

/* bluerig -D on a project of meson, no directory of it set up */
static void
setup_meson (void)
{
    char *makefile;

    setup ();
    makefile = g_build_filename (top, "Makefile", (char *) NULL);
    ck_assert (unlink (makefile) == 0);
    g_free (makefile);
    put ("meson.build", "project('t', 'c')\nexecutable('prog', 'main.c', 'util.c')\n");
    edit_set_startup_option ("debug", top);
    (void) mc_editor_plugin_add (mc_editor_plugin_register ());
    editor_start ();
}

/* --------------------------------------------------------------------------------------------- */

/* bluerig -D on a project of meson set up in build/, before bluerig starts */
static void
setup_built (void)
{
    char *makefile, *command;

    setup ();
    makefile = g_build_filename (top, "Makefile", (char *) NULL);
    ck_assert (unlink (makefile) == 0);
    g_free (makefile);
    put ("meson.build", "project('t', 'c')\nexecutable('prog', 'main.c', 'util.c')\n");
    // what meson says, shown when the setup fails
    command = g_strdup_printf ("cd '%s' && meson setup build > ../meson.log 2>&1 || "
                               "{ cat ../meson.log >&2; false; }",
                               top);
    ck_assert_int_eq (system (command), 0);
    g_free (command);
    edit_set_startup_option ("debug", top);
    (void) mc_editor_plugin_add (mc_editor_plugin_register ());
    editor_start ();
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    editor_teardown ();
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* Alt-B builds: the list of the errors and the warnings, at the bottom */
START_TEST (test_build_fails)
{
    key (ALT ('B'));
    ck_wait_for ("The build failed. Errors: 1, warnings: 1.");
    ck_shown ("[Build: ., make, not set up]");
    ck_shown ("Error main.c 6: y undeclared");
    ck_shown ("Warning util.c 4: unused x");
    ck_shown ("The output of the compiler:");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A build that goes through says so */
START_TEST (test_build_ok)
{
    put ("Makefile", "all:\n\t@echo compiled\n");
    key (ALT ('B'));
    ck_wait_for ("Built. Warnings: 0.");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Alt-J to the next error, to the line in its file, the mark of the error beside it; Alt-K
   back */
START_TEST (test_next_error)
{
    put ("Makefile",
         "all:\n"
         "\t@echo 'main.c:6:12: error: y undeclared'\n"
         "\t@echo 'util.c:4:1: warning: unused x'\n"
         "\t@echo 'util.c:6:5: error: z undeclared'\n"
         "\t@exit 1\n");
    key (ALT ('B'));
    ck_wait_for ("The build failed. Errors: 2, warnings: 1.");
    key (ALT ('J'));
    ck_shown ("[main.c]");
    ck_shown ("6/8");
    ck_shown ("\xc3\x97     6      return twice (2);");
    key (ALT ('J'));
    ck_shown ("[util.c]");
    ck_shown ("6/8");
    key (ALT ('K'));
    ck_shown ("[main.c]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* No error: Alt-J goes to the warnings */
START_TEST (test_next_warning)
{
    put ("Makefile", "all:\n\t@echo 'util.c:4:1: warning: unused x'\n");
    key (ALT ('B'));
    ck_wait_for ("Built. Warnings: 1.");
    key (ALT ('J'));
    ck_shown ("[util.c]");
    ck_shown ("4/8");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The command of .bluerig/project.ini is the one run */
START_TEST (test_project_command)
{
    put (".bluerig/project.ini", "[project]\nlanguage=c\ncommand=echo 'from the project'\n");
    key (ALT ('B'));
    ck_wait_for ("Built.");
    ck_shown ("from the project");
}
END_TEST

/* A command that closes its output before it ends: the end of the build still told, at once,
   with no key pressed */
START_TEST (test_output_closed_first)
{
    put (".bluerig/project.ini",
         "[project]\nlanguage=c\ncommand=echo closing; exec >&- 2>&-; sleep 1; exit 3\n");
    key (ALT ('B'));
    ck_wait_for ("The build failed.");
    ck_shown ("closing");
}
END_TEST

/* A project of meson with no profile of the build: the command asked for, the one given run */
START_TEST (test_meson_asks)
{
    screen_type ("echo asked" T_ENTER);
    key (ALT ('B'));
    ck_wait_for ("Built.");
    ck_shown ("asked");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the method @method of the service build with @args, a{sv}; NULL and the message of the error
   kept */
static char *call_error = NULL;

static GVariant *
call (const char *method, GVariant *args)
{
    GError *error = NULL;
    GVariant *reply = mc_service_call ("build", method, args, &error);

    g_clear_pointer (&call_error, g_free);
    if (reply == NULL)
    {
        call_error = g_strdup (error != NULL ? error->message : "");
        g_clear_error (&error);
    }
    return reply;
}

/* --------------------------------------------------------------------------------------------- */

/* a{sv} of the root of the project and the pairs that follow, NULL at the end */
static GVariant *
args_of (const char *key, ...)
{
    GVariantDict d;
    va_list ap;

    g_variant_dict_init (&d, NULL);
    g_variant_dict_insert (&d, "root", "s", top);
    va_start (ap, key);
    for (; key != NULL; key = va_arg (ap, const char *))
        g_variant_dict_insert (&d, key, "s", va_arg (ap, const char *));
    va_end (ap);
    return g_variant_dict_end (&d);
}

/* --------------------------------------------------------------------------------------------- */

/* the string @key of @reply, "" when it has none; @reply unreferenced */
static char *
take_string (GVariant *reply, const char *key)
{
    const char *value = NULL;
    char *copy;

    ck_assert_msg (reply != NULL, "%s", call_error);
    if (!g_variant_lookup (reply, key, "&s", &value))
        value = "";
    copy = g_strdup (value);
    g_variant_unref (reply);
    return copy;
}

/* --------------------------------------------------------------------------------------------- */

/* the boolean @key of @reply, FALSE when it has none; @reply unreferenced */
static gboolean
take_bool (GVariant *reply, const char *key)
{
    gboolean value = FALSE;

    ck_assert_msg (reply != NULL, "%s", call_error);
    (void) g_variant_lookup (reply, key, "b", &value);
    g_variant_unref (reply);
    return value;
}

/* --------------------------------------------------------------------------------------------- */

#define ck_string(reply, key, expected)                                                            \
    do                                                                                             \
    {                                                                                              \
        char *v_ = take_string ((reply), (key));                                                   \
                                                                                                   \
        ck_assert_str_eq (v_, (expected));                                                         \
        g_free (v_);                                                                               \
    }                                                                                              \
    while (0)

/* --------------------------------------------------------------------------------------------- */

/* the path @rel in the project */
static char *
in_top (const char *rel)
{
    return g_build_filename (top, rel, (char *) NULL);
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
build_done (void)
{
    return !take_bool (call ("running", NULL), "running");
}

/* --------------------------------------------------------------------------------------------- */

/* whether @path is an ELF file */
static gboolean
elf_file (const char *path)
{
    char head[4] = { 0 };
    FILE *f = fopen (path, "rb");

    if (f == NULL)
        return FALSE;
    if (fread (head, 1, sizeof (head), f) != sizeof (head))
        head[0] = '\0';
    fclose (f);
    return memcmp (head, "\177ELF", 4) == 0;
}

/* --------------------------------------------------------------------------------------------- */

/* The service of the build: the profile there is, a profile of coverage made, what is wrong
   said */
START_TEST (test_service_profiles)
{
    char *dir = in_top ("build"), *cov = in_top ("build-cov");
    GVariant *reply;
    const char **names;

    ck_string (call ("info", args_of (NULL)), "system", "meson");
    ck_string (call ("info", args_of (NULL)), "dir", dir);
    ck_string (call ("info", args_of (NULL)), "buildtype", "debug");
    ck_string (call ("info", args_of (NULL)), "profile", "Default");
    ck_assert (!take_bool (call ("info", args_of (NULL)), "coverage"));
    ck_assert_ptr_null (call ("info", args_of ("profile", "nope", NULL)));
    ck_assert_str_eq (call_error, "build: no profile nope in the project");
    ck_assert (!take_bool (call ("running", NULL), "running"));

    // a profile of coverage next to the other one, its tests after its build
    {
        // the dictionary copies the pairs, it does not take them
        GVariant *args =
            g_variant_ref_sink (args_of ("profile", "cov", "setup", "-Db_coverage=true", NULL));
        GVariantDict d;

        g_variant_dict_init (&d, args);
        g_variant_unref (args);
        g_variant_dict_insert (&d, "coverage", "b", TRUE);
        g_variant_dict_insert (&d, "tests", "b", TRUE);
        reply = call ("create", g_variant_dict_end (&d));
    }
    ck_string (reply, "dir", cov);
    reply = call ("profiles", args_of (NULL));
    ck_assert_ptr_nonnull (reply);
    ck_assert (g_variant_lookup (reply, "names", "^a&s", &names));
    ck_assert_int_eq (g_strv_length ((char **) names), 2);
    ck_assert_str_eq (names[0], "Default");
    ck_assert_str_eq (names[1], "cov");
    g_free (names);
    ck_string (reply, "coverage", "cov");
    ck_string (call ("coverage", args_of (NULL)), "dir", cov);
    ck_assert (take_bool (call ("coverage", args_of (NULL)), "tests"));
    ck_string (call ("info", args_of ("profile", "cov", NULL)), "dir", cov);

    // the name taken, a profile to make it from that is not there, a directory of another
    reply = call ("create", args_of ("profile", "cov", NULL));
    ck_assert (take_bool (g_variant_ref (reply), "taken"));
    ck_assert (!take_bool (reply, "ok"));
    ck_assert_ptr_null (call ("create", args_of ("profile", "x", "from", "nope", NULL)));
    ck_assert_str_eq (call_error, "build: no profile nope in the project");
    ck_string (call ("create", args_of ("profile", "y", "dir", cov, NULL)), "error",
               "Another profile builds in that directory.");

    ck_assert_ptr_null (call ("nope", NULL));
    ck_assert_str_eq (call_error, "build: no method nope, or not its arguments");
    g_free (cov);
    g_free (dir);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* run: the build, its end, the program it made, quiet; configure: other options for the
   directory */
START_TEST (test_service_run)
{
    char *prog = in_top ("build/prog");
    GVariant *reply;
    GVariantDict d;
    const char **programs;

    reply = call ("run", args_of (NULL));
    ck_assert (take_bool (g_variant_ref (reply), "started"));
    ck_string (reply, "profile", "Default");
    // quiet: the window of the output is not shown
    ck_assert (pump (build_done, 30));
    ck_assert (!shown ("Built."));
    ck_assert (g_file_test (prog, G_FILE_TEST_IS_EXECUTABLE));
    // the programs are the ELF files of the build directory: none on macOS
    if (elf_file (prog))
    {
        reply = call ("info", args_of (NULL));
        ck_assert_ptr_nonnull (reply);
        ck_assert (g_variant_lookup (reply, "programs", "^a&s", &programs));
        ck_assert_int_eq (g_strv_length ((char **) programs), 1);
        ck_assert_str_eq (programs[0], prog);
        g_free (programs);
        g_variant_unref (reply);

        g_variant_dict_init (&d, NULL);
        g_variant_dict_insert (&d, "path", "s", prog);
        reply = call ("elf", g_variant_dict_end (&d));
        ck_assert (take_bool (g_variant_ref (reply), "executable"));
        ck_assert (take_bool (reply, "debug_info"));
    }

    ck_assert (
        take_bool (call ("configure", args_of ("setup", "-Dbuildtype=release", NULL)), "started"));
    ck_assert (pump (build_done, 30));
    ck_string (call ("info", args_of (NULL)), "buildtype", "release");
    g_free (prog);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* An item of the menu Project by its hotkey */
static void
project_menu (const char *hotkey)
{
    key (KEY_F (9));
    type ("p");
    type (hotkey);
}

/* --------------------------------------------------------------------------------------------- */

/* Build profiles: Space makes the profile of the cursor the active one, Del deletes it, Enter
   makes the one of the cursor active and closes the window */
START_TEST (test_profiles_dialog)
{
    const char **names;
    GVariant *reply;

    ck_assert (take_bool (call ("create", args_of ("profile", "rel", NULL)), "ok"));
    answer (" *|Default |build ", T_DOWN " ");
    answer (" *|rel ", T_DEL);
    answer ("Delete the profile?", "d");
    answer (" *|Default ", T_ENTER);
    project_menu ("s");
    ck_assert (answered ());
    reply = call ("profiles", args_of (NULL));
    ck_assert_ptr_nonnull (reply);
    ck_assert (g_variant_lookup (reply, "names", "^a&s", &names));
    ck_assert_int_eq (g_strv_length ((char **) names), 1);
    g_free (names);
    ck_string (reply, "active", "Default");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Ins: a new profile named, its window: buildtype release chosen by F4, F2 sets its directory up
   so */
START_TEST (test_profile_new)
{
    answer ("Build profiles", T_INS);
    answer ("Name of the new profile", "fast" T_ENTER);
    // the options are read in the background: the table has rows then
    answer ("|buildtype ", T_TAB T_TAB T_TAB T_TAB T_TAB T_DOWN T_DOWN T_DOWN T_DOWN T_F4);
    answer ("minsize", T_DOWN T_DOWN T_ENTER);
    answer ("|buildtype  ", T_F2);
    // set up, the options read again from the directory: the window closes saved
    answer ("): applied", T_F10);
    answer ("  |fast ", T_F10);
    project_menu ("s");
    ck_assert (answered ());
    ck_string (call ("info", args_of ("profile", "fast", NULL)), "buildtype", "release");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The action @label of the plugin @plugin, as its entry of a menu runs it */
static void
plugin_action (const char *plugin, const char *label)
{
    const GSList *l;
    long index = 0;

    for (l = mc_editor_plugin_list (); l != NULL; l = g_slist_next (l), index++)
    {
        const mc_editor_plugin_t *p = (const mc_editor_plugin_t *) l->data;
        int a;

        if (p->name == NULL || strcmp (p->name, plugin) != 0)
            continue;
        for (a = 0; a < p->action_count; a++)
            if (strcmp (p->actions[a].label, label) == 0)
            {
                (void) send_message (
                    dlg, NULL, MSG_ACTION,
                    MC_EDITOR_PLUGIN_ACTION_BASE + index * MC_EDITOR_PLUGIN_ACTIONS_MAX + a, NULL);
                idle ();
                return;
            }
    }
    ck_abort_msg ("no action %s of %s", label, plugin);
}

/* --------------------------------------------------------------------------------------------- */

/* Configure: the window of the active profile, its table first. F4 changes an option, Del takes
   the change back, F3 shows the options off their default; closed changed, it asks, and Discard
   keeps none */
START_TEST (test_configure)
{
    answer ("|buildtype ", T_DOWN T_DOWN T_DOWN T_DOWN T_F4);
    answer ("minsize", T_DOWN T_ENTER);
    answer ("|debugoptimized ", T_DEL T_F4);
    answer ("minsize", T_DOWN T_DOWN T_ENTER);
    answer ("|release ", T_F3);
    answer ("Options off their default", T_F10);
    answer ("The profile is changed, not saved.", "d");
    plugin_action ("build", "Configure");
    ck_assert (answered ());
    ck_string (call ("info", args_of (NULL)), "buildtype", "debug");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Language defaults, asked first: no preset for the empty window in front; the preset of C for
   a source of C, copied into .bluerig/project.ini */
START_TEST (test_defaults)
{
    char *project = g_build_filename (top, ".bluerig", "project.ini", (char *) NULL);
    char *text;

    answer ("Make .bluerig/project.ini", "n");
    plugin_action ("build", "Language defaults");
    ck_assert (answered ());
    answer ("Make .bluerig/project.ini", "y");
    answer ("No preset of presets.ini fits", T_ENTER);
    plugin_action ("build", "Language defaults");
    ck_assert (answered ());
    ck_assert (!g_file_test (project, G_FILE_TEST_EXISTS));

    // the window in front has the keys after the dialogs: Alt-T to the tree
    key (ALT ('T'));
    tree_down_to ("main.c");
    key ('\n');
    ck_shown ("[main.c]");
    answer ("Make .bluerig/project.ini", "y");
    answer ("has the preset of the language again.", T_ENTER);
    plugin_action ("build", "Language defaults");
    ck_assert (answered ());
    ck_assert (g_file_get_contents (project, &text, NULL, NULL));
    ck_assert_msg (strstr (text, "language") != NULL, "%s", text);
    g_free (text);
    g_free (project);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Build output before any build says how to build */
START_TEST (test_output)
{
    project_menu ("i");
    ck_shown ("No build yet: Ctrl-F9 builds the project.");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* every program named in the path */
static gboolean
have_programs (const char *name, ...)
{
    gboolean all = TRUE;
    va_list ap;

    va_start (ap, name);
    for (; name != NULL && all; name = va_arg (ap, const char *))
    {
        char *found = g_find_program_in_path (name);

        all = found != NULL;
        g_free (found);
    }
    va_end (ap);
    return all;
}

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    Suite *suite;
    SRunner *runner;
    TCase *tc_core, *tc_meson, *tc_built;
    int failed;

    // a Makefile that prints what gcc does
    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup_open, teardown);
    tcase_add_test (tc_core, test_build_fails);
    tcase_add_test (tc_core, test_build_ok);
    tcase_add_test (tc_core, test_next_error);
    tcase_add_test (tc_core, test_next_warning);
    tcase_add_test (tc_core, test_project_command);
    tcase_add_test (tc_core, test_output_closed_first);
    tcase_add_test (tc_core, test_defaults);
    tcase_add_test (tc_core, test_output);

    // a project of meson
    tc_meson = tcase_create ("Meson");
    tcase_add_checked_fixture (tc_meson, setup_meson, teardown);
    tcase_add_test (tc_meson, test_meson_asks);

    // a project of meson set up, where meson and a compiler are
    tc_built = tcase_create ("Built");
    tcase_add_checked_fixture (tc_built, setup_built, teardown);
    if (have_programs ("meson", "ninja", "cc", NULL))
    {
        tcase_add_test (tc_built, test_service_profiles);
        tcase_add_test (tc_built, test_service_run);
        tcase_add_test (tc_built, test_profiles_dialog);
        tcase_add_test (tc_built, test_profile_new);
        tcase_add_test (tc_built, test_configure);
    }

    suite = suite_create (TEST_SUITE_NAME);
    suite_add_tcase (suite, tc_core);
    suite_add_tcase (suite, tc_meson);
    suite_add_tcase (suite, tc_built);
    runner = srunner_create (suite);
    srunner_set_log (runner, "-");
    srunner_run_all (runner, CK_ENV);
    failed = srunner_ntests_failed (runner);
    srunner_free (runner);

    return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* --------------------------------------------------------------------------------------------- */
