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

#include "lib/charsets.h"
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
    /* four bytes of UTF-8, the last code point too */
    { "(a)", "a", "\\x{1F600}", "\xf0\x9f\x98\x80" },
    { "(a)", "a", "\\x{10FFFF}", "\xf4\x8f\xbf\xbf" },
    /* \u and \l change the first character of a group, the rest of it kept */
    { "(hello) (WORLD)", "hello WORLD", "\\u\\1 \\l\\2", "Hello wORLD" },
    /* a change of case begins where it is written */
    { "(b)", "b", "a\\U\\1", "aB" },
    { "(B)", "B", "A\\L\\1", "Ab" },
    /* ${ with no closing brace: the text as it is */
    { "(a)", "a", "${1", "${1" },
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

/* a text with a byte that is no UTF-8 before what is looked for */
START_TEST (test_invalid_utf8)
{
    gsize len = 0;
    mc_search_t *s = found ("b+", MC_SEARCH_T_REGEX,
                            "a\xff"
                            "bb\n",
                            &len);

    ck_assert_ptr_nonnull (s);
    ck_assert_int_eq (s->normal_offset, 2);
    ck_assert_int_eq (len, 2);
    mc_search_free (s);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* where the groups begin and end; none for a normal search or no search */
START_TEST (test_group_positions)
{
    gsize len = 0;
    mc_search_t *s = found ("(\\d+)-(\\d+)", MC_SEARCH_T_REGEX, "x 12-345", &len);

    ck_assert_ptr_nonnull (s);
    ck_assert_int_eq (mc_search_getstart_result_by_num (s, 0), 2);
    ck_assert_int_eq (mc_search_getend_result_by_num (s, 0), 8);
    ck_assert_int_eq (mc_search_getstart_result_by_num (s, 2), 5);
    ck_assert_int_eq (mc_search_getend_result_by_num (s, 2), 8);
    mc_search_free (s);

    s = found ("12", MC_SEARCH_T_NORMAL, "x 12", &len);
    ck_assert_int_eq (mc_search_getstart_result_by_num (s, 0), 0);
    ck_assert_int_eq (mc_search_getend_result_by_num (s, 0), 0);
    mc_search_free (s);
    ck_assert_int_eq (mc_search_getstart_result_by_num (NULL, 0), 0);
    ck_assert_int_eq (mc_search_getend_result_by_num (NULL, 0), 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a regex of any case, with characters by their codes and a class in it */
START_TEST (test_case_insensitive)
{
    mc_search_t *s = mc_search_new ("a\\x41\\x{42}[c]d", "UTF-8");
    gsize len = 0;

    s->search_type = MC_SEARCH_T_REGEX;
    s->is_case_sensitive = FALSE;
    ck_assert (mc_search_run (s, "-- AaBcD --", 0, 11, &len));
    ck_assert_int_eq (s->normal_offset, 3);
    ck_assert_int_eq (len, 5);
    mc_search_free (s);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the characters of a text given by a function: # skipped, the end an abort */
static mc_search_cbret_t
text_char (const void *user_data, off_t offset, int *c)
{
    const char *text = (const char *) user_data;

    if (offset >= (off_t) strlen (text))
        return MC_SEARCH_CB_ABORT;
    *c = (unsigned char) text[offset];
    return *c == '#' ? MC_SEARCH_CB_SKIP : MC_SEARCH_CB_OK;
}

/* --------------------------------------------------------------------------------------------- */

static mc_search_cbret_t
update_abort (const void *user_data, off_t offset)
{
    (void) user_data;
    (void) offset;
    return MC_SEARCH_CB_ABORT;
}

/* --------------------------------------------------------------------------------------------- */

/* a text read by a function; a search stopped by the function of the progress; a regex that does
   not compile; nothing found; the kind of line a regex asks for */
START_TEST (test_run_regex)
{
    const char *text = "one\nt#wo\n";
    mc_search_t *s = mc_search_new ("tw", "UTF-8");
    gsize len = 0;

    s->search_type = MC_SEARCH_T_REGEX;
    s->search_fn = text_char;
    ck_assert (mc_search_run (s, text, 0, 9, &len));
    ck_assert_int_eq (s->start_buffer, 4);
    mc_search_free (s);

    s = mc_search_new ("zz", "UTF-8");
    s->search_type = MC_SEARCH_T_REGEX;
    s->update_fn = update_abort;
    ck_assert (!mc_search_run (s, text, 0, 9, &len));
    ck_assert_int_eq (s->error, MC_SEARCH_E_ABORT);
    mc_search_free (s);

    s = mc_search_new ("(", "UTF-8");
    s->search_type = MC_SEARCH_T_REGEX;
    ck_assert (!mc_search_run (s, text, 0, 9, &len));
    ck_assert_int_eq (s->error, MC_SEARCH_E_REGEX_COMPILE);
    mc_search_free (s);

    ck_assert_ptr_null (found ("zz", MC_SEARCH_T_REGEX, text, &len));

    s = mc_search_new ("^a$", "UTF-8");
    s->search_type = MC_SEARCH_T_REGEX;
    ck_assert_int_eq (mc_search_get_line_type (s), MC_SEARCH_LINE_ENTIRE);
    s->search_type = MC_SEARCH_T_NORMAL;
    ck_assert_int_eq (mc_search_get_line_type (s), MC_SEARCH_LINE_NONE);
    mc_search_free (s);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a hex pattern: bytes and a string in quotes found; a number out of a byte, a character that is
   no hex, a quote never closed; its replacement as it is */
START_TEST (test_hex)
{
    static const char *const wrong[] = { "41 100", "41 zz", "41 \"ab" };
    gsize len = 0;
    mc_search_t *s = found ("41 \"b\\\"\" 43", MC_SEARCH_T_HEX, "xAb\"C", &len);
    size_t k;

    ck_assert_ptr_nonnull (s);
    ck_assert_int_eq (s->normal_offset, 1);
    ck_assert_int_eq (len, 4);
    {
        char *r = mc_search_prepare_replace_str2 (s, "41");

        ck_assert_str_eq (r, "41");
        g_free (r);
    }
    mc_search_free (s);

    for (k = 0; k < G_N_ELEMENTS (wrong); k++)
    {
        s = mc_search_new (wrong[k], "UTF-8");
        s->search_type = MC_SEARCH_T_HEX;
        ck_assert (!mc_search_run (s, "AB", 0, 2, &len));
        ck_assert_int_eq (s->error, MC_SEARCH_E_INPUT);
        ck_assert_ptr_nonnull (strstr (s->error_str, "Hex pattern error"));
        mc_search_free (s);
    }
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a word in UTF-8 found in a text of KOI8-R when all the charsets are searched */
START_TEST (test_all_charsets)
{
    char *dir = g_dir_make_tmp ("search-XXXXXX", NULL);
    char *list = g_build_filename (dir, "charsets", (char *) NULL);
    mc_search_t *s;
    gsize len = 0;

    ck_assert (g_file_set_contents (list,
                                    "ASCII\t7-bit ASCII\nKOI8-R\tKOI8-R\nUTF-8\tUTF-8\n"
                                    "NO-SUCH-CHARSET\tnone\n",
                                    -1, NULL));
    mc_global.share_data_dir = dir;
    mc_global.sysconfig_dir = dir;
    load_codepages_list ();

    // the letter zhe: D0 B6 in UTF-8, D6 in KOI8-R
    s = mc_search_new ("\xd0\xb6", "UTF-8");
    s->search_type = MC_SEARCH_T_NORMAL;
    s->is_all_charsets = TRUE;
    ck_assert (mc_search_run (s,
                              "ab\xd6"
                              "c",
                              0, 4, &len));
    ck_assert_int_eq (s->normal_offset, 2);
    ck_assert_int_eq (len, 1);
    mc_search_free (s);

    free_codepages_list ();
    mc_global.share_data_dir = NULL;
    mc_global.sysconfig_dir = NULL;
    (void) unlink (list);
    (void) rmdir (dir);
    g_free (list);
    g_free (dir);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a type of search there is not; no search or no text; the fixed kinds; the short way, mc_search */
START_TEST (test_types_and_short_way)
{
    mc_search_t *s = mc_search_new ("a", "UTF-8");
    gsize len = 0;
    size_t n = 0;
    char **names;

    s->search_type = MC_SEARCH_T_INVALID;
    ck_assert (!mc_search_is_type_avail (MC_SEARCH_T_INVALID));
    ck_assert (!mc_search_run (s, "a", 0, 1, &len));
    ck_assert_int_eq (s->error, MC_SEARCH_E_INPUT);
    ck_assert (!mc_search_run (s, NULL, 0, 1, &len));
    ck_assert (!mc_search_run (NULL, "a", 0, 1, &len));
    ck_assert (mc_search_is_fixed_search_str (s));
    s->search_type = MC_SEARCH_T_REGEX;
    ck_assert (!mc_search_is_fixed_search_str (s));
    ck_assert (!mc_search_is_fixed_search_str (NULL));
    {
        char *r = mc_search_prepare_replace_str2 (NULL, "x");

        ck_assert_str_eq (r, "x");
        g_free (r);
    }
    s->search_type = MC_SEARCH_T_INVALID;
    {
        char *r = mc_search_prepare_replace_str2 (s, "x");

        ck_assert_str_eq (r, "x");
        g_free (r);
    }
    mc_search_free (s);
    mc_search_free (NULL);

    ck_assert_ptr_null (mc_search_new (NULL, "UTF-8"));
    ck_assert_ptr_null (mc_search_new_len ("", 0, "UTF-8"));

    names = mc_search_get_types_strings_array (&n);
    ck_assert_int_eq (n, 4);
    g_strfreev (names);

    ck_assert (mc_search ("b.d", "UTF-8", "abcd", MC_SEARCH_T_REGEX));
    ck_assert (!mc_search ("x", "UTF-8", "abcd", MC_SEARCH_T_NORMAL));
    ck_assert (!mc_search ("x", "UTF-8", NULL, MC_SEARCH_T_NORMAL));
    ck_assert (!mc_search (NULL, "UTF-8", "abcd", MC_SEARCH_T_NORMAL));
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
    tcase_add_test (tc_core, test_invalid_utf8);
    tcase_add_test (tc_core, test_group_positions);
    tcase_add_test (tc_core, test_case_insensitive);
    tcase_add_test (tc_core, test_run_regex);
    tcase_add_test (tc_core, test_hex);
    tcase_add_test (tc_core, test_all_charsets);
    tcase_add_test (tc_core, test_types_and_short_way);

    return mctest_run_all (tc_core);
}

/* --------------------------------------------------------------------------------------------- */
