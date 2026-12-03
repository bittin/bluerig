#include <config.h>

/* -Dassert=false sets G_DISABLE_ASSERT in config.h: g_test_init () would then end the test and
   g_assert () check nothing, and the checks are the point of a test */
#undef G_DISABLE_ASSERT

#include <stdio.h>
#include <string.h>

#include <glib.h>

#include "src/plugins/diffviewer/text-lines.h"

/* --------------------------------------------------------------------------------------------- */

/* @text as lines, the bytes copied */
static void
lines_of (text_lines_t *t, const char *text)
{
    text_lines_take (t, g_strdup (text), strlen (text));
}

/* --------------------------------------------------------------------------------------------- */

/* What text_lines_put_parts () writes of the given ranges; to be freed */
static char *
put_parts (const text_lines_t *const *texts, const int *first, const int *count, int nparts)
{
    char *buf = NULL;
    size_t size = 0;
    FILE *f = open_memstream (&buf, &size);

    g_assert_nonnull (f);
    g_assert_true (text_lines_put_parts (f, texts, first, count, nparts));
    g_assert_cmpint (fclose (f), ==, 0);
    return buf;
}

/* --------------------------------------------------------------------------------------------- */

static void
test_lines (void)
{
    text_lines_t t;
    gsize len;
    const char *p;

    lines_of (&t, "a\nb\nc");
    g_assert_cmpint (text_lines_count (&t), ==, 3);
    p = text_lines_range (&t, 1, 2, &len);
    g_assert_cmpuint (len, ==, 3);
    g_assert_true (strncmp (p, "b\nc", len) == 0);
    text_lines_free (&t);

    lines_of (&t, "");
    g_assert_cmpint (text_lines_count (&t), ==, 0);
    text_lines_free (&t);
}

/* --------------------------------------------------------------------------------------------- */

/* Both sides of a merge taken: the last lines without their newline stay apart */
static void
test_put_parts (void)
{
    text_lines_t left, right;
    const text_lines_t *texts[] = { &left, &right };
    const int first[] = { 0, 0 };
    const int one[] = { 1, 1 };
    const int none[] = { 1, 0 };
    char *out;

    lines_of (&left, "left");
    lines_of (&right, "right\n");
    out = put_parts (texts, first, one, 2);
    g_assert_cmpstr (out, ==, "left\nright\n");
    g_free (out);

    // the other way round: the end of the file stays as the right side has it
    texts[0] = &right;
    texts[1] = &left;
    out = put_parts (texts, first, one, 2);
    g_assert_cmpstr (out, ==, "right\nleft");
    g_free (out);

    // nothing after it: the last line keeps no newline
    texts[0] = &left;
    texts[1] = &right;
    out = put_parts (texts, first, none, 2);
    g_assert_cmpstr (out, ==, "left");
    g_free (out);

    text_lines_free (&left);
    text_lines_free (&right);
}

/* --------------------------------------------------------------------------------------------- */

/* One change of a diff taken into the other side: its lines before and after stay */
static void
test_join_parts (void)
{
    text_lines_t index, file;
    const text_lines_t *texts[] = { &index, &file, &index };
    const int first[] = { 0, 1, 2 };
    const int count[] = { 1, 1, 1 };
    GString *out;

    lines_of (&index, "a\nb\nc");
    lines_of (&file, "a\nB\nc\n");
    out = text_lines_join_parts (texts, first, count, 3);
    g_assert_cmpstr (out->str, ==, "a\nB\nc");
    g_string_free (out, TRUE);
    text_lines_free (&index);
    text_lines_free (&file);
}

/* --------------------------------------------------------------------------------------------- */

int
main (int argc, char **argv)
{
    g_test_init (&argc, &argv, NULL);
    g_test_add_func ("/text_lines/lines", test_lines);
    g_test_add_func ("/text_lines/put_parts", test_put_parts);
    g_test_add_func ("/text_lines/join_parts", test_join_parts);
    return g_test_run ();
}

/* --------------------------------------------------------------------------------------------- */
