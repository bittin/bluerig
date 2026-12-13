/** \file rest-window.h
 *  \brief Header: the window of a request of the REST client
 */

#ifndef MC__REST_WINDOW_H
#define MC__REST_WINDOW_H

#include "lib/global.h"
#include "lib/widget.h"

#include "src/editor/editwindow.h"

/*** typedefs(not structures) and defined constants **********************************************/

/*** enums ***************************************************************************************/

/* The tabs of a request, in the order of the row */
typedef enum
{
    REST_PAGE_PARAMS = 0,
    REST_PAGE_AUTH,
    REST_PAGE_HEADERS,
    REST_PAGE_BODY,
    REST_PAGE_SCRIPTS,
    REST_PAGE_SETTINGS,
    REST_PAGE_COUNT
} rest_page_id_t;

/* The modes of the body */
typedef enum
{
    REST_BODY_NONE = 0,
    REST_BODY_RAW,
    REST_BODY_FORM,
    REST_BODY_GRAPHQL,
    REST_BODY_FILE,
    REST_BODY_COUNT
} rest_body_mode_t;

/* The types of an authorization */
typedef enum
{
    REST_AUTH_NONE = 0,
    REST_AUTH_BEARER,
    REST_AUTH_BASIC,
    REST_AUTH_DIGEST,
    REST_AUTH_API_KEY,
    REST_AUTH_COUNT
} rest_auth_t;

/* The scripts of a request, the tabs of the page Scripts */
typedef enum
{
    REST_SCRIPT_PRE = 0,
    REST_SCRIPT_POST,
    REST_SCRIPT_CHECKS,
    REST_SCRIPT_COUNT
} rest_script_t;

/* What the user asks of the window: its owner does it */
typedef enum
{
    REST_EVENT_SEND = 0,  // Send, F5
    REST_EVENT_SAVE,      // F2: the request into its file
    REST_EVENT_ENV,       // F6: the environment
    REST_EVENT_EDIT,      // F4 in a field of several lines: its text in the editor
    REST_EVENT_CURL       // a command of curl pasted in the URL: rw->pasted
} rest_event_t;

/* The help of the REST client: its file and its node */
#define REST_HELP_FILE "rest.md"
#define REST_HELP_NODE "[REST client]"

/* The fields of several lines of a request, those F4 gives to the editor */
#define REST_AREA_COUNT (REST_SCRIPT_COUNT + 3)

/*** structures declarations (and typedefs of structures)*****************************************/

typedef struct rest_window_t rest_window_t;
struct rest_pairs_t;

/*
 * The window of a request: a window of the editor whose group holds the method, the URL and Send
 * on top, a column of tabs at the left under them and a page of widgets for each tab at their
 * right, the one of the current tab seen.  It moves and resizes as any window, its widgets with it.
 */
struct rest_window_t
{
    WEditWindow window;

    char *title;  // of the request: its name; NULL for none
    char *id;     // of the request for the owner; NULL for none
    char *dir;    // of the .http file of the request: a path of a file is from there; NULL for none

    WButton *method;
    WInput *url;
    WButton *send;
    WTabset *tabs;
    WGroup *pages[REST_PAGE_COUNT];

    // Params, Headers
    struct rest_pairs_t *params;
    struct rest_pairs_t *headers;

    // Authorization: the type, then one or two values, their labels by the type
    WLabel *auth_type_label;
    WButton *auth_type;
    WLabel *auth_label[2];
    WInput *auth_value[2];
    WLabel *auth_hint;
    rest_auth_t auth;

    // Body: the mode, the type of a raw one, and what each mode holds
    WLabel *body_mode_label;
    WButton *body_mode;
    WButton *body_type;
    WTextArea *body_raw;
    WLabel *gql_label[2];
    WTextArea *gql[2];  // the query and its variables
    struct rest_pairs_t *form;
    WLabel *file_label;
    WInput *file;
    WLabel *body_hint;
    rest_body_mode_t mode;
    int raw_type;  // index in the types of a raw body

    // Scripts: a row of tabs and a field for each script
    WTabset *script_tabs;
    WTextArea *scripts[REST_SCRIPT_COUNT];

    // Settings
    WCheck *follow;
    WCheck *cookies;
    WLabel *timeout_label;
    WInput *timeout;
    WLabel *version_label;
    WButton *version;
    WLabel *settings_hint;
    int http_version;  // index in the versions

    // the fields edited in the editor: read only meanwhile
    gboolean locked[REST_AREA_COUNT];

    dlg_colors_t colors;  // of its widgets: the dialog of the editor has none
    int hot_color;        // of a hotkey: yellow on the background of the editor

    // a request sent, its response not come yet: Send blocked, a wheel turning on the frame
    gboolean busy;
    gint64 busy_since;  // g_get_monotonic_time () when it was sent
    int spin;           // the step of the wheel

    char *pasted;  // the command of curl, while REST_EVENT_CURL is told

    GVariant *saved;   // the request as it was shown, to see what the user changed
    gboolean unsaved;  // shown with changes its file has not: those of a command of curl
    gboolean starred;  // the title says it is changed

    // what the user asks of it; @area the field of REST_EVENT_EDIT
    void (*event) (rest_window_t *rw, rest_event_t event, WTextArea *area, void *data);
    // asked before the window closes: FALSE keeps it open
    gboolean (*leave) (rest_window_t *rw, void *data);
    // told when the window is destroyed: its owner forgets it
    void (*destroyed) (rest_window_t *rw, void *data);
    void *data;
};

/*** global variables defined in .c file *********************************************************/

/*** declarations of public functions ************************************************************/

/* The callback of a page: its background, then what a group does */
cb_ret_t rest_page_callback (Widget *w, Widget *sender, widget_msg_t msg, int parm, void *data);

/* F1 in a window of the REST client: its help, not that of the editor */
void rest_help (void);

/* The clipboard as it is, its lines and all; NULL for none */
char *rest_clipboard_text (void);

rest_window_t *rest_window_new (const WRect *r);
void rest_window_show_page (rest_window_t *rw, rest_page_id_t page);

/* The request as the window has it, a{sv}; and the window from one */
GVariant *rest_window_get_request (rest_window_t *rw);
void rest_window_set_request (rest_window_t *rw, GVariant *request);

void rest_window_set_body_mode (rest_window_t *rw, rest_body_mode_t mode);
void rest_window_set_auth (rest_window_t *rw, rest_auth_t auth);
void rest_window_show_script (rest_window_t *rw, rest_script_t script);

/* The fields of several lines, by index: the raw body, the query, the variables, the scripts */
WTextArea *rest_window_area (const rest_window_t *rw, int index);
int rest_window_area_index (const rest_window_t *rw, const WTextArea *area);
/* The name of a file for the text of a field, by what it holds: "body.json", "pre.lua" */
const char *rest_window_area_file (const rest_window_t *rw, int index);
/* A field edited in the editor is read only till its window is closed */
void rest_window_lock_area (rest_window_t *rw, int index, gboolean locked);
/* Whether the request has changes that are not in its file */
gboolean rest_window_modified (rest_window_t *rw);
/* The title with the mark of a changed request, or without it, once that has changed */
void rest_window_update_modified (rest_window_t *rw);
/* A request sent and its response not come yet, or come */
void rest_window_set_busy (rest_window_t *rw, gboolean busy);
/* The wheel a step on, while a request goes */
void rest_window_tick (rest_window_t *rw);

/*** inline functions ****************************************************************************/

#endif
