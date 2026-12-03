#ifndef BLUERIG_DIFFVIEWER_TEXT_LINES_H
#define BLUERIG_DIFFVIEWER_TEXT_LINES_H

#include <stdio.h>

#include <glib.h>

/* A file read whole, with where each line starts */
typedef struct
{
    char *data;
    gsize len;
    GArray *start;  // gsize, one per line and one more for the end
} text_lines_t;

/* @t made of @len bytes of @data, taken over; @data may be NULL when @len is 0 */
void text_lines_take (text_lines_t *t, char *data, gsize len);
gboolean text_lines_load (text_lines_t *t, const char *filename);
void text_lines_free (text_lines_t *t);
/* The bytes of @count lines from @first */
const char *text_lines_range (const text_lines_t *t, int first, int count, gsize *len);
int text_lines_count (const text_lines_t *t);

/* @count lines of @t from @first written to @f */
gboolean text_lines_put (FILE *f, const text_lines_t *t, int first, int count);
/* @nparts ranges one after another, each @count[i] lines of @texts[i] from @first[i]; a range
   that ends without a newline gets one when another range follows it */
GString *text_lines_join_parts (const text_lines_t *const *texts, const int *first,
                                const int *count, int nparts);
/* The same written to @f */
gboolean text_lines_put_parts (FILE *f, const text_lines_t *const *texts, const int *first,
                               const int *count, int nparts);

#endif
