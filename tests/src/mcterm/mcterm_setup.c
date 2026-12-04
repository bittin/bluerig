/*
   src/mcterm - the startup files and the arguments the terminal starts a shell with, and what
   the shell then does with them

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

#define TEST_SUITE_NAME "/src/mcterm"

#include "tests/mctest.h"

#include <string.h>
#include <sys/stat.h>
#include <utime.h>

#include <glib/gstdio.h>

#include "lib/fileloc.h"
#include "lib/mcconfig.h"  // mc_config_get_data_path()
#include "lib/shell.h"

#include "src/mcterm/mcterm.h"
#include "src/mcterm/mcterm_proto.h"
#include "src/mcterm/mcterm_setup.h"

/* --------------------------------------------------------------------------------------------- */

#define TOKEN "tok42"

/* the marks a shell sends with the token of the session */
#define SYNC_MARK   "\033]7;file://__mc_sync__/" MCTERM_OSC7_TOKEN_PREFIX TOKEN
#define DONE_MARK   "\033]133;D;0;" MCTERM_MARK_TOKEN_KEY TOKEN
#define PROMPT_MARK "133;A;" MCTERM_MARK_TOKEN_KEY TOKEN
#define INPUT_MARK  "133;B;" MCTERM_MARK_TOKEN_KEY TOKEN

/* a directory with a space and a Cyrillic letter in its name, and how a mark spells it */
#define ODD_DIR         "d \xd0\xb4"
#define ODD_DIR_ENCODED "d%20%D0%B4"

static char *home = NULL;

/* --------------------------------------------------------------------------------------------- */

/* A home of its own: the data and the configuration of bluerig in it */
static void
setup (void)
{
    char *dir;

    home = g_dir_make_tmp ("mcterm-setup-XXXXXX", NULL);
    ck_assert (home != NULL);
    g_setenv ("HOME", home, TRUE);
    dir = g_build_filename (home, ".local", "share", (char *) NULL);
    g_setenv ("XDG_DATA_HOME", dir, TRUE);
    g_free (dir);
    dir = g_build_filename (home, ".config", (char *) NULL);
    g_setenv ("XDG_CONFIG_HOME", dir, TRUE);
    g_free (dir);
    dir = g_build_filename (home, ".cache", (char *) NULL);
    g_setenv ("XDG_CACHE_HOME", dir, TRUE);
    g_free (dir);
    g_unsetenv ("ZDOTDIR");
    g_unsetenv ("MC_ZDOTDIR");
    g_unsetenv ("INPUTRC");
    g_unsetenv ("MC_TERM_TOKEN");
    dir = g_build_filename (home, ODD_DIR, (char *) NULL);
    ck_assert (g_mkdir (dir, 0700) == 0);
    g_free (dir);
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    const char *argv[] = { "rm", "-rf", home, NULL };

    (void) g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL,
                         NULL, NULL);
    g_free (home);
    home = NULL;
}

/* --------------------------------------------------------------------------------------------- */

static char *
read_file (const char *path)
{
    char *text = NULL;

    ck_assert_msg (g_file_get_contents (path, &text, NULL, NULL), "cannot read %s", path);
    return text;
}

/* --------------------------------------------------------------------------------------------- */

/* What @argv prints, run in the home of the test with the token of the session; NULL when the
   shell is not there */
static char *
run (const char *const *argv)
{
    char *program = g_find_program_in_path (argv[0]);
    char **env;
    char *out = NULL, *err = NULL;
    int status = 0;

    if (program == NULL)
        return NULL;
    g_free (program);
    env = g_get_environ ();
    env = g_environ_setenv (env, "MC_TERM_TOKEN", TOKEN, TRUE);
    ck_assert (g_spawn_sync (home, (char **) argv, env, G_SPAWN_SEARCH_PATH, NULL, NULL, &out, &err,
                             &status, NULL));
    ck_assert_msg (g_spawn_check_wait_status (status, NULL), "%s: %s", argv[0], err);
    g_free (err);
    g_strfreev (env);
    return out;
}

/* --------------------------------------------------------------------------------------------- */

#define ck_has(text, part)                                                                         \
    ck_assert_msg (strstr ((text), (part)) != NULL, "no %s in %s", (part), (text))

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* Every placeholder of the token replaced, the rest kept */
START_TEST (test_with_token)
{
    char *s;

    s = mcterm_setup_with_token ("a" MCTERM_TOKEN_PLACEHOLDER "b" MCTERM_TOKEN_PLACEHOLDER, "x");
    ck_assert_str_eq (s, "axbx");
    g_free (s);
    s = mcterm_setup_with_token ("none", "x");
    ck_assert_str_eq (s, "none");
    g_free (s);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* What is typed into a shell: the shells of the family of sh alone, the others are started with
   their integration or have none */
START_TEST (test_shell_setup)
{
    ck_assert_ptr_null (mcterm_shell_setup (SHELL_BASH));
    ck_assert_ptr_null (mcterm_shell_setup (SHELL_ZSH));
    ck_assert_ptr_null (mcterm_shell_setup (SHELL_FISH));
    ck_assert_ptr_null (mcterm_shell_setup (SHELL_KSH));
    ck_assert_ptr_null (mcterm_shell_setup (SHELL_TCSH));
    ck_assert_ptr_null (mcterm_shell_setup (SHELL_NONE));
    ck_assert_ptr_nonnull (mcterm_shell_setup (SHELL_SH));
    ck_assert_ptr_eq (mcterm_shell_setup (SHELL_DASH), mcterm_shell_setup (SHELL_SH));
    ck_assert_ptr_eq (mcterm_shell_setup (SHELL_ASH_BUSYBOX), mcterm_shell_setup (SHELL_SH));
    ck_has (mcterm_shell_setup (SHELL_SH), MCTERM_TOKEN_PLACEHOLDER);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* No token, or a shell without startup files of the terminal: nothing to start it with */
START_TEST (test_rc_none)
{
    const char *argv[4];

    ck_assert_ptr_null (mcterm_shell_rc_new (SHELL_BASH, NULL));
    ck_assert_ptr_null (mcterm_shell_rc_new (SHELL_SH, TOKEN));
    ck_assert_ptr_null (mcterm_shell_rc_new (SHELL_KSH, TOKEN));
    ck_assert_uint_eq (mcterm_shell_rc_args (NULL, argv, G_N_ELEMENTS (argv)), 0);
    mcterm_shell_rc_child_env (NULL);
    mcterm_shell_rc_free (NULL);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* bash: --rcfile, a file in the data directory that reads ~/.bashrc first; the token in the
   environment of the child */
START_TEST (test_rc_bash)
{
    mcterm_shell_rc_t *rc = mcterm_shell_rc_new (SHELL_BASH, TOKEN);
    char *path = g_build_filename (mc_config_get_data_path (), MC_BASHRC_TERM_FILE, (char *) NULL);
    const char *argv[4];
    char *text;

    ck_assert_ptr_nonnull (rc);
    ck_assert_uint_eq (mcterm_shell_rc_args (rc, argv, G_N_ELEMENTS (argv)), 2);
    ck_assert_str_eq (argv[0], "--rcfile");
    ck_assert_str_eq (argv[1], path);
    // as much as there is room for
    ck_assert_uint_eq (mcterm_shell_rc_args (rc, argv, 1), 1);
    text = read_file (path);
    ck_has (text, ". \"$HOME/.bashrc\"");
    ck_has (text, "PROMPT_COMMAND");
    g_free (text);
    mcterm_shell_rc_child_env (rc);
    ck_assert_str_eq (g_getenv ("MC_TERM_TOKEN"), TOKEN);
    ck_assert_ptr_null (g_getenv ("INPUTRC"));
    mcterm_shell_rc_free (rc);
    g_free (path);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A startup file the same word for word is not written again: a shell that reads it keeps it */
START_TEST (test_rc_not_rewritten)
{
    char *path = g_build_filename (mc_config_get_data_path (), MC_BASHRC_TERM_FILE, (char *) NULL);
    struct utimbuf old = { 1000000000, 1000000000 };
    struct stat st;

    mcterm_shell_rc_free (mcterm_shell_rc_new (SHELL_BASH, TOKEN));
    ck_assert (utime (path, &old) == 0);
    mcterm_shell_rc_free (mcterm_shell_rc_new (SHELL_BASH, "another"));
    ck_assert (stat (path, &st) == 0);
    ck_assert_int_eq (st.st_mtime, old.modtime);
    // one changed is
    ck_assert (g_file_set_contents (path, "changed\n", -1, NULL));
    ck_assert (utime (path, &old) == 0);
    mcterm_shell_rc_free (mcterm_shell_rc_new (SHELL_BASH, TOKEN));
    ck_assert (stat (path, &st) == 0);
    ck_assert_int_ne (st.st_mtime, old.modtime);
    g_free (path);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* zsh: a directory of startup files on ZDOTDIR, each reading the user's own; the ZDOTDIR the
   user had passed on */
START_TEST (test_rc_zsh)
{
    char *dir = g_build_filename (mc_config_get_data_path (), MC_ZDOTDIR_SUBDIR, (char *) NULL);
    char *path, *text;
    mcterm_shell_rc_t *rc;
    const char *argv[2];

    g_setenv ("ZDOTDIR", "/the/users", TRUE);
    rc = mcterm_shell_rc_new (SHELL_ZSH, TOKEN);
    ck_assert_ptr_nonnull (rc);
    ck_assert_uint_eq (mcterm_shell_rc_args (rc, argv, G_N_ELEMENTS (argv)), 0);
    path = g_build_filename (dir, ".zshenv", (char *) NULL);
    text = read_file (path);
    ck_has (text, "\"${ZDOTDIR:-$HOME}/.zshenv\"");
    g_free (text);
    g_free (path);
    path = g_build_filename (dir, ".zprofile", (char *) NULL);
    text = read_file (path);
    ck_has (text, "\"${ZDOTDIR:-$HOME}/.zprofile\"");
    g_free (text);
    g_free (path);
    path = g_build_filename (dir, ".zshrc", (char *) NULL);
    text = read_file (path);
    ck_has (text, "precmd_functions+=(__mc_precmd)");
    g_free (text);
    g_free (path);
    g_unsetenv ("ZDOTDIR");
    mcterm_shell_rc_child_env (rc);
    ck_assert_str_eq (g_getenv ("ZDOTDIR"), dir);
    ck_assert_str_eq (g_getenv ("MC_ZDOTDIR"), "/the/users");
    ck_assert_str_eq (g_getenv ("MC_TERM_TOKEN"), TOKEN);
    mcterm_shell_rc_free (rc);
    g_free (dir);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* fish: the integration on its command line, with the token in it; nothing in the environment */
START_TEST (test_rc_fish)
{
    mcterm_shell_rc_t *rc = mcterm_shell_rc_new (SHELL_FISH, TOKEN);
    const char *argv[4];

    ck_assert_ptr_nonnull (rc);
    ck_assert_uint_eq (mcterm_shell_rc_args (rc, argv, G_N_ELEMENTS (argv)), 2);
    ck_assert_str_eq (argv[0], "-C");
    ck_has (argv[1], "--on-event fish_prompt");
    ck_has (argv[1], MCTERM_MARK_TOKEN_KEY TOKEN);
    ck_assert (strstr (argv[1], MCTERM_TOKEN_PLACEHOLDER) == NULL);
    mcterm_shell_rc_child_env (rc);
    ck_assert_ptr_null (g_getenv ("MC_TERM_TOKEN"));
    mcterm_shell_rc_free (rc);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* What bash does with its startup file: the mark of the start, then at a prompt the end of the
   command, the directory spelled byte by byte, and the marks put round the prompt */
START_TEST (test_bash_runs)
{
    mcterm_shell_rc_t *rc = mcterm_shell_rc_new (SHELL_BASH, TOKEN);
    char *path = g_build_filename (mc_config_get_data_path (), MC_BASHRC_TERM_FILE, (char *) NULL);
    char *script =
        g_strdup_printf (". '%s'; cd '" ODD_DIR "'; __mc_pc; printf '%%s' \"$PS1\"", path);
    const char *argv[] = { "bash", "--norc", "--noprofile", "-c", script, NULL };
    char *out = run (argv);

    if (out != NULL)
    {
        ck_has (out, SYNC_MARK);
        ck_has (out, DONE_MARK);
        ck_has (out, ODD_DIR_ENCODED MCTERM_OSC7_TOKEN_PREFIX TOKEN);
        ck_has (out, PROMPT_MARK);
        ck_has (out, INPUT_MARK);
    }
    g_free (out);
    g_free (script);
    g_free (path);
    mcterm_shell_rc_free (rc);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* zsh with its startup files the same */
START_TEST (test_zsh_runs)
{
    mcterm_shell_rc_t *rc = mcterm_shell_rc_new (SHELL_ZSH, TOKEN);
    char *path =
        g_build_filename (mc_config_get_data_path (), MC_ZDOTDIR_SUBDIR, ".zshrc", (char *) NULL);
    char *script =
        g_strdup_printf (". '%s'; cd '" ODD_DIR "'; __mc_precmd; print -rn -- $PROMPT", path);
    const char *argv[] = { "zsh", "-f", "-c", script, NULL };
    char *out = run (argv);

    if (out != NULL)
    {
        ck_has (out, SYNC_MARK);
        ck_has (out, DONE_MARK);
        ck_has (out, ODD_DIR_ENCODED MCTERM_OSC7_TOKEN_PREFIX TOKEN);
        ck_has (out, PROMPT_MARK);
        ck_has (out, INPUT_MARK);
    }
    g_free (out);
    g_free (script);
    g_free (path);
    mcterm_shell_rc_free (rc);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* fish with the integration of its command line: the prompt between its marks, the directory at
   a prompt, the end of a command */
START_TEST (test_fish_runs)
{
    mcterm_shell_rc_t *rc = mcterm_shell_rc_new (SHELL_FISH, TOKEN);
    const char *args[2];
    char *script;
    const char *argv[] = { "fish", "--no-config", "-c", NULL, NULL };
    char *out;

    ck_assert_uint_eq (mcterm_shell_rc_args (rc, args, G_N_ELEMENTS (args)), 2);
    script = g_strdup_printf ("%s; cd '" ODD_DIR "'; fish_prompt; emit fish_prompt; true; "
                              "emit fish_postexec",
                              args[1]);
    argv[3] = script;
    out = run (argv);
    if (out != NULL)
    {
        ck_has (out, SYNC_MARK);
        ck_has (out, PROMPT_MARK);
        ck_has (out, INPUT_MARK);
        ck_has (out, ODD_DIR_ENCODED MCTERM_OSC7_TOKEN_PREFIX TOKEN);
        ck_has (out, DONE_MARK);
    }
    g_free (out);
    g_free (script);
    mcterm_shell_rc_free (rc);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* sh and dash, the integration typed in: the marks laid down by the prompt itself */
START_TEST (test_sh_runs)
{
    // bash too, as the sh of some systems is
    const char *shells[] = { "dash", "sh", "bash" };
    char *setup_line = mcterm_setup_with_token (mcterm_shell_setup (SHELL_SH), TOKEN);
    guint i;

    // typed, it ends with the Enter of the terminal
    ck_assert (g_str_has_suffix (setup_line, "\r"));
    setup_line[strlen (setup_line) - 1] = '\0';
    for (i = 0; i < G_N_ELEMENTS (shells); i++)
    {
        char *script = g_strdup_printf ("%s\ncd '" ODD_DIR "'; __mc_a 0; __mc_b", setup_line);
        const char *argv[] = { shells[i], "-c", script, NULL };
        char *out = run (argv);

        if (out != NULL)
        {
            ck_has (out, SYNC_MARK);
            ck_has (out, DONE_MARK);
            ck_has (out, ODD_DIR_ENCODED MCTERM_OSC7_TOKEN_PREFIX TOKEN);
            ck_has (out, PROMPT_MARK);
            ck_has (out, INPUT_MARK);
        }
        g_free (out);
        g_free (script);
    }
    g_free (setup_line);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);

    // Add new tests here: ***************
    tcase_add_test (tc_core, test_with_token);
    tcase_add_test (tc_core, test_shell_setup);
    tcase_add_test (tc_core, test_rc_none);
    tcase_add_test (tc_core, test_rc_bash);
    tcase_add_test (tc_core, test_rc_not_rewritten);
    tcase_add_test (tc_core, test_rc_zsh);
    tcase_add_test (tc_core, test_rc_fish);
    tcase_add_test (tc_core, test_bash_runs);
    tcase_add_test (tc_core, test_zsh_runs);
    tcase_add_test (tc_core, test_fish_runs);
    tcase_add_test (tc_core, test_sh_runs);
    // ***********************************

    return mctest_run_all (tc_core);
}

/* --------------------------------------------------------------------------------------------- */
