/*
   lib/shell.c: the shell of the user found by $SHELL, the login shell or the shells of /bin, and
   its kind told by its name, the name of the file it links to or the variables of a shell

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

#define TEST_SUITE_NAME "/lib/shell"

#include "tests/mctest.h"

#include <fcntl.h>
#include <pwd.h>
#include <unistd.h>

#include "lib/shell.h"

/*** file scope variables ************************************************************************/

/* the directory of the shells of the test */
static char *dir = NULL;

/* getpwuid () of the test: the login shell, or no user at all */
static gboolean pwd_none = FALSE;
static struct passwd pwd_entry;

/* access () of the test, when set: only this file is there */
static const char *access_only = NULL;

/*** mocks ***************************************************************************************/

struct passwd *
getpwuid (uid_t uid)
{
    (void) uid;
    if (pwd_none)
        return NULL;
    pwd_entry.pw_shell = (char *) "/usr/bin/login-shell";
    return &pwd_entry;
}

/* --------------------------------------------------------------------------------------------- */

int
access (const char *path, int mode)
{
    if (access_only != NULL)
        return strcmp (path, access_only) == 0 ? 0 : -1;
    return faccessat (AT_FDCWD, path, mode, 0);
}

/*** file scope functions ************************************************************************/
/* --------------------------------------------------------------------------------------------- */

static void
setup (void)
{
    static const char *shells[] = {
        "zsh", "tcsh",  "csh",  "fish", "dash", "busybox",
        "ksh", "ksh93", "oksh", "mksh", "lksh", "plain",
    };
    size_t i;

    // the shell the test runs in tells nothing
    g_unsetenv ("BASH_VERSION");
    g_unsetenv ("ZSH_VERSION");
    g_unsetenv ("BB_ASH_VERSION");
    g_unsetenv ("KSH_VERSION");
    dir = g_dir_make_tmp ("bluerig-shell-XXXXXX", NULL);
    ck_assert_ptr_nonnull (dir);
    for (i = 0; i < G_N_ELEMENTS (shells); i++)
    {
        char *path = g_build_filename (dir, shells[i], (char *) NULL);

        ck_assert (g_file_set_contents (path, "", 0, NULL));
        g_free (path);
    }
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    const char *argv[] = { "rm", "-rf", dir, NULL };

    mc_shell_deinit ();
    pwd_none = FALSE;
    access_only = NULL;
    (void) g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL,
                         NULL, NULL);
    g_free (dir);
    dir = NULL;
}

/* --------------------------------------------------------------------------------------------- */

/* the shell of $SHELL @path (in the directory of the test when @in_dir) */
static const mc_shell_t *
shell_of (const char *path, gboolean in_dir)
{
    char *full = in_dir ? g_build_filename (dir, path, (char *) NULL) : g_strdup (path);

    mc_shell_deinit ();
    g_setenv ("SHELL", full, TRUE);
    g_free (full);
    mc_shell_init ();
    ck_assert_ptr_nonnull (mc_global.shell);
    return mc_global.shell;
}

/* --------------------------------------------------------------------------------------------- */

/* a link @name in the directory of the test to the file @target there */
static void
link_to (const char *name, const char *target)
{
    char *path = g_build_filename (dir, name, (char *) NULL);

    ck_assert_int_eq (symlink (target, path), 0);
    g_free (path);
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* the shells that are there: told by their names */
static const struct
{
    const char *file;
    shell_type_t type;
    const char *name;
} by_file[] = {
    { "zsh", SHELL_ZSH, "zsh" },    { "tcsh", SHELL_TCSH, "tcsh" }, { "csh", SHELL_TCSH, "csh" },
    { "fish", SHELL_FISH, "fish" }, { "dash", SHELL_DASH, "dash" }, { "ksh", SHELL_KSH, "ksh" },
    { "ksh93", SHELL_KSH, "ksh" },  { "oksh", SHELL_KSH, "ksh" },   { "mksh", SHELL_MKSH, "mksh" },
    { "lksh", SHELL_MKSH, "mksh" },
};

START_TEST (test_by_file)
{
    const mc_shell_t *sh = shell_of (by_file[_i].file, TRUE);

    ck_assert_int_eq (sh->type, by_file[_i].type);
    ck_assert_str_eq (sh->name, by_file[_i].name);
    ck_assert_ptr_nonnull (sh->real_path);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* links: told by the file they link to; to busybox an ash named by the link */
static const struct
{
    const char *link;
    const char *target;
    shell_type_t type;
} by_link[] = {
    { "lzsh", "zsh", SHELL_ZSH },   { "ltcsh", "tcsh", SHELL_TCSH },
    { "lcsh", "csh", SHELL_TCSH },  { "lfish", "fish", SHELL_FISH },
    { "lash", "dash", SHELL_DASH }, { "bash", "busybox", SHELL_ASH_BUSYBOX },
    { "lk", "ksh93", SHELL_KSH },   { "lm", "lksh", SHELL_MKSH },
};

START_TEST (test_by_link)
{
    const mc_shell_t *sh;
    char *path;

    link_to (by_link[_i].link, by_link[_i].target);
    sh = shell_of (by_link[_i].link, TRUE);
    ck_assert_int_eq (sh->type, by_link[_i].type);
    if (sh->type == SHELL_ASH_BUSYBOX)
    {
        path = g_build_filename (dir, by_link[_i].link, (char *) NULL);
        ck_assert_str_eq (sh->name, path);
        g_free (path);
    }
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* shells that are not there: told by the name in $SHELL alone */
static const struct
{
    const char *path;
    shell_type_t type;
    const char *name;
} by_name[] = {
    { "/no/such/bash", SHELL_BASH, "bash" },      { "/no/such/sh", SHELL_SH, "sh" },
    { "/no/such/ash", SHELL_ASH_BUSYBOX, "ash" }, { "/no/such/ksh", SHELL_KSH, "ksh" },
    { "/no/such/oksh", SHELL_KSH, "ksh" },        { "/no/such/mksh", SHELL_MKSH, "mksh" },
    { "/no/such/lksh", SHELL_MKSH, "mksh" },      { "/no/such/rc", SHELL_NONE, NULL },
};

START_TEST (test_by_name)
{
    const mc_shell_t *sh = shell_of (by_name[_i].path, FALSE);

    ck_assert_ptr_null (sh->real_path);
    ck_assert_str_eq (sh->path, by_name[_i].path);
    ck_assert_int_eq (sh->type, by_name[_i].type);
    if (by_name[_i].name != NULL)
        ck_assert_str_eq (sh->name, by_name[_i].name);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* what a shell tells of itself in its variables, when its name says nothing */
START_TEST (test_by_variables)
{
    g_setenv ("ZSH_VERSION", "5.9", TRUE);
    ck_assert_int_eq (shell_of ("plain", TRUE)->type, SHELL_ZSH);
    g_unsetenv ("ZSH_VERSION");
    ck_assert_int_eq (shell_of ("plain", TRUE)->type, SHELL_NONE);

    g_setenv ("BASH_VERSION", "5.2", TRUE);
    ck_assert_int_eq (shell_of ("/no/such/rc", FALSE)->type, SHELL_BASH);
    g_unsetenv ("BASH_VERSION");
    g_setenv ("BB_ASH_VERSION", "1.36", TRUE);
    ck_assert_int_eq (shell_of ("/no/such/rc", FALSE)->type, SHELL_ASH_BUSYBOX);
    g_unsetenv ("BB_ASH_VERSION");
    g_setenv ("KSH_VERSION", "@(#)PD KSH v5.2.14", TRUE);
    ck_assert_int_eq (shell_of ("/no/such/rc", FALSE)->type, SHELL_KSH);
    g_setenv ("KSH_VERSION", "@(#)MIRBSD KSH R59", TRUE);
    ck_assert_int_eq (shell_of ("/no/such/rc", FALSE)->type, SHELL_MKSH);
    g_setenv ("KSH_VERSION", "@(#)other", TRUE);
    ck_assert_int_eq (shell_of ("/no/such/rc", FALSE)->type, SHELL_NONE);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* no $SHELL, or an empty one: the login shell of the user */
START_TEST (test_login_shell)
{
    g_unsetenv ("SHELL");
    mc_shell_init ();
    ck_assert_str_eq (mc_global.shell->path, "/usr/bin/login-shell");
    mc_shell_deinit ();
    ck_assert_ptr_null (mc_global.shell);

    g_setenv ("SHELL", "", TRUE);
    mc_shell_init ();
    ck_assert_str_eq (mc_global.shell->path, "/usr/bin/login-shell");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* no $SHELL and no user: the first of the shells of /bin there is; /bin/sh when none is */
static const char *system_shells[] = {
    "/bin/bash",    "/bin/zsh",  "/bin/oksh", "/bin/ksh",  "/bin/ksh93", "/bin/ash", "/bin/dash",
    "/bin/busybox", "/bin/tcsh", "/bin/csh",  "/bin/mksh", "/bin/lksh",  "/bin/sh",
};

START_TEST (test_system_shell)
{
    g_unsetenv ("SHELL");
    pwd_none = TRUE;
    // /bin/sh is the last resort: no file of the list there
    access_only = _i < (int) G_N_ELEMENTS (system_shells) - 1 ? system_shells[_i] : "/none";
    mc_shell_init ();
    ck_assert_str_eq (mc_global.shell->path, system_shells[_i]);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);

    mctest_add_parameterized_test (tc_core, test_by_file, by_file);
    mctest_add_parameterized_test (tc_core, test_by_link, by_link);
    mctest_add_parameterized_test (tc_core, test_by_name, by_name);
    tcase_add_test (tc_core, test_by_variables);
    tcase_add_test (tc_core, test_login_shell);
    mctest_add_parameterized_test (tc_core, test_system_shell, system_shells);

    return mctest_run_all (tc_core);
}

/* --------------------------------------------------------------------------------------------- */
