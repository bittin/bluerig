# REST client <!-- help:notitle -->

**REST client**

Sends HTTP requests of *.http* files and shows their responses without
holding the editor. The requests are kept in *.http* files, as the REST
clients of JetBrains and VS Code keep them, so they can live in git beside
the code.

|  |  |
|--|--|
| F5 | In a *.http* file: send the request under the cursor; while it goes, cancel it |
| Shift-F5 | Show the response another way: formatted, raw, or its head only |

*bluerig -R directory* opens the client on the *.http* files of that directory
and of its subdirectories one level down. The **REST request** item of the
Window menu opens it from the editor.

**The windows of the client**

The request opens where the file windows are, the collections in the column
at the right, the response in the row of windows at the bottom, a tab each
for Body, Headers, Trace, Tests and History. The title of the Body tab has
the status, the time and the size. F4 on the Body tab opens the body in the
editor, where search and highlighting work.

**Collections**

A tree of the *.http* files, their folders and their requests, the method of
each in its color. A folder is the part of the name of a request before
" / ": the request *### Users / List* is in the folder Users.

|  |  |
|--|--|
| Enter | Show the request in the request window |
| F3, Ins | New request; a name *Folder / Name* puts it into a folder |
| F4 | Open the file of the request at its line |
| F6 | Choose the environment |
| F8, Del | Delete the request |
| F1 | This help |

**The request window**

The method, the URL and the Send button on top, the tabs at the left, the
page of the tab at their right.

|  |  |
|--|--|
| F2 | Save the request into its block of the *.http* file; the rest of the file stays as it is |
| F3 | Add a row to the table |
| F4 | Change the row of the table; in a field of several lines, open the text in the editor; in the field of a file, choose the file |
| F5 | Send the request as the window has it, saved or not |
| F6 | Choose the environment |
| F8 | Delete the row of the table |
| Tab, arrows | Next or previous item of the window |
| F1 | This help |

| Tab | What it sets |
|--|--|
| Params | The parameters of the URL |
| Auth | Bearer, Basic, Digest or an API key |
| Headers | The headers |
| Body | The body: raw with its type, a form, GraphQL or a file |
| Scripts | Lua before the request and after the response, the checks |
| Settings | Redirects, cookies, timeout, HTTP version |

In the tables of Params, Headers and a form Ins or F3 adds a row, Enter or F4
changes it, Del or F8 deletes it, Space switches it on and off. A row switched
off stays in the file and is not sent. The values of the tables are encoded
as they go: *A&B* is sent as one value.

An asterisk in the title of the window marks a request that is changed and
not saved. The client asks whether to save it when another request is chosen,
the window is closed or the editor is quit.

While a field of several lines is open in the editor, it is read only in the
window and takes the text each time the file is saved.

**Secrets**

F2 with a token, a password or an API key on the Auth tab asks for a name and
puts the value into *secrets.env* beside the file, masked as *enc:...*; the
request gets *{{secret:NAME}}*. The **In the file** button keeps the value in
the *.http* file. Masking is no encryption: whoever reads the files of the
user reads the value too.

**The .http file**

```
@base = https://api.example.com

### Users / List
# @timeout 30
GET {{base}}/users?page=1
Accept: application/json
Authorization: Bearer {{secret:API_TOKEN}}

?? status == 200
>> first = json $[0].id

### Users / Create
POST {{base}}/users
Content-Type: application/json

{"name": "Alex", "manager": {{first}}}
```

|  |  |
|--|--|
| ### name | The start of a request and its name |
| @name = value | A variable of the file |
| {{name}} | A value of a variable, of the environment, or typed by the user |
| {{env:NAME}} | A variable of the environment of the process |
| {{secret:NAME}} | A value of *secrets.env* or *.env* beside the file |
| < path | In a body: the content of the file |
| ?? check | A check of the response |
| >> name = what | A value of the response for the requests after it |
| #- Name: value | A header switched off |
| #- ?name=value | A parameter switched off |

| Directive | What it does |
|--|--|
| # @name NAME | The name of the request |
| # @no-redirect | Follow no redirects |
| # @no-cookie-jar | Send and keep no cookies of the session |
| # @timeout N | The timeout of the whole request, in seconds |
| # @graphql | The body is a GraphQL query, its variables after an empty line |
| # @api-key Name | The header Name is the API key of the Auth tab |

*Authorization: Basic user:password* goes as base64. *Authorization: Digest
user password* answers the challenge of the server through libcurl. A
*{{name}}* that has no value anywhere is asked for once and kept until the
editor ends, written nowhere.

**Environments**

The environments are in *http-client.env.json* beside the file, the secret
values in *http-client.private.env.json*:

```
{"dev": {"base": "http://localhost:8080"},
 "prod": {"base": "https://api.example.com"}}
```

F6 or the **Environment...** item of the HTTP menu chooses the environment.
An environment chosen in the client serves the files of its subdirectories
too, when their own directory has no environment of that name. The values
are looked up in this order: given by *>>*, the variables of the file, the
environment, typed by the user.

*secrets.env*, *.env* and *http-client.private.env.json* are read only when
they belong to the user and are closed to the group and the others (mode
0600). When git tracks such a file, the client tells so.

**Checks**

| Check | Example |
|--|--|
| Status | *?? status == 200* |
| Time, ms | *?? duration < 500* |
| Body | *?? body contains "ok"* |
| Header | *?? header etag exists* |
| JSON | *?? json $.items[0].id == 7* |

Operators: *==*, *!=*, *<*, *<=*, *>*, *>=*, *contains*, *matches* (a pattern
of Lua), *exists*. Numbers compare as numbers, the large numbers of JSON
exactly, not rounded.

**The HTTP menu**

|  |  |
|--|--|
| Send request | Send the request under the cursor, F5 |
| Run requests | Send all requests of the file in turn, with their scripts, and report their checks |
| Response view | The response formatted, raw or its head only, Shift-F5 |
| Save response... | Save the body of the response into a file |
| Environment... | Choose the environment |
| History | The requests sent: no bodies, queries or secrets |
| Clear history | Clear the history |
| Forget values and cookies | Forget the values typed and the cookies of the session |
| Save run as JUnit... | Save the report of the last run as JUnit |
| Import Postman collection... | Make a *.http* file of a Postman collection v2.0 or v2.1 |
| Import OpenAPI description... | Make a *.http* file of an OpenAPI 3 description in JSON |
| Trust hooks... | Read *http-hooks.lua* and trust it or not |
| Copy as cURL | Copy the request as a curl command |
| Paste cURL | Make a request of the curl command in the clipboard |

An import tells what it could not carry over. The scripts of Postman are not
run: they are kept as text beside the *.http* file.

**cURL**

A curl command pasted into the URL field fills the whole request; the name,
the scripts and the checks stay, and the file changes only with F2. **Paste
cURL** does the same from the clipboard, and in a *.http* file adds the
request at its end. The client lists what of the command it could not carry
over.

**Copy as cURL** puts the values of the variables in. When some of them are
secrets, the client asks whether to copy the values or their *{{names}}*.

**Scripts and hooks**

The Scripts tab holds Lua run before the request and after the response;
*http-hooks.lua* beside the *.http* files returns a table *{ pre, post }* for
all requests of the directory.

|  |  |
|--|--|
| pre (req, ctx) | Before the request goes: may change *req.method*, *req.url*, *req.headers*, *req.body*; an error stops the request |
| post (res, ctx) | After the response: *res.status*, *res.headers*, *res.body*, *res.ms*; *ctx.check (ok, text)* adds a check, *ctx.set (name, value)* gives a value on |

The code runs with the rights of the user, in no sandbox, so nothing runs
until the user has read and trusted it: the hooks through **Trust hooks...**,
the scripts of a request when it is first sent, those of **Run requests** in
one question before the run starts. A change of the code asks
again. Opening a file runs nothing.

The history and the trusted hooks are kept in *rest-history* and
*rest-trust* of *~/.local/share/bluerig/*.
