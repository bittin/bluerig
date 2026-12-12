-- The reading of .http files by the REST client: what each case gives, line
-- for line.  Run as the entry of a package with the lib/ of rest.

local hf = require("httpfile")

local function parse(text)
    local file, err = hf.parse(text)
    assert(file ~= nil, err and (err.line .. ": " .. err.message))
    return file
end

local function fails(text, line, what)
    local file, err = hf.parse(text)
    assert(file == nil, "read: " .. text)
    assert(err.line == line, "line " .. tostring(err.line) .. " for " .. text)
    assert(err.message:find(what, 1, true), err.message)
end

-- two requests, the first without ###, variables, comments, a version
local f = parse(table.concat({
    "@host = https://api.example.com",     -- 1
    "# a comment",                         -- 2
    "GET {{host}}/users HTTP/1.1",         -- 3
    "Accept: application/json",            -- 4
    "// another",                          -- 5
    "",                                    -- 6
    "### Create",                          -- 7
    "POST {{host}}/users",                 -- 8
    "Content-Type: application/json",      -- 9
    "",                                    -- 10
    '{"name": "Alex"}',                    -- 11
    "",                                    -- 12
    "",                                    -- 13
}, "\n"))
assert(#f.requests == 2)
local r1, r2 = f.requests[1], f.requests[2]
assert(r1.method == "GET" and r1.url == "{{host}}/users" and r1.version == "1.1")
assert(r1.line == 3 and r1.first == 1 and r1.last == 6)
assert(#r1.headers == 1 and r1.headers[1].name == "Accept" and r1.headers[1].line == 4)
assert(r1.body == nil)
assert(r2.name == "Create" and r2.line == 8 and r2.first == 8)
assert(r2.body == '{"name": "Alex"}' and r2.body_line == 11)
assert(f.vars.host.value == "https://api.example.com" and f.vars.host.line == 1)

-- the request at the cursor: the line of ### is that of the request it starts
assert(hf.at(f, 1) == r1 and hf.at(f, 6) == r1)
assert(hf.at(f, 7) == r2 and hf.at(f, 13) == r2)

-- BOM, CRLF; the body keeps its bytes, CR LF and all, but its last end
f = parse("\239\187\191POST http://h/x\r\nX-A: 1\r\n\r\nline1\r\nline2\r\n\r\n")
r1 = f.requests[1]
assert(r1.method == "POST" and r1.url == "http://h/x")
assert(r1.headers[1].value == "1")
assert(r1.body == "line1\r\nline2", r1.body)

-- empty: no request; only comments: none either
assert(#parse("").requests == 0)
assert(#parse("### a\n# nothing\n\n").requests == 0)
assert(select(2, hf.at(parse(""), 1)) == "no request at this line")

-- what does not read
fails("@a = 1\n@a = 2\nGET http://h/\n", 2, "declared twice")
fails("@1a = 1\n", 1, "@name = value")
fails("GET\n", 1, "METHOD URL")
fails("GET http://h/ FTP/1\n", 1, "only a version")
fails("GET http://h/\nnot a header\n", 2, "Name: value")

-- the values: the file first, then the session, the environment by env:
f = parse("@a = A\nGET http://h/{{a}}/{{b}}?k={{env:HOME}}\nX: {{ b }}\n\n{{a}}{{b}}\n")
r1 = f.requests[1]
local out, err = hf.resolve(f, r1, {})
assert(out == nil and err.missing == "b" and err.line == 2, err.message)
out, err = hf.resolve(f, r1, { session = { a = "no", b = "B" } })
assert(out == nil and err.message:find("HOME"), err and err.message)
out = assert(hf.resolve(f, r1, {
    session = { a = "no", b = "B" },
    env = function(name) return name == "HOME" and "/home/u" or nil end,
}))
assert(out.url == "http://h/A/B?k=/home/u", out.url)
assert(out.headers[1].value == "B")
assert(out.body == "AB")
-- once: a value that holds {{...}} is not looked into again
f = parse("@a = {{b}}\n@b = x\nGET http://h/{{a}}\n")
out = assert(hf.resolve(f, f.requests[1], {}))
assert(out.url == "http://h/{{b}}", out.url)
-- secrets are not read yet
f = parse("GET http://h/{{secret:k}}\n")
out, err = hf.resolve(f, f.requests[1], {})
assert(out == nil and err.missing == nil and err.message:find("secret"))

-- Basic: user:password and user password as base64; base64 stays
assert(hf.base64("") == "" and hf.base64("f") == "Zg==" and hf.base64("fo") == "Zm8=")
assert(hf.base64("foo") == "Zm9v" and hf.base64("user:pass") == "dXNlcjpwYXNz")
f = parse("GET http://h/\nAuthorization: Basic user:pass\n" ..
    "### b\nGET http://h/\nAuthorization: basic user pass\n" ..
    "### c\nGET http://h/\nAuthorization: Basic dXNlcjpwYXNz\n" ..
    "### d\nGET http://h/\nAuthorization: Bearer abc\n")
local auth = {}
for i, r in ipairs(f.requests) do
    auth[i] = assert(hf.resolve(f, r, {})).headers[1].value
end
assert(auth[1] == "Basic dXNlcjpwYXNz", auth[1])
assert(auth[2] == "Basic dXNlcjpwYXNz", auth[2])
assert(auth[3] == "Basic dXNlcjpwYXNz", auth[3])
assert(auth[4] == "Bearer abc")

-- directives, files, checks and the values given on
f = parse(table.concat({
    "# @name upload",                                 -- 1
    "# @no-cookie-jar",                               -- 2
    "// @no-redirect",                                -- 3
    "POST http://h/up",                               -- 4
    "Content-Type: multipart/form-data; boundary=B",  -- 5
    "",                                               -- 6
    "--B",                                            -- 7
    "Content-Disposition: form-data; name=f",         -- 8
    "",                                               -- 9
    "< ./{{name}}.bin",                               -- 10
    "--B--",                                          -- 11
    "",                                               -- 12
    "?? status == 200",                               -- 13
    "",                                               -- 14
    ">> token = json $.token",                        -- 15
    "?? json $.ok == true",                           -- 16
}, "\n"))
r1 = f.requests[1]
assert(r1.name == "upload" and r1.directives["no-cookie-jar"] ~= nil)
assert(#r1.checks == 3, #r1.checks)
assert(r1.checks[1].kind == "check" and r1.checks[1].text == "status == 200" and r1.checks[1].line == 13)
assert(r1.checks[2].kind == "give" and r1.checks[2].name == "token" and r1.checks[2].text == "json $.token")
assert(r1.parts ~= nil and #r1.parts == 3, "parts")
assert(r1.parts[2].file == "./{{name}}.bin" and r1.parts[2].line == 10)
local asked
out = assert(hf.resolve(f, r1, {
    session = { name = "a" },
    read_file = function(path, line) asked = path .. ":" .. line; return "\0\1bin" end,
}))
assert(asked == "./a.bin:10", asked)
assert(out.body == "--B\r\nContent-Disposition: form-data; name=f\r\n\r\n\0\1bin\r\n--B--", out.body)
assert(out.cookies == false and out.redirect.follow == false)
-- a file that cannot be read: nothing goes
out, err = hf.resolve(f, r1, { session = { name = "a" }, read_file = function() return nil, "no" end })
assert(out == nil and err.line == 10 and err.message == "no")
-- a body that is a file, and nothing else
f = parse("POST http://h/\n\n< data.json\n")
out = assert(hf.resolve(f, f.requests[1], { read_file = function() return "{}" end }))
assert(out.body == "{}" and out.cookies == true, out.body)
fails("GET http://h/\n\n>> = x\n", 3, ">> name = what")
-- the checks right under the request line, or its headers: no empty line, no body
f = parse("GET http://h/\n?? status == 200\n### b\nGET http://h/\nA: 1\n>> t = json $.t\n")
assert(#f.requests[1].checks == 1 and f.requests[1].body == nil)
assert(#f.requests[2].headers == 1 and f.requests[2].checks[1].name == "t")
-- a header of Digest itself is sent as it is
f = parse('GET http://h/\nAuthorization: Digest username="bob", realm="r", nonce="n"\n')
out = assert(hf.resolve(f, f.requests[1], {}))
assert(out.auth == nil and #out.headers == 1, "a Digest header")

-- secrets: sent, never shown; Digest goes to libcurl
f = parse("GET http://h/?key={{secret:K}}&u={{user}}\nAuthorization: Digest {{user}} {{secret:P}}\n")
local display
out, display = hf.resolve(f, f.requests[1], {
    vars = { user = { value = "bob", secret = false } },
    secret = function(k) return ({ K = "s3cr3t", P = "pw" })[k] end,
})
assert(out.url == "http://h/?key=s3cr3t&u=bob", out.url)
assert(display.url == "http://h/?key={{secret:K}}&u=bob", display.url)
assert(#out.headers == 0 and out.auth.type == "digest" and out.auth.user == "bob" and out.auth.password == "pw")
-- a value of the private file of environments is shown as its name
f = parse("GET http://h/{{tok}}\n")
out, display = hf.resolve(f, f.requests[1], { vars = { tok = { value = "T", secret = true } } })
assert(out.url == "http://h/T" and display.url == "http://h/{{tok}}", display.url)
-- the file before the environment, the environment before the values typed
f = parse("@a = file\nGET http://h/{{a}}/{{b}}\n")
out = assert(hf.resolve(f, f.requests[1], {
    vars = { a = { value = "env" }, b = { value = "env" } }, session = { b = "typed" },
}))
assert(out.url == "http://h/file/env", out.url)
-- a value typed by the user is never saved: the url shown, of the history, has its {{name}}
do
    local typed = parse("GET http://h/{{key}}/items\n")
    local o, shown = hf.resolve(typed, typed.requests[1], { session = { key = "K1" } })
    assert(o.url == "http://h/K1/items" and shown.url == "http://h/{{key}}/items", shown.url)
end
-- a value given on by a request before wins over the file and the environment
out = assert(hf.resolve(f, f.requests[1], {
    vars = { b = { value = "env" } }, given = { a = "given", b = "given" },
}))
assert(out.url == "http://h/given/given", out.url)

-- the checks of a response
local ck = require("checks")
local resp = {
    status = 201, ms = 42.4,
    headers = { { name = "Content-Type", value = "application/json" } },
    body = '{"id": 7, "name": "Al\\u00e9", "items": [{"v": true}, {"v": null}], "s": "a\\"b"}',
}
local function holds(text)
    local ok, why = ck.check(resp, text)
    assert(ok, text .. ": " .. tostring(why))
end
local function fails_check(text, what)
    local ok, why = ck.check(resp, text)
    assert(not ok and tostring(why):find(what, 1, true), text .. ": " .. tostring(why))
end
holds("status == 201")
holds("status >= 200")
holds("status < 300")
holds("duration < 100")
holds("header content-type contains json")
holds("header Content-Type exists")
holds("json $.id == 7")
holds("json $.name == \"Al\195\169\"")
holds("json $.items[0].v == true")
holds("json $.items[1].v == null")
holds("json $.items exists")
holds("json $.s == a\"b")
holds("json $.name matches ^Al")
holds("body contains \"id\"")
fails_check("status == 200", "it is 201")
fails_check("header etag exists", "no header etag")
fails_check("json $.nothing == 1", "no nothing")
fails_check("json $.items[5] exists", "no [5]")
fails_check("status ~ 1", "no operator")
fails_check("json $.name < 3", "not numbers")
assert(ck.give(resp, "json $.id") == "7")
assert(ck.give(resp, "header content-type") == "application/json")
assert(select(2, ck.give({ body = "<x/>", headers = {} }, "json $.a")) == "the body is not JSON")

-- secrets.env and the environments
local env = assert(ck.parse_env(
    "# comment\nA=1\r\nB = two words \n\nC=x=y\nexport D=d\nE=\"q v\"\nF='s'\nexport=1\nG=\"$H\"\n"))
assert(env.A == "1" and env.B == "two words" and env.C == "x=y", env.B)
assert(env.D == "d" and env.E == "q v" and env.F == "s" and env.export == "1", env.E)
assert(env.G == "$H", "nothing is expanded")
assert(select(2, ck.parse_env("A=1\nnot a line\n")).line == 2)
local envs = assert(ck.parse_environments('{"dev": {"host": "h", "port": 80}, "prod": {"host": "p"}}'))
assert(envs.dev.host == "h" and envs.dev.port == "80" and envs.prod.host == "p")
assert(ck.parse_environments("{") == nil)

-- the imports: what comes out reads as a .http file, and the losses are told
local im = require("importers")
local postman = [[{
  "info": {"name": "Shop", "schema": "https://schema.getpostman.com/json/collection/v2.1.0/collection.json"},
  "variable": [{"key": "base", "value": "https://api.shop"}, {"key": "bad-name", "value": "x"}],
  "auth": {"type": "bearer", "bearer": [{"key": "token", "value": "{{tok}}"}]},
  "event": [{"listen": "prerequest", "script": {"exec": ["pm.environment.set('a', 1);"]}}],
  "item": [
    {"name": "Users", "item": [
      {"name": "List", "request": {"method": "GET", "url": {"raw": "{{base}}/users?page=1"},
        "header": [{"key": "Accept", "value": "application/json"}, {"key": "X-Off", "value": "1", "disabled": true}]}},
      {"name": "Create", "event": [{"listen": "test", "script": {"exec": ["pm.test('ok', () => {});"]}}],
        "request": {"method": "POST", "url": "{{base}}/users",
          "body": {"mode": "raw", "raw": "{\"name\": \"Al\"}\n### not a separator", "options": {"raw": {"language": "json"}}}}}
    ]},
    {"name": "Upload", "request": {"method": "POST", "url": "{{base}}/up", "auth": {"type": "basic",
      "basic": [{"key": "username", "value": "u"}, {"key": "password", "value": "p"}]},
      "body": {"mode": "formdata", "formdata": [{"key": "f", "type": "file", "src": "/tmp/a.png"},
        {"key": "t", "value": "v"}]}}},
    {"name": "Form", "request": {"method": "PUT", "url": "{{base}}/f", "auth": {"type": "oauth2"},
      "body": {"mode": "urlencoded", "urlencoded": [{"key": "a", "value": "1"}, {"key": "b", "value": "2"}]}}}
  ]
}]]
local res = assert(im.postman(postman))
assert(res.count == 4, res.count)
local pf = parse(res.http)
assert(#pf.requests == 4)
assert(pf.vars.base.value == "https://api.shop")
local list = pf.requests[1]
assert(list.name == "Users / List" and list.method == "GET" and list.url == "{{base}}/users?page=1")
assert(list.headers[1].value == "Bearer {{tok}}" and list.headers[2].name == "Accept" and #list.headers == 2)
local create = pf.requests[2]
assert(create.method == "POST" and create.headers[2].value == "application/json")
assert(create.body == '{"name": "Al"}\n ### not a separator', create.body)
local up = pf.requests[3]
assert(up.headers[1].value == "Basic u:p" and up.parts ~= nil and up.parts[2].file == "/tmp/a.png")
assert(pf.requests[4].body == "a=1&b=2")
assert(res.scripts:find("pm.environment.set", 1, true) and res.scripts:find("pm.test", 1, true))
local report = table.concat(res.report, "\n")
assert(report:find("bad-name", 1, true) and report:find("oauth2", 1, true) and report:find("2 scripts", 1, true),
    report)
assert(select(2, im.postman('{"item": [], "info": {"schema": "v1.0.0"}}')):find("v2"))
assert(select(2, im.postman("[1]")):find("no item"))

local openapi = [[{
  "openapi": "3.0.1", "info": {"title": "Pets"},
  "servers": [{"url": "https://pets.example/v1/"}],
  "paths": {
    "/pets/{petId}": {
      "parameters": [{"name": "petId", "in": "path"}],
      "get": {"summary": "One pet", "parameters": [{"name": "fields", "in": "query"},
        {"name": "X-Trace", "in": "header"}, {"name": "sid", "in": "cookie"}]},
      "delete": {"operationId": "deletePet"}
    },
    "/pets": {
      "post": {"requestBody": {"content": {"application/json": {"example": {"name": "Rex", "age": 3, "tags": ["a"]}}}}},
      "put": {"requestBody": {"content": {"application/json": {"schema": {"type": "object"}}}}}
    }
  }
}]]
res = assert(im.openapi(openapi))
assert(res.count == 4, res.count)
local of = parse(res.http)
assert(of.vars.baseUrl.value == "https://pets.example/v1")
local post = of.requests[1]
assert(post.method == "PUT" or post.method == "POST")
local by = {}
for _, r in ipairs(of.requests) do
    by[r.method .. " " .. r.url] = r
end
local one = by["GET {{baseUrl}}/pets/{{petId}}?fields={{fields}}"]
assert(one ~= nil and one.name == "One pet" and one.headers[1].value == "{{X_Trace}}", res.http)
assert(by["DELETE {{baseUrl}}/pets/{{petId}}"].name == "deletePet")
local created = by["POST {{baseUrl}}/pets"]
assert(created.body == '{\n  "age": 3,\n  "name": "Rex",\n  "tags": [\n    "a"\n  ]\n}', created.body)
assert(by["PUT {{baseUrl}}/pets"].body == "{}")
report = table.concat(res.report, "\n")
assert(report:find("cookie sid", 1, true) and report:find("PUT /pets: no example", 1, true), report)
assert(select(2, im.openapi("openapi: 3.0.0\n")):find("YAML"))
assert(select(2, im.openapi('{"swagger": "2.0"}')):find("Swagger"))

-- JUnit: a case a request, a failure for its checks, an error when it went wrong
local junit = im.junit("api.http", {
    { line = 2, label = "GET http://h/a", status = 200, ms = 12, verdicts = { { ok = true } } },
    { line = 9, label = "GET http://h/<b>", status = 500, ms = 3,
      verdicts = { { ok = false, line = 11, text = "?? status == 200", why = "it is 500" } } },
    { line = 20, label = "POST http://h/c", error = "connect: refused & gone" },
}, "2026-11-30T10:00:00")
assert(junit:find('<testsuite name="api.http" tests="3" failures="1" errors="1"', 1, true), junit)
assert(junit:find('name="line 9: GET http://h/&lt;b&gt;"', 1, true), junit)
assert(junit:find('<failure message="line 11: ?? status == 200 (it is 500)">', 1, true), junit)
assert(junit:find('<error message="connect: refused &amp; gone"/>', 1, true), junit)

-- the hooks: loaded from a text, the pre one changes the request, the post
-- one checks and gives values; their errors, and one that runs too long
local hk = require("hooks")
local h = assert(hk.load([[
local n = 0
return {
  pre = function(req, ctx)
    n = n + 1
    req.headers[#req.headers + 1] = { name = "X-Sign", value = req.method .. " " .. ctx.name }
    req.url = req.url .. "?n=" .. n
  end,
  post = function(res, ctx)
    ctx.check(res.status == 200, "status is 200")
    ctx.check(res.body:find("ok") == nil, "no ok in the body")
    ctx.set("seen", res.status)
  end,
}
]], "/w/http-hooks.lua"))
local spec = { method = "GET", url = "http://h/a", headers = { { name = "A", value = "1" } } }
assert(hk.pre(h, spec, { name = "list", line = 3 }))
assert(spec.url == "http://h/a?n=1" and #spec.headers == 2 and spec.headers[2].value == "GET list")
local given = {}
local verdicts = hk.post(h, { status = 200, headers = {}, body = "ok", ms = 1 }, { line = 3 },
    function(name, value) given[name] = value end)
assert(#verdicts == 2 and verdicts[1].ok and not verdicts[2].ok and verdicts[2].line == 3)
assert(given.seen == "200")
-- the same in the global rest, as pm in Postman: the request, the response,
-- check and set of the hook that runs, nothing of it after
h = assert(hk.load([[
return {
  pre = function()
    rest.request.url = rest.request.url .. "/" .. rest.name
  end,
  post = function()
    rest.check(rest.response.status == 201, "created")
    rest.set("line", rest.line)
    assert(rest.request == nil)
  end,
}
]], "/w/http-hooks.lua"))
spec = { method = "GET", url = "http://h/a", headers = {} }
assert(hk.pre(h, spec, { name = "list", line = 3 }))
assert(spec.url == "http://h/a/list", spec.url)
given = {}
verdicts = hk.post(h, { status = 201, headers = {}, body = "" }, { line = 4 },
    function(name, value) given[name] = value end)
assert(#verdicts == 1 and verdicts[1].ok and verdicts[1].text == "hook: created")
assert(given.line == "4")
assert(rest == nil)
-- a pre hook that fails stops the request; one that breaks the request too
local bad = assert(hk.load("return { pre = function(req) error('no token') end }", "/w/h.lua"))
local ok, why = hk.pre(bad, { method = "GET", url = "http://h/" }, {})
assert(not ok and why:find("no token"), why)
bad = assert(hk.load("return { pre = function(req) req.url = 7 end }", "/w/h.lua"))
ok, why = hk.pre(bad, { method = "GET", url = "http://h/" }, {})
assert(not ok and why:find("req.url"), why)
-- a post hook that fails is a failed check
bad = assert(hk.load("return { post = function() error('boom') end }", "/w/h.lua"))
verdicts = hk.post(bad, { status = 200, headers = {} }, { line = 9 }, function() end)
assert(#verdicts == 1 and not verdicts[1].ok and verdicts[1].why:find("boom"))
-- a loop is stopped
hk.MAX_INSTRUCTIONS = 100000
bad = assert(hk.load("return { pre = function() while true do end end }", "/w/h.lua"))
ok, why = hk.pre(bad, { method = "GET", url = "http://h/" }, {})
assert(not ok and why:find("too long"), why)
assert(select(2, hk.load("while true do end", "/w/h.lua")):find("too long"))
assert(select(2, hk.load("return 1", "/w/h.lua")):find("no table"))
assert(select(2, hk.load("return { pre = 1 }", "/w/h.lua")):find("not a function"))
assert(select(2, hk.load("return {", "/w/h.lua")) ~= nil)
-- what is trusted: a hash a directory
local t = hk.parse_trust("ab12\t/w\nnot a line\ncd34\t/x y\n")
assert(t["/w"] == "ab12" and t["/x y"] == "cd34")
assert(hk.format_trust(t) == "ab12\t/w\ncd34\t/x y\n")
assert(hk.format_trust({}) == "")

-- a request written back into its block: the directives, the scripts and
-- the headers off of the REST client, the rest of the file as it was
do
    local text = table.concat({
        "### List",                       -- 1
        "# a note",                       -- 2
        "# @no-redirect",                 -- 3
        "# @pre {%",                      -- 4
        "# req.url = req.url .. '?x'",    -- 5
        "# %}",                           -- 6
        "GET https://h/users",            -- 7
        "Accept: */*",                    -- 8
        "#- X-Debug: 1",                  -- 9
        "",                               -- 10
        "### Next",                       -- 11
        "GET https://h/next",             -- 12
        "",
    }, "\n")
    local file = parse(text)
    local r = file.requests[1]
    assert(r.directives["no-redirect"] ~= nil and r.directives.pre == "{%")
    local lines = hf.lines(text)
    local scripts = hf.scripts(lines, r)
    assert(scripts.pre == "req.url = req.url .. '?x'", scripts.pre)
    local off = hf.headers_off(lines, r)
    assert(#off == 1 and off[1].name == "X-Debug" and off[1].value == "1")
    assert(#r.headers == 1)

    r.method = "POST"
    r.directives = { timeout = "30" }
    r.scripts = { post = "ctx.check(res.status == 200, 'ok')" }
    r.headers_off = {}
    r.body = '{"a": 1}'
    r.checks = { { kind = "check", text = "status == 201" } }
    local new = hf.write(text, r)
    assert(new == table.concat({
        "### List",
        "# a note",
        "# @timeout 30",
        "# @post {%",
        "# ctx.check(res.status == 200, 'ok')",
        "# %}",
        "POST https://h/users",
        "Accept: */*",
        "",
        '{"a": 1}',
        "",
        "?? status == 201",
        "",
        "### Next",
        "GET https://h/next",
        "",
    }, "\n"), new)
    local again = parse(new)
    assert(#again.requests == 2 and again.requests[1].method == "POST")
    assert(again.requests[1].directives.timeout == "30")
    assert(hf.scripts(hf.lines(new), again.requests[1]).post == "ctx.check(res.status == 200, 'ok')")
    local spec = hf.resolve(again, again.requests[1], { env = function() return nil end })
    assert(spec.timeout_ms == 30000)

    -- a new request at the end, then gone again
    local added, line = hf.append(new, "Third", "GET", "https://h/3")
    local third = parse(added)
    assert(#third.requests == 3 and third.requests[3].line == line and third.requests[3].name == "Third")
    assert(hf.remove(added, third.requests[3]) == new .. "\n")
end

-- the authorization in the window: Basic user:password is the user and the
-- password; Basic of base64 already, or of a {{value}}, a header as it is
do
    local ui = require("ui")
    local function auth_of(value)
        local text = "GET http://h/\nAuthorization: " .. value .. "\n"
        local file = parse(text)
        file.text, file.path = text, "/w/a.http"
        return ui.to_ui(file, file.requests[1], "1:1")
    end
    local u = auth_of("Basic ann:secret")
    assert(u.auth_type == "basic" and u.auth_1 == "ann" and u.auth_2 == "secret")
    u = auth_of("Basic ann secret")
    assert(u.auth_type == "basic" and u.auth_1 == "ann" and u.auth_2 == "secret")
    for _, value in ipairs({ "Basic YW5uOnNlY3JldA==", "Basic {{token}}" }) do
        u = auth_of(value)
        assert(u.auth_type == "none", value)
        local kept = false
        for _, h in ipairs(u.headers) do
            kept = kept or (h.name == "Authorization" and h.value == value)
        end
        assert(kept, value)
    end
end

-- a password masked: "enc:" and base64, back by the same salt only
do
    local enc = mc.util.password_encode("s3cr:t", "rest")
    assert(enc:match("^enc:[%w+/=]+$") and not enc:find("s3cr", 1, true), enc)
    assert(mc.util.password_decode(enc, "rest") == "s3cr:t")
    assert(mc.util.password_decode(enc, "sftp") ~= "s3cr:t")
    assert(mc.util.password_decode("plain", "rest") == "plain")
    assert(mc.util.password_encode("", "rest") == nil)
    -- the name offered for it: the host and what it is
    local ui = require("ui")
    assert(ui.secret_name("https://api.github.com/user", "bearer") == "API_GITHUB_COM_TOKEN")
    assert(ui.secret_name("{{base}}/user", "basic") == "API_PASSWORD")
    assert(ui.secret_name("http://127.0.0.1:8080/", "apikey") == "API_KEY")
end

-- Commands copied from browsers, and options joined as curl accepts them.
local curl = require("curl")
local req, lost = curl.parse([=[curl 'https://example.test/api' \
  -H 'accept: application/json' \
  -H "x-note: a\"b" \
  --data-raw $'one\ntwo\x21' --compressed]=])
assert(req and #lost == 0)
assert(req.method == "POST" and req.body == "one\ntwo!")
assert(req.headers[2].value == 'a"b')

req, lost = curl.parse([=[curl -sSL \ -XPOST https://example.test -d a=1 -d b=2]=])
assert(req and #lost == 0 and req.method == "POST" and req.body == "a=1&b=2")

req, lost = curl.parse("curl --compressed -H 'User-Agent: Firefox' -H 'Accept: */*' https://example.test")
assert(req and #lost == 0 and req.method == "GET" and req.headers[1].value == "Firefox")

req = assert(curl.parse("curl -G 'https://example.test?a=1' --data-urlencode 'b=x y'"))
assert(req.url == "https://example.test?a=1&b=x%20y" and req.method == "GET")

req = assert(curl.parse("curl https://example.test -F 'doc=@./test.bin;type=application/octet-stream'"))
assert(req.body:find("< ./test.bin", 1, true))
assert(req.body:find('filename="test.bin"', 1, true))

req = assert(curl.parse([=[curl -u 'user:pass' --json '{"a":1}' https://example.test]=]))
assert(req.headers[1].value == "Basic user:pass")
assert(req.headers[2].value == "application/json" and req.body == '{"a":1}')

assert(assert(curl.parse("curl -I https://example.test")).method == "HEAD")
req = assert(curl.parse("curl -T sample.bin https://example.test"))
assert(req.method == "PUT" and req.body == "< sample.bin")

req, lost = curl.parse("curl -b cookies.txt https://example.test")
assert(req and #lost == 1 and lost[1] == "-b cookies.txt")
assert(curl.parse("curl 'https://example.test") == nil)
assert(curl.parse("curl --unknown value https://example.test") == nil)

local command = assert(curl.format({
    method = "PATCH", url = "https://example.test?a=1&b=2",
    headers = { { name = "Content-Type", value = "text/plain" } },
    body = "it's a body\nwith another line",
}))
req, lost = curl.parse(command)
assert(req and #lost == 0 and req.method == "PATCH")
assert(req.url == "https://example.test?a=1&b=2" and req.body == "it's a body\nwith another line")
assert(req.headers[1].value == "text/plain")
assert(req.directives["no-redirect"] == nil)

req = assert(curl.parse(assert(curl.format({
    method = "POST", url = "https://example.test", headers = {},
    body = "plain", redirect = { follow = false },
}))))
assert(req.directives["no-redirect"] == "" and #req.headers == 0 and req.body == "plain")

local appended, line = hf.append("GET /first\r\n", "Second", "GET", "/second")
assert(appended == "GET /first\r\n\r\n### Second\r\nGET /second\r\n")
assert(parse(appended).requests[2].line == line)

local duplicates = parse("### Same\nGET /a\n\n### Same\nGET /a\n\n### Same\nPOST /a\n")
assert(hf.unique_index(duplicates, duplicates.requests[1]) == nil)
assert(hf.unique_index(duplicates, duplicates.requests[2]) == nil)
assert(hf.unique_index(duplicates, duplicates.requests[3]) == 3)
assert(hf.unique_index(duplicates, { name = "Other", method = "GET", url = "/a" }) == nil)

do
    local text = "POST /a\r\n# First\r\nX-One: yes\r\n  // Keep this\r\n"
        .. "X-Two: no\r\n# Last\r\n\r\nBody\r\n"
    local request = parse(text).requests[1]
    request.headers[2].value = "yes"
    assert(hf.write(text, request) == text:gsub("X%-Two: no", "X-Two: yes"))
end

do
    local ui = require("ui")
    local request = ui.from_ui({
        url = "https://example.test/path#top",
        params = { { true, "a b", "x&y" }, { true, "from", "{{name}}" } },
        body_mode = "form",
        form = { { true, "a&b", "x+=y" }, { true, "escaped", "%2F" } },
    })
    assert(request.url == "https://example.test/path?a%20b=x%26y&from={{name}}#top")
    assert(request.body == "a%26b=x%2B%3Dy&escaped=%2F")
end

do
    local ui = require("ui")
    local text = 'GET https://example.test\nAuthorization: Digest user {{secret:PASS}}\n'
    local file = parse(text)
    local spec = assert(hf.resolve(file, file.requests[1], {
        secret = function() return "=part one,two" end,
    }))
    assert(spec.auth.user == "user" and spec.auth.password == "=part one,two" and #spec.headers == 0)
    local raw = 'Digest username="user", realm="test"'
    text = "GET https://example.test\nAuthorization: " .. raw .. "\n"
    file = parse(text)
    spec = assert(hf.resolve(file, file.requests[1]))
    assert(spec.auth == nil and spec.headers[1].value == raw)
    local fields = ui.to_ui({ text = text, path = "/a.http" }, file.requests[1], "1:1")
    assert(fields.auth_type == "none" and fields.headers[1].value == raw)
end

do
    local imported = assert(im.postman([[
        {"item":[{"name":"Raw","request":{"url":"https://example.test",
          "header":[{"key":"content-type","value":"application/vnd.example+json"}],
          "body":{"mode":"raw","raw":"{}","options":{"raw":{"language":"json"}}}}},
        {"name":"Multipart","request":{"url":"https://example.test",
          "header":[{"key":"Content-Type","value":"multipart/form-data; boundary=old"}],
          "body":{"mode":"formdata","formdata":[{"key":"field","value":"value"}]}}}]}
    ]]))
    local file = parse(imported.http)
    assert(#file.requests[1].headers == 1)
    assert(file.requests[1].headers[1].value == "application/vnd.example+json")
    assert(#file.requests[2].headers == 1)
    assert(file.requests[2].headers[1].value == "multipart/form-data; boundary=BOUNDARY")
end

do
    local response = { body = '{"id":922337203685477580801,"decimal":1.00000000000000000001}' }
    assert(ck.give(response, "json $.id") == "922337203685477580801")
    assert(ck.check(response, "json $.id > 922337203685477580800"))
    assert(not ck.check(response, "json $.id == 922337203685477580800"))
    assert(ck.check(response, "json $.id == 9.22337203685477580801e20"))
    assert(ck.check(response, "json $.decimal > 1"))
end
