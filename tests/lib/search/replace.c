/*
   lib/search: a search run on a text and the replacement made of what it found - the groups,
   the changes of case, the characters by their codes; a text that is no UTF-8; hex and all the
   charsets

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

#define TEST_SUITE_NAME "lib/search/replace"

#include "tests/mctest.h"

#include "lib/search.h"
#include "lib/strutil.h"

/*** file scope functions ************************************************************************/

static void
setup (void)
{
    str_init_strings ("UTF-8");
    mc_global.utf8_display = TRUE;
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    str_uninit_strings ();
}

/* --------------------------------------------------------------------------------------------- */

/* @pattern of @type looked for in @text from its start; NULL when it is not found */
static mc_search_t *
found (const char *pattern, mc_search_type_t type, const char *text, gsize *len)
{
    mc_search_t *s = mc_search_new (pattern, "UTF-8");

    s->search_type = type;
    s->is_case_sensitive = TRUE;
    if (!mc_search_run (s, text, 0, (off_t) strlen (text), len))
    {
        mc_search_free (s);
        return NULL;
    }
    return s;
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* @DataSource("replace_ds") */
static const struct replace_ds
{
    const char *pattern;
    const char *text;
    const char *replacement;
    const char *expected;
} replace_ds[] = {
    { "(a)(b)", "ab", "\\2\\1", "ba" },
    { "(a)(b)", "ab", "${2}${1}", "ba" },
    { "(a)", "a", "${x}", "${x}" },
    { "(a)", "a", "\\${1}", "${1}" },
    { "(a)", "a", "\\$", "$" },
    { "(\\w+) (\\w+)", "hello world", "\\U\\1\\E \\2", "HELLO world" },
    { "(\\w+) (\\w+)", "HELLO WORLD", "\\L\\1\\E-\\2", "hello-WORLD" },
    { "(h)ello (w)orld", "hello world", "\\u\\1\\u\\2", "HW" },
    { "(\\w+) (W)", "HELLO W", "\\L\\1\\E\\l\\2", "hellow" },
    /* an escape that means nothing: the character itself */
    { "(a)", "a", "\\q\\1", "qa" },
    { "(a)", "a", "\\x{41}\\x{e9}\\x{20ac}", "A\xc3\xa9\xe2\x82\xac" },
    { "(a)", "a", "\\x{4A}\\x41\\t\\n", "JA\t\n" },
    { "(a)", "a", "\\x{zz}", "x{zz}" },
    { "a", "a", "plain", "plain" },
};

/* a replacement made of what a regex found */
START_PARAMETRIZED_TEST (test_replace, replace_ds)
{
    gsize len = 0;
    mc_search_t *s = found (data->pattern, MC_SEARCH_T_REGEX, data->text, &len);
    char *got;

    ck_assert_ptr_nonnull (s);
    got = mc_search_prepare_replace_str2 (s, data->replacement);
    ck_assert_msg (got != NULL && strcmp (got, data->expected) == 0, "%s -> [%s]",
                   data->replacement, got != NULL ? got : "(null)");
    g_free (got);
    mc_search_free (s);
}
END_PARAMETRIZED_TEST

/* --------------------------------------------------------------------------------------------- */

/* a group the regex does not have; nothing to replace with; another type of search */
START_TEST (test_replace_errors)
{
    gsize len = 0;
    mc_search_t *s = found ("(a)", MC_SEARCH_T_REGEX, "a", &len);
    GString *r;

    ck_assert_ptr_null (mc_search_prepare_replace_str2 (s, "\\5"));
    ck_assert_int_eq (s->error, MC_SEARCH_E_REGEX_REPLACE);
    {
        GString *empty = mc_search_prepare_replace_str (s, NULL);

        ck_assert_str_eq (empty->str, "");
        g_string_free (empty, TRUE);
    }
    mc_search_free (s);

    s = found ("a", MC_SEARCH_T_NORMAL, "xa", &len);
    r = g_string_new ("b");
    {
        GString *got = mc_search_prepare_replace_str (s, r);

        ck_assert_str_eq (got->str, "b");
        g_string_free (got, TRUE);
    }
    g_string_free (r, TRUE);
    mc_search_free (s);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);

    mctest_add_parameterized_test (tc_core, test_replace, replace_ds);
    tcase_add_test (tc_core, test_replace_errors);

    return mctest_run_all (tc_core);
}

/* --------------------------------------------------------------------------------------------- */
