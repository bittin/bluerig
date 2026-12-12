/** \file rest-pairs.h
 *  \brief Header: a page of pairs of a request of the REST client, its parameters or its headers
 */

#ifndef MC__REST_PAIRS_H
#define MC__REST_PAIRS_H

#include "lib/global.h"
#include "lib/widget.h"

/*** typedefs(not structures) and defined constants **********************************************/

/*** enums ***************************************************************************************/

/*** structures declarations (and typedefs of structures)*****************************************/

/* A parameter of the query or a header: sent when it is on */
typedef struct
{
    gboolean on;
    char *key;
    char *value;
} rest_pair_t;

/*
 * A page of pairs: a group, a table of them in it, on, key and value, and a line of its keys
 * under it.  Ins adds a pair, Enter or F4 changes the one under the cursor, Del or F8 deletes it,
 * Space switches it on or off.
 */
typedef struct rest_pairs_t
{
    WGroup group;
    WTable *table;
    WLabel *hint;
    GPtrArray *pairs;  // rest_pair_t, the page's own
    char *what;        // the title of the dialog of a pair: "Parameter", "Header"
} rest_pairs_t;

/*** global variables defined in .c file *********************************************************/

/*** declarations of public functions ************************************************************/

rest_pair_t *rest_pair_new (gboolean on, const char *key, const char *value);
void rest_pair_free (gpointer data);

rest_pairs_t *rest_pairs_new (int y, int x, int lines, int cols, const char *what,
                              const char *key_title);
void rest_pairs_place (rest_pairs_t *page);
void rest_pairs_add (rest_pairs_t *page);
void rest_pairs_edit (rest_pairs_t *page);
void rest_pairs_delete (rest_pairs_t *page);
/* The pairs as a floating a(bss): on, key, value; and the pairs of one, none for NULL */
GVariant *rest_pairs_get (const rest_pairs_t *page);
void rest_pairs_set (rest_pairs_t *page, GVariant *pairs);

/*** inline functions ****************************************************************************/

#endif
