-- REST client: F5 in a .http file sends the request under the cursor, its
-- text as the window has it, saved or not; the response comes in a window of
-- the viewer at the right.  F5 while it runs cancels it, Shift-F5 shows the
-- response another way: formatted, raw, the head only.  The transfer is the
-- http plugin's, in a thread of its own: the editor goes on meanwhile.
--
-- The values of {{name}}: the variables of the file, those of the
-- environment chosen in http-client.env.json and http-client.private.env.json
-- beside the file, then the values asked of the user, once, kept for the
-- session and never written anywhere.  {{env:NAME}} is a variable of the
-- process, {{secret:NAME}} one of secrets.env (or .env) beside the file,
-- read only when it is the user's alone; the secrets are never shown.
-- "Authorization: Basic user:password" goes as base64, "Digest user
-- password" is answered by libcurl.  "< path" in a body sends a file of the
-- directory of the .http file; one elsewhere is asked for.
--
-- "?? status == 200" at the end of a request checks its response, ">> token
-- = json $.token" gives a value to the requests after it.  Command > Run
-- HTTP requests sends those of the file one after the other and tells how
-- their checks went, and Save HTTP run as JUnit... writes that report for a
-- CI.  The requests sent are kept in a history: no bodies, no queries, no
-- secrets.  Import Postman collection... and Import OpenAPI description...
-- make a .http file of those, and tell what could not go into it.
--
-- http-hooks.lua beside the file, once the user has read and trusted it,
-- runs before each request and after its response (lib/hooks.lua tells
-- how); a change of it asks again.

local httpfile = require("httpfile")
local checks = require("checks")
local importers = require("importers")
local hooks = require("hooks")
local ui = require("ui")
local curl = require("curl")

local http = mc.service("http")
local rest_ui = mc.service("rest-ui")
local viewer = mc.service("viewer")

local json_ok, jsonparse = pcall(require, "jsonparse")
local jsonview_ok, jsonview = pcall(require, "jsonview")
local xml_ok, xmlparse = pcall(require, "xmlparse")
local xmlview_ok, xmlview = pcall(require, "xmlview")

local TITLE = "REST"
local MAX_BODY = 16 * 1024 * 1024
local CHUNK = 64 * 1024
local MAX_ASKED = 16      -- the values asked for one request, at most
local HISTORY_MAX = 500   -- the lines of the history kept

-- The ways to show a response, in the order Shift-F5 goes through them.
local VIEWS = { "formatted", "raw", "head" }

local session = nil   -- the token of our session of the service
local current = nil   -- { id, label, dir, request, path }: the request that runs
local shown = nil     -- { id, label, dir, result, body, verdicts }: the response in the window
local view = 1        -- the index in VIEWS
local window = nil    -- the id of the window of the viewer with the response
local report = nil    -- the id of the window of the report of a run
local values = {}     -- the values the user gave for {{name}}
local given = {}      -- the values given on by ">> name = ..." of the requests before
local environment = nil  -- the name of the environment chosen
local environment_dir = nil  -- where it was chosen
local allowed = {}    -- the files out of their directory the user let go, by real path
local warned = {}     -- the files of secrets told to be in git
local run = nil       -- { queue, file, dir, path, results }: the requests of a file, in turn
local last_run = nil  -- the run that ended last, for its report in JUnit
local history_file = nil
local trust_file = nil  -- the hooks trusted: their hash and directory
local loaded_hooks = {} -- the hooks loaded, by the hash of their file

------------------------------------------------------------------------

local function is_http_file(path)
    return path ~= nil and (path:match("%.http$") or path:match("%.rest$")) ~= nil
end

local function open_session()
    if session ~= nil then
        return session
    end
    local r, err = http:call("open_session", {})
    if r == nil then
        return nil, err
    end
    session = r.session
    return session
end

local function release(id)
    if session ~= nil and id ~= nil then
        http:call("release", { session = session, id = id })
    end
end

-- The text as a terminal may show it: the bytes of control as \xNN, the ends
-- of the lines LF.  nil when it is not UTF-8, or holds a zero: bytes.
local function clean(text)
    if text:find("\0", 1, true) ~= nil or utf8.len(text) == nil then
        return nil
    end
    text = text:gsub("\r\n", "\n")
    text = text:gsub("[\1-\8\11-\31\127]", function(c)
        return string.format("\\x%02X", c:byte())
    end)
    -- C1, which some terminals act on as ESC [
    text = text:gsub("\194([\128-\159])", function(c)
        return string.format("\\x%02X", c:byte())
    end)
    return text
end

local function header_of(result, name)
    for _, h in ipairs(result.headers or {}) do
        if h.name:lower() == name then
            return h.value
        end
    end
    return nil
end

local function read_body(id, size)
    local parts = {}
    local offset = 0
    while offset < size and offset < MAX_BODY do
        local r, err = http:call("read_body", {
            session = session, id = id, offset = offset, length = CHUNK,
        })
        if r == nil then
            return nil, err
        end
        if #r.data == 0 then
            break
        end
        parts[#parts + 1] = r.data
        offset = offset + #r.data
        if r.eof then
            break
        end
    end
    return table.concat(parts)
end


------------------------------------------------------------------------
-- The files beside a .http file

local function shell_quote(s)
    return "'" .. s:gsub("'", "'\\''") .. "'"
end

-- A file of secrets in git is told of once: .gitignore does not take it out
local function warn_if_tracked(dir, name)
    local path = dir .. "/" .. name
    if warned[path] or mc.process == nil then
        return
    end
    warned[path] = true
    local r = mc.process.run {
        command = "git -C " .. shell_quote(dir) .. " ls-files --error-unmatch -- "
            .. shell_quote(name) .. " >/dev/null 2>&1",
        max_output = 1024,
    }
    if r ~= nil and r.exit_code == 0 then
        mc.ui.message(TITLE, path .. " is in git: its secrets go with every push.\n"
            .. "git rm --cached it, and keep it in .gitignore.")
    end
end

-- A file of the user's alone: its text, nil when it is not there, or nil and why
local function read_private(dir, name)
    local r, err = http:call("read_private", { path = dir .. "/" .. name })
    if r == nil then
        if tostring(err):match("^missing") then
            return nil
        end
        return nil, tostring(err)
    end
    warn_if_tracked(dir, name)
    return r.data
end

local function read_text(path)
    local f = io.open(path, "rb")
    if f == nil then
        return nil
    end
    local text = f:read("a")
    f:close()
    return text
end

-- The salt of the values masked in secrets.env, "enc:...": the same as
-- the plugins of mcommander mask the passwords they keep
local SECRET_SALT = "rest"

-- The secrets of secrets.env, or .env: { KEY = value }, a value "enc:..."
-- unmasked, or nil and why; the name of the file and its text after them
local function secrets_of(dir)
    for _, name in ipairs({ "secrets.env", ".env" }) do
        local text, err = read_private(dir, name)
        if err ~= nil then
            return nil, err
        end
        if text ~= nil then
            local values_of, perr = checks.parse_env(text)
            if values_of == nil then
                return nil, string.format("%s/%s, line %d: %s", dir, name, perr.line, perr.message)
            end
            for key, value in pairs(values_of) do
                values_of[key] = mc.util.password_decode(value, SECRET_SALT)
            end
            return values_of, nil, name, text
        end
    end
    return {}, nil, "secrets.env", ""
end

-- A value typed in the window, a token, a password, kept in secrets.env
-- beside the file, masked, and not in the .http file: the name of it there,
-- to be written as {{secret:NAME}}; nil when the user keeps the value in
-- the file, false when the save is cancelled.  A value there already under
-- some name is that name, asked of nobody.
local function keep_secret(dir, value, name)
    local secrets, err, file, text = secrets_of(dir)
    if secrets == nil then
        mc.ui.message(TITLE, err)
        return false
    end
    for key, v in pairs(secrets) do
        if v == value then
            return key
        end
    end
    local why = nil
    while true do
        local controls = {
            { type = "label", text = "The value goes into " .. file .. " beside the file, masked," },
            { type = "label", text = "and the request has {{secret:NAME}} in its place.  NAME:" },
            { id = "name", type = "input", value = name, expand_x = true },
        }
        if why ~= nil then
            table.insert(controls, 1, { type = "label", text = why })
        end
        controls[#controls + 1] = { type = "hbox", expand_x = true, controls = {
            { type = "spacer", expand_x = true },
            { id = "ok", type = "button", label = "&Secret", default = true },
            { id = "plain", type = "button", label = "In the &file" },
            { id = "cancel", type = "button", label = "&Cancel", cancel = true },
        } }
        local r = mc.ui.dialog { title = TITLE, width = 66, controls = controls }
        if r == nil or r.button == "cancel" then
            return false
        end
        if r.button == "plain" then
            return nil
        end
        name = r.values.name or ""
        if not name:match("^[%a_][%w_]*$") then
            why = "A NAME is letters, digits and _, not a digit first."
        elseif secrets[name] ~= nil then
            why = name .. " is in " .. file .. " already, with another value."
        else
            break
        end
    end
    if text ~= "" and not text:match("\n$") then
        text = text .. "\n"
    end
    text = text .. name .. "=" .. mc.util.password_encode(value, SECRET_SALT) .. "\n"
    local _, werr = http:call("write_private", { path = dir .. "/" .. file, data = text })
    if werr ~= nil then
        mc.ui.message(TITLE, tostring(werr))
        return false
    end
    warn_if_tracked(dir, file)
    return name
end

-- The environments beside the file: { name = { var = { value, secret } } }, or nil and why
local function environments_of(dir)
    local all = {}
    local function merge(text, file, secret)
        local envs, err = checks.parse_environments(text)
        if envs == nil then
            return nil, file .. ": " .. err
        end
        for name, vars in pairs(envs) do
            all[name] = all[name] or {}
            for var, value in pairs(vars) do
                all[name][var] = { value = value, secret = secret }
            end
        end
        return true
    end
    local text = read_text(dir .. "/http-client.env.json")
    if text ~= nil then
        local ok, err = merge(text, "http-client.env.json", false)
        if not ok then
            return nil, err
        end
    end
    local private, err = read_private(dir, "http-client.private.env.json")
    if err ~= nil then
        return nil, err
    end
    if private ~= nil then
        local ok, merr = merge(private, "http-client.private.env.json", true)
        if not ok then
            return nil, merr
        end
    end
    return all
end

-- The bytes of a "< path" line: a file of the directory, or one the user lets go
local function file_reader(dir)
    return function(path, line)
        local full = path:sub(1, 1) == "/" and path or (dir .. "/" .. path)
        local info, err = http:call("file_info", { path = full, root = dir })
        if info == nil then
            return nil, tostring(err)
        end
        if info.size > MAX_BODY then
            return nil, string.format("%s is larger than %d bytes", path, MAX_BODY)
        end
        if not info.inside and not allowed[info.real] then
            local r = mc.ui.dialog {
                title = TITLE,
                controls = {
                    { type = "label", text = string.format("Line %d sends %s,", line, info.real) },
                    { type = "label", text = "a file out of the directory of the requests. Send it?" },
                    { type = "hbox", expand_x = true, controls = {
                        { type = "spacer", expand_x = true },
                        { id = "send", type = "button", label = "&Send" },
                        { id = "no", type = "button", label = "&Cancel", default = true, cancel = true },
                    } },
                },
            }
            if r == nil or r.button ~= "send" then
                return nil, "not sent: " .. info.real
            end
            allowed[info.real] = true
        end
        local bytes = read_text(info.real)
        if bytes == nil then
            return nil, "cannot read " .. info.real
        end
        return bytes
    end
end

------------------------------------------------------------------------
-- The history: a line a request, tab between the fields

local function history_add(entry)
    if history_file == nil then
        return
    end
    local f = io.open(history_file, "a")
    if f == nil then
        return
    end
    f:write(table.concat(entry, "\t"), "\n")
    f:close()
    -- now and then the oldest go
    local text = read_text(history_file) or ""
    local lines = {}
    for line in text:gmatch("[^\n]+") do
        lines[#lines + 1] = line
    end
    if #lines > HISTORY_MAX + HISTORY_MAX // 5 then
        f = io.open(history_file, "w")
        if f ~= nil then
            f:write(table.concat(lines, "\n", #lines - HISTORY_MAX + 1), "\n")
            f:close()
        end
    end
end

-- A URL without its query, as the history keeps it
local function without_query(url)
    local bare, rest = url:match("^([^?#]*)(.*)$")
    if rest ~= "" then
        return bare .. "?..."
    end
    return bare
end

------------------------------------------------------------------------
-- The checks of a response

-- The verdicts of the checks of a request: { { line, text, ok, why } },
-- and the values it gives on, put among the values
local function judge(request, result, body)
    local verdicts = {}
    if request == nil or #request.checks == 0 or result.state ~= "complete" then
        return verdicts
    end
    local response = { status = result.status, headers = result.headers,
                       body = body, ms = result.total_ms or 0 }
    for _, c in ipairs(request.checks) do
        if c.kind == "check" then
            local ok, why = checks.check(response, c.text)
            verdicts[#verdicts + 1] = { line = c.line, text = "?? " .. c.text, ok = ok, why = why }
        else
            local value, why = checks.give(response, c.text)
            if value ~= nil then
                given[c.name] = value
            end
            verdicts[#verdicts + 1] = { line = c.line, text = ">> " .. c.name .. " = " .. c.text,
                                        ok = value ~= nil, why = why }
        end
    end
    return verdicts
end

local function verdict_lines(verdicts, lines)
    if #verdicts == 0 then
        return
    end
    local failed = 0
    for _, v in ipairs(verdicts) do
        if not v.ok then
            failed = failed + 1
        end
    end
    lines[#lines + 1] = string.format("Checks: %d passed, %d failed", #verdicts - failed, failed)
    for _, v in ipairs(verdicts) do
        lines[#lines + 1] = string.format("  %s  line %d: %s%s", v.ok and "ok  " or "FAIL", v.line,
            v.text, v.ok and "" or ("  (" .. tostring(v.why) .. ")"))
    end
    lines[#lines + 1] = ""
end

------------------------------------------------------------------------
-- The window of the response

local function window_width()
    if window ~= nil then
        local info = viewer:call("info", { id = window })
        if info ~= nil and info.cols ~= nil then
            return info.cols
        end
    end
    return 80
end

local function text_lines(text)
    local lines = {}
    for line in (text .. "\n"):gmatch("(.-)\n") do
        lines[#lines + 1] = line
    end
    if lines[#lines] == "" then
        lines[#lines] = nil
    end
    return lines
end

-- The body as lines to show: JSON and XML drawn as the Preview draws them
-- when formatted, else the text as it is; bytes only counted.
local function body_lines(result, body, formatted)
    local text = clean(body)
    if text == nil then
        return { string.format("(%d bytes, not text: not shown; save them)", #body) }
    end
    if formatted then
        local ctype = (header_of(result, "content-type") or ""):lower()
        local looks_json = ctype:find("json", 1, true) ~= nil or text:match("^%s*[%[{]") ~= nil
        local looks_xml = ctype:find("xml", 1, true) ~= nil or text:match("^%s*<[?%a]") ~= nil
        if looks_json and json_ok and jsonview_ok then
            local roots = jsonparse.parse(text)
            if roots ~= nil then
                return jsonview.view(roots, { width = window_width() }).lines
            end
        elseif looks_xml and xml_ok and xmlview_ok then
            local nodes = xmlparse.parse(text)
            if nodes ~= nil then
                return xmlview.view(nodes, { width = window_width() }).lines
            end
        end
    end
    return text_lines(text)
end

local function show(title, lines)
    local text = table.concat(lines, "\n") .. "\n"
    if window ~= nil then
        local ok = viewer:call("set_text", { id = window, text = text })
        if ok ~= nil then
            viewer:call("set_title", { id = window, title = title })
            viewer:call("scroll_to", { id = window, line = 0 })
            return
        end
        window = nil
    end
    local r, err = viewer:call("open", {
        title = title, text = text, place = "right", size = 50, focus = false,
    })
    if r == nil then
        mc.ui.message(TITLE, "No window for the response: " .. tostring(err))
        return
    end
    window = r.id
end

local function version_text(version)
    if version == nil or version == 0 then
        return "?"
    elseif version == 20 then
        return "2"
    elseif version == 30 then
        return "3"
    end
    return string.format("%d.%d", version // 10, version % 10)
end

-- The response in the window, the way VIEWS[view] says.
local function render()
    if shown == nil then
        return
    end
    local result, body = shown.result, shown.body
    local how = VIEWS[view]
    local lines = {}
    local title
    local ms = math.floor((result.total_ms or 0) + 0.5)

    if result.state == "complete" then
        lines[1] = string.format("HTTP/%s %d    %d ms    %d bytes",
            version_text(result.http_version), result.status, ms, result.body_size)
        title = string.format("Response: %d / %d ms", result.status, ms)
    elseif result.state == "cancelled" then
        lines[1] = "Cancelled"
        title = "Response: cancelled"
    else
        lines[1] = string.format("Error (%s): %s", result.error_kind or "?",
            result.error or "")
        title = "Response: " .. (result.error_kind or "error")
    end
    if how ~= "formatted" then
        title = title .. " [" .. how .. "]"
    end
    lines[#lines + 1] = shown.label
    -- the redirects followed, and where the last one went
    -- the URLs of the plugin are the real ones: one with a secret is not shown
    for _, hop in ipairs(result.trace or {}) do
        lines[#lines + 1] = string.format("  %d  %s %s", hop.status, hop.method,
            shown.masked and "(a URL with a secret)" or hop.url)
    end
    if (result.redirects or 0) > 0 and result.url ~= nil and not shown.masked then
        lines[#lines + 1] = "  ->  " .. result.url
    end
    lines[#lines + 1] = ""
    -- the checks apart from the response they judge
    verdict_lines(shown.verdicts or {}, lines)

    -- a response came, whole or not: a redirect not followed is read too
    if result.state ~= "cancelled" and (result.status or 0) > 0 then
        if result.state ~= "complete" then
            lines[#lines + 1] = string.format("HTTP/%s %d",
                version_text(result.http_version), result.status)
        end
        for _, h in ipairs(result.headers or {}) do
            lines[#lines + 1] = h.name .. ": " .. h.value
        end
        if how ~= "head" then
            lines[#lines + 1] = ""
            if body == nil then
                lines[#lines + 1] = "(the body cannot be read: " .. tostring(shown.error) .. ")"
            else
                for _, line in ipairs(body_lines(result, body, how == "formatted")) do
                    lines[#lines + 1] = line
                end
                if result.body_size > MAX_BODY then
                    lines[#lines + 1] = "(cut at " .. MAX_BODY .. " bytes: save it to read all)"
                end
            end
        end
        if #(result.trailers or {}) > 0 then
            lines[#lines + 1] = ""
            for _, h in ipairs(result.trailers) do
                lines[#lines + 1] = h.name .. ": " .. h.value
            end
        end
    end
    show(title, lines)
end

------------------------------------------------------------------------

------------------------------------------------------------------------
-- Sending

-- A value for {{name}}, asked of the user; nil when the user does not give one.
local function ask_value(name, line)
    local r = mc.ui.dialog {
        title = TITLE,
        width = 60,
        controls = {
            { type = "label", text = string.format("A value for {{%s}} (line %d),", name, line) },
            { type = "label", text = "kept until the editor ends, never saved:" },
            { id = "value", type = "input", value = "", expand_x = true },
            { type = "hbox", expand_x = true, controls = {
                { type = "spacer", expand_x = true },
                { id = "ok", type = "button", label = "&OK", default = true },
                { id = "cancel", type = "button", label = "&Cancel", cancel = true },
            } },
        },
    }
    if r == nil or r.button ~= "ok" then
        return nil
    end
    return r.values.value
end

-- The arguments of start for a request of a file, asking for what is
-- missing; nil and the message to show when it cannot go.  opts for a command
-- of curl: raw_auth, and mask for the secrets as their {{names}}
local function prepare(file, request, dir, path, opts)
    opts = opts or {}
    local secrets, serr = nil, nil
    local function secret(key)
        if opts.mask then
            return "{{secret:" .. key .. "}}"
        end
        if secrets == nil and serr == nil then
            secrets, serr = secrets_of(dir)
        end
        if secrets == nil then
            return nil, serr
        end
        if secrets[key] == nil then
            return nil, "no " .. key .. " in secrets.env beside the file"
        end
        return secrets[key]
    end
    local vars = {}
    if environment ~= nil then
        local envs, eerr = environments_of(dir)
        if envs == nil then
            return nil, eerr
        end
        vars = envs[environment]
        if vars == nil and environment_dir ~= nil and environment_dir ~= dir and path ~= nil then
            local location = http:call("file_info", { path = path, root = environment_dir })
            if location ~= nil and location.inside then
                envs, eerr = environments_of(environment_dir)
                if envs == nil then
                    return nil, eerr
                end
                vars = envs[environment]
            end
        end
        if vars == nil then
            return nil, "no environment " .. environment .. " beside the file"
        end
    end
    local typed = values
    local env = os.getenv
    if opts.mask then
        local shown_vars = {}
        for name, v in pairs(vars) do
            shown_vars[name] = v.secret and { value = "{{" .. name .. "}}" } or v
        end
        vars = shown_vars
        typed = setmetatable({}, { __index = function(_, name) return "{{" .. name .. "}}" end })
        env = function(name) return "{{env:" .. name .. "}}" end
    end

    local spec, display, rerr
    for _ = 1, MAX_ASKED do
        spec, display = httpfile.resolve(file, request, {
            session = typed, given = given, vars = vars, env = env, secret = secret,
            read_file = file_reader(dir), raw_auth = opts.raw_auth,
        })
        if spec ~= nil then
            return spec, display
        end
        rerr = display
        if rerr.missing == nil then
            break
        end
        local value = ask_value(rerr.missing, rerr.line)
        if value == nil then
            return nil, nil
        end
        values[rerr.missing] = value
    end
    return nil, string.format("Line %d: %s", rerr.line, rerr.message)
end

------------------------------------------------------------------------
-- The hooks beside the file

-- The file of hooks of a directory: { path, real_dir, text, hash }, nil when there is none.
-- The text is read once: what is hashed is what is shown and what runs.
local function hooks_file(dir)
    local info = http:call("file_info", { path = dir .. "/" .. hooks.FILE, root = dir })
    if info == nil then
        return nil
    end
    local text = read_text(info.real)
    if text == nil then
        return nil, "cannot read " .. info.real
    end
    local sum, err = http:call("file_hash", { data = text })
    if sum == nil then
        return nil, tostring(err)
    end
    return { path = info.real, real_dir = info.real:match("^(.*)/[^/]*$"), text = text,
             hash = sum.sha256 }
end

local function trusted()
    return hooks.parse_trust(trust_file ~= nil and read_text(trust_file) or "")
end

-- The hooks of a directory: nil when it has none; nil and why when they may not run
local function hooks_of(dir)
    local f, err = hooks_file(dir)
    if f == nil then
        return nil, err
    end
    if trusted()[f.real_dir] ~= f.hash then
        return nil, f.path .. " is not trusted, or has changed since:\n"
            .. "read it, then HTTP > Trust hooks...; nothing of it runs before"
    end
    if loaded_hooks[f.hash] == nil then
        local h, lerr = hooks.load(f.text, f.path)
        if h == nil then
            return nil, lerr
        end
        loaded_hooks[f.hash] = h
    end
    return loaded_hooks[f.hash]
end

-- The hooks of the directory and those of the request, one after the other
local function both_hooks(a, b)
    if a == nil or b == nil then
        return a or b
    end
    return {
        pre = function(req, ctx)
            if a.pre ~= nil then a.pre(req, ctx) end
            if b.pre ~= nil then b.pre(req, ctx) end
        end,
        post = function(res, ctx)
            if a.post ~= nil then a.post(res, ctx) end
            if b.post ~= nil then b.post(res, ctx) end
        end,
    }
end

-- Start a request; the table that waits for its end, or nil and the message.
-- extra: the hooks of the scripts of the request, trusted already
-- A request of GraphQL, "# @graphql": its body, the query and after an
-- empty line the variables, goes as the JSON of GraphQL, however it is sent
local function graphql_request(request)
    if request.directives == nil or request.directives.graphql == nil or request.body == nil then
        return request
    end
    local copy = {}
    for k, v in pairs(request) do
        copy[k] = v
    end
    local q, v = request.body:match("^(.-)\r?\n%s*\r?\n(.*)$")
    copy.body = ui.graphql_body(q or request.body, v)
    copy.parts = nil
    return copy
end

local function start(file, request, dir, path, extra)
    request = graphql_request(request)
    local spec, display = prepare(file, request, dir, path)
    if spec == nil then
        return nil, display
    end
    local h, herr = hooks_of(dir)
    if herr ~= nil then
        return nil, herr
    end
    h = both_hooks(h, extra)
    local ctx = { name = request.name, line = request.line }
    local url = spec.url
    local ok, perr = hooks.pre(h, spec, ctx)
    if not ok then
        return nil, string.format("Line %d: %s", request.line, perr)
    end
    if spec.url ~= url then
        display = { url = without_query(spec.url) .. "  (by the pre hook)" }
    end
    local token, serr = open_session()
    if token == nil then
        return nil, "The http plugin: " .. tostring(serr)
    end
    spec.session = token
    local r, err = http:call("start", spec)
    if r == nil then
        return nil, tostring(err)
    end
    return {
        id = r.id, label = request.method .. " " .. display.url, dir = dir,
        request = request, path = path, display = display, hooks = h, ctx = ctx,
    }
end

local function dir_of(path)
    return path ~= nil and path:match("^(.*)/[^/]*$") or (os.getenv("PWD") or ".")
end

-- The file of a .http window, read; nil when it does not read, told
local function read_file_of(editor)
    local text, err = editor:text()
    if text == nil then
        mc.ui.message(TITLE, tostring(err))
        return nil
    end
    local file, perr = httpfile.parse(text)
    if file == nil then
        mc.ui.message(TITLE, string.format("Line %d: %s", perr.line, perr.message))
        return nil
    end
    return file
end

-- The scripts of the requests, made below
local request_hooks, script_code, trust_scripts, load_scripts

local function send(editor)
    local file = read_file_of(editor)
    if file == nil then
        return
    end
    local line = editor:cursor()
    local request, aerr = httpfile.at(file, line)
    if request == nil then
        mc.ui.status(TITLE .. ": " .. aerr)
        return
    end
    local path = editor:path()
    -- a file of the REST client: the request in its window, its scripts run, the response in
    -- its windows, not in one of its own
    local of_ui = ui.select_at(path, line)
    if of_ui == nil then
        return
    end
    local extra
    if of_ui then
        local herr
        extra, herr = request_hooks(path, request,
            httpfile.scripts(httpfile.lines(editor:text() or ""), request))
        if herr ~= nil then
            mc.ui.message(TITLE, herr)
            return
        end
    end
    local started, err = start(file, request, dir_of(path), path, extra)
    if started == nil then
        if err ~= nil then
            mc.ui.message(TITLE, err)
        end
        return
    end
    started.ui = of_ui
    current = started
    if of_ui then
        ui.busy(true)
    end
    mc.ui.status(TITLE .. ": " .. current.label .. "    F5 cancels")
end

------------------------------------------------------------------------
-- A run of the requests of a file

local function show_report()
    local lines = {}
    local passed, failed, errors = 0, 0, 0
    for _, r in ipairs(run.results) do
        local verdicts_failed = 0
        for _, v in ipairs(r.verdicts or {}) do
            if not v.ok then
                verdicts_failed = verdicts_failed + 1
            end
        end
        local state
        if r.error ~= nil then
            state = "ERROR"
            errors = errors + 1
        elseif verdicts_failed > 0 then
            state = "FAIL "
            failed = failed + 1
        else
            state = "ok   "
            passed = passed + 1
        end
        lines[#lines + 1] = string.format("%s line %d: %s%s", state, r.line, r.label,
            r.status ~= nil and string.format("  -> %d, %d ms", r.status, r.ms) or "")
        if r.error ~= nil then
            lines[#lines + 1] = "        " .. r.error
        end
        for _, v in ipairs(r.verdicts or {}) do
            if not v.ok then
                lines[#lines + 1] = string.format("        line %d: %s  (%s)", v.line, v.text,
                    tostring(v.why))
            end
        end
    end
    last_run = { path = run.path, results = run.results, stamp = os.date("!%Y-%m-%dT%H:%M:%S") }
    table.insert(lines, 1, string.format("%s: %d requests, %d passed, %d failed, %d not sent or not answered",
        run.path or "", #run.results, passed, failed, errors))
    table.insert(lines, 2, "")
    local text = table.concat(lines, "\n") .. "\n"
    local title = string.format("Run: %d passed, %d failed", passed, failed + errors)
    if report ~= nil and viewer:call("set_text", { id = report, text = text }) ~= nil then
        viewer:call("set_title", { id = report, title = title })
        viewer:call("show", { id = report, focus = false })
    else
        local r = viewer:call("open", { title = title, text = text, place = "bottom", size = 30,
                                        focus = false })
        report = r ~= nil and r.id or nil
    end
    mc.ui.status(TITLE .. ": " .. title)
end

-- The next request of the run, or its report when there is none
local function run_next()
    while #run.queue > 0 do
        local request = table.remove(run.queue, 1)
        local code = run.scripts[request]
        local started, err, extra
        if code ~= nil then
            extra, err = load_scripts(code)
        end
        if err == nil then
            started, err = start(run.file, request, run.dir, run.path, extra)
        end
        if started ~= nil then
            current = started
            mc.ui.status(string.format("%s: %s    %d to go, F5 stops", TITLE, started.label, #run.queue))
            return
        end
        run.results[#run.results + 1] = { line = request.line,
            label = request.method .. " " .. request.url, error = err or "not sent" }
        if err == nil then
            -- the user gave no value: the run stops there
            run.queue = {}
        end
    end
    show_report()
    run = nil
end

------------------------------------------------------------------------

http:on("finished", function(args)
    if current == nil or args.id ~= current.id then
        -- an old one of ours, replaced by a newer; or of another script
        release(args.id)
        return
    end
    local done = current
    current = nil

    local result, err = http:call("result", { session = session, id = done.id })
    if result == nil then
        mc.ui.status(TITLE .. ": " .. tostring(err))
        release(done.id)
        if done.ui then
            ui.busy(false)
        end
        return
    end
    local body, body_err
    if result.state ~= "cancelled" and (result.status or 0) > 0 then
        body, body_err = read_body(done.id, result.body_size)
    end
    -- the post hook, then the checks of the file
    local verdicts = {}
    if done.hooks ~= nil and result.state == "complete" then
        verdicts = hooks.post(done.hooks, { status = result.status, headers = result.headers,
                                            body = body, ms = result.total_ms or 0 },
                              done.ctx, function(name, value) given[name] = value end)
    end
    for _, v in ipairs(judge(done.request, result, body)) do
        verdicts[#verdicts + 1] = v
    end
    history_add({ os.date("%Y-%m-%d %H:%M:%S"),
        result.state == "complete" and tostring(result.status) or result.state,
        tostring(math.floor((result.total_ms or 0) + 0.5)) .. "ms",
        done.request.method, without_query(done.display.url),
        (done.path or "") .. ":" .. done.request.line })

    -- the response before goes: one is kept, for the window and to be saved
    if shown ~= nil then
        release(shown.id)
    end
    shown = { id = done.id, label = done.label, dir = done.dir, result = result,
              body = body, error = body_err, verdicts = verdicts,
              masked = done.display.url:find("{{", 1, true) ~= nil }
    -- the windows of the REST client show it, when the request is theirs
    if done.ui then
        ui.show_response(shown)
        ui.busy(false)
    else
        render()
    end

    if run ~= nil then
        run.results[#run.results + 1] = {
            line = done.request.line, label = done.label, verdicts = verdicts,
            status = result.state == "complete" and result.status or nil,
            ms = math.floor((result.total_ms or 0) + 0.5),
            error = result.state ~= "complete"
                and string.format("%s: %s", result.error_kind or result.state, result.error or "")
                or nil,
        }
        if result.state == "cancelled" then
            run.queue = {}
        end
        run_next()
    else
        mc.ui.status("")
    end
end)

viewer:on("closed", function(args)
    if args.id == window then
        window = nil
    elseif args.id == report then
        report = nil
    end
end)

mc.on("startup", function(ev)
    if ev.data_dir ~= nil then
        history_file = ev.data_dir .. "/rest-history"
        trust_file = ev.data_dir .. "/rest-trust"
    end
end)

mc.on("shutdown", function()
    if session ~= nil then
        http:call("close_session", { session = session })
        session = nil
    end
end)

-- The name of a file for the body: of Content-Disposition, else of the
-- last part of the URL, else response.bin.
local function file_name_of(result, label)
    local disposition = header_of(result, "content-disposition") or ""
    local name = disposition:match('filename="([^"/]+)"') or disposition:match("filename=([^;/%s]+)")
    if name == nil then
        local url_path = (label:match("^%S+%s+(%S+)") or ""):gsub("[?#].*$", "")
        name = url_path:match("/([^/]+)$")
    end
    if name == nil or name == "" or name == "." or name == ".." then
        name = "response.bin"
    end
    return name
end

local function save_response()
    if shown == nil or shown.result.state == "cancelled" or (shown.result.status or 0) == 0 then
        mc.ui.message(TITLE, "No response to save")
        return
    end
    local dir = shown.dir or os.getenv("HOME") or "/"
    local r = mc.ui.dialog {
        title = "Save the response",
        width = 70,
        controls = {
            { type = "label", text = string.format("The body, %d bytes as they came, into:",
                shown.result.body_size) },
            { id = "path", type = "input", value = dir .. "/" .. file_name_of(shown.result, shown.label),
              expand_x = true, history = "rest-save", completion = { "files" },
              complete_on_tab = true },
            { type = "hbox", expand_x = true, controls = {
                { type = "spacer", expand_x = true },
                { id = "save", type = "button", label = "&Save", default = true },
                { id = "cancel", type = "button", label = "&Cancel", cancel = true },
            } },
        },
    }
    if r == nil or r.button ~= "save" or r.values.path == "" then
        return
    end
    local path = r.values.path
    if path:sub(1, 1) ~= "/" then
        path = dir .. "/" .. path
    end
    local saved, err = http:call("save_body", { session = session, id = shown.id, target = path })
    if saved == nil and tostring(err):match("^exists") then
        local again = mc.ui.dialog {
            title = "Save the response",
            controls = {
                { type = "label", text = path .. " is there. Overwrite it?" },
                { type = "hbox", expand_x = true, controls = {
                    { type = "spacer", expand_x = true },
                    { id = "yes", type = "button", label = "&Overwrite" },
                    { id = "no", type = "button", label = "&Cancel", default = true, cancel = true },
                } },
            },
        }
        if again == nil or again.button ~= "yes" then
            return
        end
        saved, err = http:call("save_body", {
            session = session, id = shown.id, target = path, overwrite = true,
        })
    end
    if saved == nil then
        mc.ui.message(TITLE, tostring(err))
        return
    end
    mc.ui.status(string.format("%s: %d bytes into %s", TITLE, saved.bytes, path))
end

-- A path asked of the user, from @value; nil when the user does not give one
local function ask_path(title, text, value)
    local r = mc.ui.dialog {
        title = title,
        width = 70,
        controls = {
            { type = "label", text = text },
            { id = "path", type = "input", value = value, expand_x = true, history = "rest-files",
              completion = { "files" }, complete_on_tab = true },
            { type = "hbox", expand_x = true, controls = {
                { type = "spacer", expand_x = true },
                { id = "ok", type = "button", label = "&OK", default = true },
                { id = "cancel", type = "button", label = "&Cancel", cancel = true },
            } },
        },
    }
    if r == nil or r.button ~= "ok" or r.values.path == "" then
        return nil
    end
    return r.values.path
end

-- A path the user typed, from the directory of the .http file when it is relative
local function in_dir(dir, path)
    if path == nil or path:sub(1, 1) == "/" then
        return path
    end
    return dir .. "/" .. path
end

-- Whether a file may be written: not there, or the user lets it be replaced
local function may_write(path)
    local f = io.open(path, "rb")
    if f == nil then
        return true
    end
    f:close()
    local r = mc.ui.dialog {
        title = TITLE,
        controls = {
            { type = "label", text = path .. " is there. Overwrite it?" },
            { type = "hbox", expand_x = true, controls = {
                { type = "spacer", expand_x = true },
                { id = "yes", type = "button", label = "&Overwrite" },
                { id = "no", type = "button", label = "&Cancel", default = true, cancel = true },
            } },
        },
    }
    return r ~= nil and r.button == "yes"
end

local function write_file(path, text)
    local f, err = io.open(path, "wb")
    if f == nil then
        return nil, err
    end
    local ok, werr = f:write(text)
    f:close()
    if not ok then
        return nil, werr
    end
    return true
end

-- A collection of another client made into a .http file beside it
local function import(kind, editor)
    local dir = dir_of(editor ~= nil and editor:path() or nil)
    local source = in_dir(dir, ask_path("Import " .. kind, "The file of the " .. kind .. ", in JSON:",
        dir .. "/"))
    if source == nil then
        return
    end
    local text = read_text(source)
    if text == nil then
        mc.ui.message(TITLE, "Cannot read " .. source)
        return
    end
    local result, err
    if kind == "Postman collection" then
        result, err = importers.postman(text)
    else
        result, err = importers.openapi(text)
    end
    if result == nil then
        mc.ui.message(TITLE, source .. ": " .. err)
        return
    end
    local target = source:gsub("%.[Jj][Ss][Oo][Nn]$", "") .. ".http"
    target = in_dir(dir, ask_path("Import " .. kind, string.format("%d requests into:", result.count), target))
    if target == nil or not may_write(target) then
        return
    end
    local ok, werr = write_file(target, result.http)
    if not ok then
        mc.ui.message(TITLE, tostring(werr))
        return
    end
    local lines = { string.format("%s: %d requests into %s", source, result.count, target) }
    if result.scripts ~= nil then
        local scripts = target:gsub("%.http$", "") .. ".scripts.txt"
        if may_write(scripts) and write_file(scripts, result.scripts) then
            lines[#lines + 1] = "The scripts, never run here, kept as text in " .. scripts
        end
    end
    lines[#lines + 1] = ""
    if #result.report == 0 then
        lines[#lines + 1] = "Nothing was lost on the way."
    else
        lines[#lines + 1] = "What was not carried over:"
        for _, line in ipairs(result.report) do
            lines[#lines + 1] = "  " .. line
        end
    end
    viewer:call("open", { title = "Import: " .. kind, text = table.concat(lines, "\n") .. "\n",
                          place = "bottom", size = 30, focus = true })
end

local function save_junit(editor)
    if last_run == nil then
        mc.ui.message(TITLE, "No run of HTTP requests yet: HTTP > Run requests")
        return
    end
    local base = (last_run.path or (dir_of(editor ~= nil and editor:path() or nil) .. "/requests.http"))
        :gsub("%.http$", ""):gsub("%.rest$", "")
    local target = in_dir(dir_of(last_run.path), ask_path("Save HTTP run as JUnit",
        "The report of the last run, as JUnit, into:", base .. ".junit.xml"))
    if target == nil or not may_write(target) then
        return
    end
    local name = (last_run.path or "requests"):match("([^/]+)$")
    local ok, err = write_file(target, importers.junit(name, last_run.results, last_run.stamp))
    if not ok then
        mc.ui.message(TITLE, tostring(err))
        return
    end
    mc.ui.status(TITLE .. ": the report is in " .. target)
end

-- The hooks of the directory of the file shown, and trusted when the user says so
local function trust_hooks(editor)
    local dir = dir_of(editor ~= nil and editor:path() or nil)
    local f, err = hooks_file(dir)
    if f == nil then
        mc.ui.message(TITLE, err or ("No " .. hooks.FILE .. " beside the file"))
        return
    end
    if trust_file == nil then
        mc.ui.message(TITLE, "No place to keep what is trusted")
        return
    end
    local text = f.text
    viewer:call("open", { title = f.path, text = text, place = "right", size = 50, focus = false })
    local all = trusted()
    local was = all[f.real_dir] == f.hash
    local r = mc.ui.dialog {
        title = "Trust HTTP hooks",
        width = 70,
        controls = {
            { type = "label", text = f.path .. "," },
            { type = "label", text = "shown at the right, is code of Lua that runs with your rights" },
            { type = "label", text = "before and after every request of " .. f.real_dir .. "." },
            { type = "label", text = was and "It is trusted now." or "Trust it, as it is now?" },
            { type = "hbox", expand_x = true, controls = {
                { type = "spacer", expand_x = true },
                { id = "trust", type = "button", label = "&Trust" },
                { id = "stop", type = "button", label = "&Stop trusting" },
                { id = "cancel", type = "button", label = "&Cancel", default = true, cancel = true },
            } },
        },
    }
    if r == nil or r.button == "cancel" then
        return
    end
    all[f.real_dir] = r.button == "trust" and f.hash or nil
    local ok, werr = write_file(trust_file, hooks.format_trust(all))
    if not ok then
        mc.ui.message(TITLE, tostring(werr))
        return
    end
    mc.ui.status(TITLE .. ": " .. f.path .. (r.button == "trust" and " is trusted" or " is not trusted"))
end

-- The editor of a .http file, or nil; a key elsewhere is the editor's own.

------------------------------------------------------------------------
-- The commands

local function show_history()
    local text = history_file ~= nil and read_text(history_file) or nil
    if text == nil or text == "" then
        mc.ui.message(TITLE, "No request in the history yet")
        return
    end
    local lines = {}
    for line in text:gmatch("[^\n]+") do
        table.insert(lines, 1, (line:gsub("\t", "  ")))
    end
    viewer:call("open", { title = "HTTP history", text = table.concat(lines, "\n") .. "\n",
                          place = "bottom", size = 40, focus = true })
end

local function choose_environment(editor, in_dir)
    local dir = in_dir or dir_of(editor ~= nil and editor:path() or nil)
    local envs, err = environments_of(dir)
    if envs == nil then
        mc.ui.message(TITLE, err)
        return
    end
    -- the ids of the options are e0 for none, e1... for the names
    local options = { { id = "e0", label = "None: the variables of the file only" } }
    local names = {}
    for name in pairs(envs) do
        names[#names + 1] = name
    end
    table.sort(names)
    local chosen = "e0"
    for i, name in ipairs(names) do
        options[#options + 1] = { id = "e" .. i, label = name }
        if name == environment then
            chosen = "e" .. i
        end
    end
    if #names == 0 then
        mc.ui.message(TITLE, "No http-client.env.json beside the file")
        return
    end
    local r = mc.ui.dialog {
        title = "HTTP environment",
        width = 50,
        controls = {
            { id = "env", type = "select", label = "Environment:", value = chosen,
              options = options },
            { type = "hbox", expand_x = true, controls = {
                { type = "spacer", expand_x = true },
                { id = "ok", type = "button", label = "&OK", default = true },
                { id = "cancel", type = "button", label = "&Cancel", cancel = true },
            } },
        },
    }
    if r == nil or r.button ~= "ok" then
        return
    end
    environment = names[tonumber(r.values.env:sub(2)) or 0]
    environment_dir = environment ~= nil and dir or nil
    mc.ui.status(TITLE .. ": environment " .. (environment or "none"))
end

-- The editor of a .http file, or nil; a key elsewhere is the editor's own.
local function http_editor(ev)
    local editor = ev.editor or mc.editor.current()
    local path = editor ~= nil and editor:path() or nil
    if not is_http_file(path) then
        return nil
    end
    return editor
end

local function cancel_current()
    if run ~= nil then
        run.queue = {}
    end
    local r = http:call("cancel", { session = session, id = current.id })
    if r ~= nil and r.accepted then
        mc.ui.status(TITLE .. ": cancelling")
    end
end

mc.macro {
    id = "send-request",
    area = "editor",
    key = "F5",
    priority = 60,
    description = "Send the HTTP request under the cursor; F5 again cancels it",
    menu = { path = "HTTP", label = "Send request", position = 900 },
    action = function(ev)
        local editor = http_editor(ev)
        -- in the windows of the REST client F5 is theirs
        if editor == nil or ui.focused() then
            return mc.PASS
        end
        if current ~= nil then
            cancel_current()
            return mc.CONSUME
        end
        send(editor)
        return mc.CONSUME
    end,
}

mc.macro {
    id = "run-requests",
    area = "editor",
    description = "Send the HTTP requests of the file one after the other, and check them",
    menu = { path = "HTTP", label = "Run requests", position = 901 },
    action = function(ev)
        local editor = http_editor(ev)
        if editor == nil then
            mc.ui.message(TITLE, "Not a .http file")
            return mc.CONSUME
        end
        if current ~= nil then
            cancel_current()
            return mc.CONSUME
        end
        local file = read_file_of(editor)
        if file == nil then
            return mc.CONSUME
        end
        local queue, scripts, codes = {}, {}, {}
        local path = editor:path()
        local lines = httpfile.lines(editor:text() or "")
        for _, request in ipairs(file.requests) do
            queue[#queue + 1] = request
            local code, cerr = script_code(path, request, httpfile.scripts(lines, request))
            if cerr ~= nil then
                mc.ui.message(TITLE, cerr)
                return mc.CONSUME
            end
            if code ~= nil then
                scripts[request] = code
                codes[#codes + 1] = code
            end
        end
        -- asked before the first request goes, not in the middle of the run
        local ok, terr = trust_scripts(codes)
        if not ok then
            mc.ui.message(TITLE, terr)
            return mc.CONSUME
        end
        run = { queue = queue, file = file, dir = dir_of(path), path = path, results = {},
                scripts = scripts }
        run_next()
        return mc.CONSUME
    end,
}

mc.macro {
    id = "response-view",
    area = "editor",
    key = "F15",  -- Shift-F5, as the editor names it
    priority = 60,
    description = "Show the HTTP response formatted, raw or its head only",
    menu = { path = "HTTP", label = "Response view", position = 902 },
    action = function(ev)
        if http_editor(ev) == nil and ev.key ~= nil then
            return mc.PASS
        end
        if shown == nil then
            mc.ui.status(TITLE .. ": no response yet")
            return mc.CONSUME
        end
        view = view % #VIEWS + 1
        render()
        mc.ui.status(TITLE .. ": " .. VIEWS[view])
        return mc.CONSUME
    end,
}

mc.macro {
    id = "save-response",
    area = "editor",
    description = "Save the body of the HTTP response into a file",
    menu = { path = "HTTP", label = "Save response...", position = 903 },
    action = function()
        save_response()
        return mc.CONSUME
    end,
}

mc.macro {
    id = "choose-environment",
    area = "editor",
    description = "Choose the environment of the HTTP requests, of http-client.env.json",
    menu = { path = "HTTP", label = "Environment...", position = 904 },
    action = function(ev)
        choose_environment(ev.editor or mc.editor.current())
        return mc.CONSUME
    end,
}

mc.macro {
    id = "show-history",
    area = "editor",
    description = "Show the HTTP requests sent: no bodies, no queries, no secrets",
    menu = { path = "HTTP", label = "History", position = 905 },
    action = function()
        show_history()
        return mc.CONSUME
    end,
}

mc.macro {
    id = "clear-history",
    area = "editor",
    description = "Clear the history of the HTTP requests",
    menu = { path = "HTTP", label = "Clear history", position = 906 },
    action = function()
        if history_file ~= nil then
            local f = io.open(history_file, "w")
            if f ~= nil then
                f:close()
            end
        end
        mc.ui.status(TITLE .. ": the history is cleared")
        return mc.CONSUME
    end,
}

mc.macro {
    id = "save-junit",
    area = "editor",
    description = "Save the report of the last run of HTTP requests as JUnit",
    menu = { path = "HTTP", label = "Save run as JUnit...", position = 908 },
    action = function(ev)
        save_junit(ev.editor or mc.editor.current())
        return mc.CONSUME
    end,
}

mc.macro {
    id = "import-postman",
    area = "editor",
    description = "Make a .http file of a collection of Postman",
    menu = { path = "HTTP", label = "Import Postman collection...", position = 909 },
    action = function(ev)
        import("Postman collection", ev.editor or mc.editor.current())
        return mc.CONSUME
    end,
}

mc.macro {
    id = "import-openapi",
    area = "editor",
    description = "Make a .http file of a description of OpenAPI 3, in JSON",
    menu = { path = "HTTP", label = "Import OpenAPI description...", position = 910 },
    action = function(ev)
        import("OpenAPI description", ev.editor or mc.editor.current())
        return mc.CONSUME
    end,
}

mc.macro {
    id = "trust-hooks",
    area = "editor",
    description = "Read the hooks of Lua beside the .http file, and trust them or not",
    menu = { path = "HTTP", label = "Trust hooks...", position = 911 },
    action = function(ev)
        trust_hooks(ev.editor or mc.editor.current())
        return mc.CONSUME
    end,
}

mc.macro {
    id = "forget-values",
    area = "editor",
    description = "Forget the values typed and given on, and the cookies, of HTTP requests",
    menu = { path = "HTTP", label = "Forget values and cookies", position = 907 },
    action = function()
        values = {}
        given = {}
        allowed = {}
        if session ~= nil then
            http:call("clear_cookies", { session = session })
        end
        mc.ui.status(TITLE .. ": the values typed and the cookies are forgotten")
        return mc.CONSUME
    end,
}

------------------------------------------------------------------------
-- Commands of curl

-- A request as a command of curl in the clipboard
local function copy_curl(file, request, dir, path)
    request = graphql_request(request)
    -- a body that is a file is named in the command, not read into it
    local body_file = nil
    if request.parts ~= nil and #request.parts == 1 then
        local copy = {}
        for k, v in pairs(request) do
            copy[k] = v
        end
        -- its path is expanded as a body is
        copy.parts, copy.body = nil, request.parts[1].file
        request, body_file = copy, true
    end
    local function command(mask)
        local spec, err = prepare(file, request, dir, path, { raw_auth = true, mask = mask })
        if spec == nil then
            return nil, err
        end
        local path = nil
        if body_file then
            path = spec.body:gsub("^%./", "")
            path = path:sub(1, 1) == "/" and path or (dir .. "/" .. path)
            spec.body = nil
        end
        if mask then
            local api_key = (request.directives and request.directives["api-key"] or ""):lower()
            for _, h in ipairs(spec.headers) do
                local name = h.name:lower()
                if (name == "authorization" or name == "cookie" or name == api_key)
                    and h.value ~= "" and not h.value:find("{{", 1, true) then
                    local basic = name == "authorization" and h.value:match("^([Bb][Aa][Ss][Ii][Cc]%s+[^:]+:)")
                    local bearer = name == "authorization" and h.value:match("^([Bb][Ee][Aa][Rr][Ee][Rr]%s+)")
                    if basic or bearer then
                        h.value = (basic or bearer) .. "{{" .. ui.secret_name(spec.url, basic and "basic" or "bearer") .. "}}"
                    else
                        h.value = "{{" .. h.name:upper():gsub("[^%w]+", "_") .. "}}"
                    end
                end
            end
            if spec.auth ~= nil and not spec.auth.password:find("{{", 1, true) then
                spec.auth.password = "{{" .. ui.secret_name(spec.url, "digest") .. "}}"
            end
        end
        return curl.format(spec, path)
    end

    local text, err = command(false)
    local masked
    if text ~= nil then
        masked, err = command(true)
        if masked == nil then
            mc.ui.message(TITLE, err)
            return
        end
    end
    if text ~= nil and masked ~= text then
        local r = mc.ui.dialog {
            title = "Copy as cURL",
            controls = {
                { type = "label", text = "The command has secrets in it, or values you typed." },
                { type = "label", text = "Copy them too, or their {{names}} in their place?" },
                { type = "hbox", expand_x = true, controls = {
                    { type = "spacer", expand_x = true },
                    { id = "values", type = "button", label = "&Values" },
                    { id = "names", type = "button", label = "&Names", default = true },
                    { id = "cancel", type = "button", label = "&Cancel", cancel = true },
                } },
            },
        }
        if r == nil or (r.button ~= "values" and r.button ~= "names") then
            return
        end
        text = r.button == "values" and text or masked
    end
    if text == nil then
        if err ~= nil then
            mc.ui.message(TITLE, err)
        end
        return
    end
    local ok, cerr = rest_ui:call("copy", { text = text })
    if ok == nil then
        mc.ui.message(TITLE, tostring(cerr))
        return
    end
    mc.ui.status(TITLE .. ": the command of curl is in the clipboard")
end

-- A command of curl in the clipboard as a request at the end of a .http file
local function paste_curl_into(editor, text)
    local request, lost = curl.parse(text)
    if request == nil then
        mc.ui.message(TITLE, "The command of curl: " .. lost)
        return
    end
    local old = editor:text()
    if old == nil then
        return
    end
    local sep = (old == "" or old:match("\n\r?\n$")) and "" or (old:match("\n$") and "\n" or "\n\n")
    local location = request.url:gsub("^%a[%w+.-]*://", ""):gsub("^[^/@?#]*@", ""):gsub("[?#].*$", "")
    local name = request.method .. " " .. location
    local added = sep .. "### " .. name .. "\n" .. ui.curl_block(request)
    if old:find("\r\n", 1, true) then
        added = added:gsub("\r?\n", "\r\n")
    end
    local ok, err = editor:replace({ from = #old, to = #old }, added)
    if ok == nil then
        mc.ui.message(TITLE, tostring(err))
        return
    end
    if #lost > 0 then
        mc.ui.message(TITLE, "Not carried over from the command of curl:\n" .. table.concat(lost, "\n"))
    else
        mc.ui.status(TITLE .. ": the request is at the end of the file")
    end
end

mc.macro {
    id = "copy-curl",
    area = "editor",
    description = "Copy the HTTP request to the clipboard as a command of curl",
    menu = { path = "HTTP", label = "Copy as cURL", position = 912 },
    action = function(ev)
        local editor = http_editor(ev)
        if editor ~= nil and not ui.focused() then
            local file = read_file_of(editor)
            if file == nil then
                return mc.CONSUME
            end
            local request, err = httpfile.at(file, (editor:cursor()))
            if request == nil then
                mc.ui.status(TITLE .. ": " .. err)
            else
                local path = editor:path()
                copy_curl(file, request, dir_of(path), path)
            end
            return mc.CONSUME
        end
        if not ui.is_open() then
            mc.ui.message(TITLE, "Not a .http file")
            return mc.CONSUME
        end
        local file, request, path = ui.request_now()
        if file ~= nil then
            copy_curl(file, request, dir_of(path), path)
        end
        return mc.CONSUME
    end,
}

mc.macro {
    id = "paste-curl",
    area = "editor",
    description = "Make an HTTP request of the command of curl in the clipboard",
    menu = { path = "HTTP", label = "Paste cURL", position = 913 },
    action = function(ev)
        local r = rest_ui:call("clipboard", {})
        local text = r ~= nil and r.text or ""
        if not curl.is_curl(text) then
            mc.ui.message(TITLE, "No command of curl in the clipboard")
            return mc.CONSUME
        end
        local editor = http_editor(ev)
        if editor ~= nil and not ui.focused() then
            paste_curl_into(editor, text)
        elseif not ui.paste_curl(text) then
            mc.ui.message(TITLE, "Not a .http file")
        end
        return mc.CONSUME
    end,
}

------------------------------------------------------------------------
-- The windows of the REST client (lib/ui.lua)

-- The lines of the history, the last first
local function history_lines()
    local text = history_file ~= nil and read_text(history_file) or ""
    local lines = {}
    for line in text:gmatch("[^\n]+") do
        table.insert(lines, 1, (line:gsub("\t", "  ")))
    end
    return lines
end

-- The scripts of a request as the code of a file of hooks: { name, key, text,
-- hash }, nil when it has none; nil and why when it cannot be told
function script_code(path, request, scripts)
    local pre, post = scripts.pre or "", scripts.post or ""
    if not pre:match("%S") and not post:match("%S") then
        return nil
    end
    local text = "return {\npre = function(req, ctx)\n" .. pre .. "\nend,\n"
        .. "post = function(res, ctx)\n" .. post .. "\nend,\n}\n"
    local sum, err = http:call("file_hash", { data = text })
    if sum == nil then
        return nil, tostring(err)
    end
    return { name = request.name, key = path .. "#" .. (request.name or tostring(request.line)),
             text = text, hash = sum.sha256 }
end

local MAX_NAMED = 8  -- the requests named in the question, at most

-- Whether the user trusts the scripts, a list of script_code(), as they are:
-- asked once for all that are new or changed; false and why when not
function trust_scripts(codes)
    local all = trusted()
    local new = {}
    for _, code in ipairs(codes) do
        if all[code.key] ~= code.hash then
            new[#new + 1] = code
        end
    end
    if #new == 0 then
        return true
    end
    local controls = {}
    local function line(text)
        controls[#controls + 1] = { type = "label", text = text }
    end
    if #new == 1 then
        line("The scripts of " .. (new[1].name or "the request") .. ",")
        line("in the tab Scripts, are code of Lua that runs with your rights.")
    else
        line("The scripts of " .. #new .. " requests are code of Lua that runs with your rights:")
        for i = 1, math.min(#new, MAX_NAMED) do
            line("  " .. (new[i].name or new[i].key:match("#([^#]*)$")))
        end
        if #new > MAX_NAMED then
            line("  and " .. (#new - MAX_NAMED) .. " more")
        end
    end
    line("Trust them, as they are now? A change of them asks again.")
    controls[#controls + 1] = { type = "hbox", expand_x = true, controls = {
        { type = "spacer", expand_x = true },
        { id = "trust", type = "button", label = "&Trust" },
        { id = "cancel", type = "button", label = "&Cancel", default = true, cancel = true },
    } }
    local r = mc.ui.dialog { title = "Trust the scripts", width = 70, controls = controls }
    if r == nil or r.button ~= "trust" then
        return false, "The scripts are not trusted: nothing was sent"
    end
    if trust_file == nil then
        return false, "No place to keep what is trusted"
    end
    for _, code in ipairs(new) do
        all[code.key] = code.hash
    end
    local ok, werr = write_file(trust_file, hooks.format_trust(all))
    if not ok then
        return false, tostring(werr)
    end
    return true
end

-- The hooks of scripts trusted; nil and why when they do not load
function load_scripts(code)
    if loaded_hooks[code.hash] == nil then
        local h, err = hooks.load(code.text, code.key)
        if h == nil then
            return nil, err
        end
        loaded_hooks[code.hash] = h
    end
    return loaded_hooks[code.hash]
end

-- The hooks of the scripts of a request, once the user trusts them as they
-- are: nil when there are none; nil and why when they may not run
function request_hooks(path, request, scripts)
    local code, err = script_code(path, request, scripts)
    if code == nil then
        return nil, err
    end
    local ok, why = trust_scripts({ code })
    if not ok then
        return nil, why
    end
    return load_scripts(code)
end

ui.attach {
    dir_of = dir_of,
    send = function(file, request, dir, path, scripts)
        local extra, herr = request_hooks(path, request, scripts or {})
        if herr ~= nil then
            return herr
        end
        local started, err = start(file, request, dir, path, extra)
        if started == nil then
            return err
        end
        started.ui = true
        current = started
        mc.ui.status(TITLE .. ": " .. started.label .. "    F5 cancels")
        return nil
    end,
    running = function() return current ~= nil end,
    cancel = function() cancel_current() end,
    response = function() return shown end,
    body_lines = function(result, body) return body_lines(result, body, true) end,
    environment = function() return environment end,
    choose_environment = function(dir) choose_environment(nil, dir) end,
    keep_secret = keep_secret,
    history = history_lines,
}
