-- The REST client in the windows of the rest plugin: the request where the
-- files are, the collections at the right (the service rest-ui), and the
-- response in windows of the viewer under the request, a tab each: Body,
-- Headers, Trace, Tests, History.  What is in them, and what a change does,
-- is this module's.  F4 on Body gives the body to the editor, to be read
-- there: searched, its syntax colored.  The .http files of the directory stay
-- what is kept: Save writes the request into its block, Send sends it as
-- the window has it, saved or not.
--
-- How the fields of the window are kept in a block of a .http file:
--   the parameters     the query of the URL; one off is "#- ?name=value"
--   the headers        as they are; one off is "#- Name: value"
--   the authorization  the header Authorization (Bearer, Basic user:password,
--                      Digest user password); an API key is a header named
--                      by "# @api-key Name"
--   the body           as it is, its type the header Content-Type; a form is
--                      name=value&...; "< path" a file; GraphQL "# @graphql",
--                      the query, an empty line, its variables
--   the scripts        "# @pre {%" ... "# %}" and "# @post {%" ... "# %}"
--                      before the request line, in Lua, run once trusted
--   the checks         the "??" and ">>" lines at the end
--   the settings       "# @no-redirect", "# @no-cookie-jar", "# @timeout N",
--                      the version on the request line

local httpfile = require("httpfile")
local curl = require("curl")

local M = {}

local rest = mc.service("rest-ui")
local viewer = mc.service("viewer")

local TABS = { "Body", "Headers", "Trace", "Tests", "History" }
local RESPONSE_SIZE = 40  -- of the screen, percent

local tabs = {}         -- the windows of the viewer of the response, by tab
local body = nil        -- { text, file }: the body shown, for F4

local st = nil          -- { api, dir, files, sel = { file, req } }
local subscribed = false

------------------------------------------------------------------------
-- Dialogs

local function ask(title, label, value)
    local r = mc.ui.dialog {
        title = title,
        width = 60,
        controls = {
            { type = "label", text = label },
            { id = "v", type = "input", value = value or "", expand_x = true },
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
    return r.values.v
end

local function confirm(title, text)
    local r = mc.ui.dialog {
        title = title,
        controls = {
            { type = "label", text = text },
            { type = "hbox", expand_x = true, controls = {
                { type = "spacer", expand_x = true },
                { id = "yes", type = "button", label = "&Yes" },
                { id = "no", type = "button", label = "&No", default = true, cancel = true },
            } },
        },
    }
    return r ~= nil and r.button == "yes"
end

------------------------------------------------------------------------
-- The files

local function read(path)
    local f, err, code = io.open(path, "rb")
    if f == nil then
        return nil, err, code
    end
    local text = f:read("a")
    f:close()
    return text
end

local function write_file(path, text)
    local f, err = io.open(path, "wb")
    if f == nil then
        mc.ui.message("REST", "Cannot write " .. path .. ": " .. tostring(err))
        return false
    end
    f:write(text)
    f:close()
    return true
end

local function list_files(dir)
    local r = mc.process.run {
        command = "find -H '" .. dir:gsub("'", "'\\''") .. "' -maxdepth 2 -name '*.http' -type f"
            .. " 2>/dev/null | LC_ALL=C sort",
        max_output = 256 * 1024,
    }
    local files = {}
    for line in ((r ~= nil and r.stdout) or ""):gmatch("[^\n]+") do
        files[#files + 1] = line
    end
    return files
end

-- The files read again from the disk: what the editor saved is seen
local function load_files()
    st.files = {}
    for _, path in ipairs(list_files(st.dir)) do
        local text = read(path) or ""
        local parsed, err = httpfile.parse(text)
        st.files[#st.files + 1] = { path = path, name = path:sub(#st.dir + 2), text = text,
                                    parsed = parsed or { vars = {}, requests = {} }, error = err }
    end
end

-- Whether the files read again differ from those before: another file, or
-- a text changed out of the REST client, the rows of the tree are no more
local function files_changed(before, after)
    if #before ~= #after then
        return true
    end
    for i, f in ipairs(before) do
        if f.path ~= after[i].path or f.text ~= after[i].text then
            return true
        end
    end
    return false
end

-- Match by position in an unchanged file. After an edit, both versions must
-- identify the request uniquely.
local function same_request(before, id)
    local fi, ri = (id or ""):match("^(%d+):(%d+)$")
    local f = fi and before[tonumber(fi)]
    local r = f and f.parsed.requests[tonumber(ri)]
    if r == nil then
        return nil
    end
    for nfi, nf in ipairs(st.files) do
        if nf.path == f.path then
            if nf.text == f.text then
                return nfi .. ":" .. ri
            end
            local index = httpfile.unique_index(f.parsed, r) and httpfile.unique_index(nf.parsed, r)
            return index and (nfi .. ":" .. index)
        end
    end
    return nil
end

local function current()
    if st == nil or st.sel == nil then
        return nil
    end
    local f = st.files[st.sel.file]
    return f, f ~= nil and f.parsed.requests[st.sel.req] or nil
end

local function select_id(id)
    local fi, ri = (id or ""):match("^(%d+):(%d+)$")
    if fi ~= nil and st.files[tonumber(fi)] ~= nil
        and st.files[tonumber(fi)].parsed.requests[tonumber(ri)] ~= nil then
        st.sel = { file = tonumber(fi), req = tonumber(ri) }
        return true
    end
    return false
end

local function select_line(path, line)
    for fi, f in ipairs(st.files) do
        if f.path == path then
            for ri, req in ipairs(f.parsed.requests) do
                if req.line == line then
                    st.sel = { file = fi, req = ri }
                    return
                end
            end
        end
    end
end

------------------------------------------------------------------------
-- A request to the fields of the window, and back

local function split_url(url)
    local base, query = url:match("^([^?#]*)%??([^#]*)")
    local list = {}
    for part in (query or ""):gmatch("[^&]+") do
        local k, v = part:match("^([^=]*)=?(.*)$")
        list[#list + 1] = { on = true, name = k, value = v }
    end
    return (base or url) .. (url:match("#.*$") or ""), list
end

local function header_index(headers, name)
    for i, h in ipairs(headers) do
        if h.name:lower() == name then
            return i
        end
    end
    return nil
end

local function raw_type(ctype, body)
    ctype = (ctype or ""):lower()
    for _, t in ipairs({ "application/json", "application/xml", "text/plain", "text/html",
                         "application/javascript" }) do
        if ctype:find(t, 1, true) ~= nil then
            return t
        end
    end
    if ctype:find("json", 1, true) or (body or ""):match("^%s*[%[{]") then
        return "application/json"
    elseif ctype:find("xml", 1, true) or (body or ""):match("^%s*<") then
        return "application/xml"
    end
    return "text/plain"
end

local function checks_text(req)
    local lines = {}
    for _, c in ipairs(req.checks) do
        lines[#lines + 1] = c.kind == "check" and ("?? " .. c.text)
            or (">> " .. c.name .. " = " .. c.text)
    end
    return table.concat(lines, "\n")
end

-- The fields of the window from a request of a file
function M.to_ui(f, req, id)
    local lines = httpfile.lines(f.text)
    local d = req.directives or {}
    local headers = {}
    for _, h in ipairs(req.headers) do
        headers[#headers + 1] = { name = h.name, value = h.value }
    end
    local base, params = split_url(req.url)
    for _, p in ipairs(httpfile.params_off(lines, req)) do
        params[#params + 1] = { on = false, name = p.name, value = p.value }
    end
    local ui = {
        id = id, title = req.name or (req.method .. " " .. req.url), method = req.method,
        -- the paths of the request are from the directory of its file
        dir = (f.path or ""):match("^(.*)/[^/]*$") or "",
        url = base, follow = d["no-redirect"] == nil, cookies = d["no-cookie-jar"] == nil,
        timeout = d.timeout or "", version = req.version or "",
        checks = checks_text(req), auth_type = "none", auth_1 = "", auth_2 = "",
        body_mode = "none", body = "", graphql_query = "", graphql_variables = "",
        body_file = "", form = {},
    }
    local scripts = httpfile.scripts(lines, req)
    ui.pre, ui.post = scripts.pre or "", scripts.post or ""

    -- the authorization out of the headers
    local ai = header_index(headers, "authorization")
    if ai ~= nil then
        local kind, value = headers[ai].value:match("^(%S+)%s*(.*)$")
        kind = (kind or ""):lower()
        if kind == "bearer" then
            ui.auth_type, ui.auth_1 = "bearer", value
        elseif kind == "basic" and value:find(":", 1, true) then
            ui.auth_type = "basic"
            ui.auth_1, ui.auth_2 = value:match("^([^:]*):(.*)$")
        elseif kind == "basic" and value:match("^%S+%s+%S") then
            -- "Basic user password", as the file may have it
            ui.auth_type = "basic"
            ui.auth_1, ui.auth_2 = value:match("^(%S+)%s+(.*)$")
        -- else Basic of base64 already, or of a {{value}}: a header as it is, the window
        -- would make it user:password and encode it again
        elseif kind == "digest" then
            local user, password = httpfile.digest_credentials(headers[ai].value)
            if user ~= nil then
                ui.auth_type, ui.auth_1, ui.auth_2 = "digest", user, password
            end
        end
        if ui.auth_type ~= "none" then
            table.remove(headers, ai)
        end
    elseif d["api-key"] ~= nil and d["api-key"] ~= "" then
        local ki = header_index(headers, d["api-key"]:lower())
        ui.auth_type, ui.auth_1 = "apikey", d["api-key"]
        if ki ~= nil then
            ui.auth_2 = headers[ki].value
            table.remove(headers, ki)
        end
    end

    -- the body and its type
    local ci = header_index(headers, "content-type")
    local ctype = ci ~= nil and headers[ci].value or nil
    local body = req.body
    if body ~= nil and body ~= "" then
        local path = body:match("^<%s+(%S.-)%s*$")
        if d.graphql ~= nil then
            ui.body_mode = "graphql"
            local q, v = body:match("^(.-)\r?\n%s*\r?\n(.*)$")
            ui.graphql_query, ui.graphql_variables = q or body, v or ""
        elseif path ~= nil and not path:find("\n", 1, true) then
            ui.body_mode, ui.body_file = "file", path
        elseif (ctype or ""):lower():find("x-www-form-urlencoded", 1, true) then
            ui.body_mode = "form"
            for part in body:gsub("%s+$", ""):gmatch("[^&]+") do
                -- a variable of the loop is read only in Lua 5.5
                local pair = part:gsub("%+", "%%20")
                local k, v = pair:match("^([^=]*)=?(.*)$")
                ui.form[#ui.form + 1] = { on = true, name = k, value = v }
            end
        else
            ui.body_mode, ui.body = "raw", body
            ui.body_type = raw_type(ctype, body)
        end
        -- the type is the button's, but for a file, and one the button does not have
        if ci ~= nil and ui.body_mode ~= "file"
            and (ui.body_mode ~= "raw" or ctype:lower() == ui.body_type) then
            table.remove(headers, ci)
        end
    end

    ui.headers = {}
    for _, h in ipairs(headers) do
        ui.headers[#ui.headers + 1] = { on = true, name = h.name, value = h.value }
    end
    for _, h in ipairs(httpfile.headers_off(lines, req)) do
        ui.headers[#ui.headers + 1] = { on = false, name = h.name, value = h.value }
    end
    ui.params = params
    return ui
end

-- The pairs of the window: a list of { on, name, value }
local function pairs_of(list)
    local out = {}
    for _, p in ipairs(type(list) == "table" and list or {}) do
        out[#out + 1] = { on = p[1], name = p[2], value = p[3] }
    end
    return out
end

local function str(v)
    return type(v) == "string" and v or ""
end

-- A request as parse gives it, from the fields of the window and the block
-- it was (its place in the file, its other directives)
function M.from_ui(ui, base)
    local req = {
        name = base and base.name, first = base and base.first, last = base and base.last,
        line = base and base.line, method = str(ui.method) ~= "" and ui.method or "GET",
        version = str(ui.version) ~= "" and ui.version or nil,
        headers = {}, headers_off = {}, params_off = {}, checks = {}, directives = {},
        scripts = { pre = str(ui.pre), post = str(ui.post) },
    }
    for k, v in pairs(base and base.directives or {}) do
        req.directives[k] = v
    end
    for _, k in ipairs({ "no-redirect", "no-cookie-jar", "timeout", "api-key", "graphql",
                         "pre", "post" }) do
        req.directives[k] = nil
    end

    -- the URL and its query
    local query = {}
    for _, p in ipairs(pairs_of(ui.params)) do
        if p.on then
            query[#query + 1] = httpfile.encode_component(p.name, true)
                .. (p.value ~= "" and ("=" .. httpfile.encode_component(p.value, true)) or "")
        else
            req.params_off[#req.params_off + 1] = { name = p.name, value = p.value }
        end
    end
    local url = str(ui.url)
    if #query > 0 then
        local fragment = url:match("#.*$") or ""
        url = url:sub(1, #url - #fragment)
        url = url .. (url:find("?", 1, true) and "&" or "?") .. table.concat(query, "&")
            .. fragment
    end
    req.url = url ~= "" and url or "/"

    -- the authorization first, then the headers
    local auth, a1, a2 = str(ui.auth_type), str(ui.auth_1), str(ui.auth_2)
    if auth == "bearer" then
        req.headers[#req.headers + 1] = { name = "Authorization", value = "Bearer " .. a1 }
    elseif auth == "basic" then
        req.headers[#req.headers + 1] = { name = "Authorization", value = "Basic " .. a1 .. ":" .. a2 }
    elseif auth == "digest" then
        req.headers[#req.headers + 1] = { name = "Authorization", value = "Digest " .. a1 .. " " .. a2 }
    elseif auth == "apikey" and a1 ~= "" then
        req.headers[#req.headers + 1] = { name = a1, value = a2 }
        req.directives["api-key"] = a1
    end
    local has_type = false
    for _, h in ipairs(pairs_of(ui.headers)) do
        if h.on then
            req.headers[#req.headers + 1] = { name = h.name, value = h.value }
            has_type = has_type or h.name:lower() == "content-type"
        else
            req.headers_off[#req.headers_off + 1] = { name = h.name, value = h.value }
        end
    end

    -- the body
    local mode = str(ui.body_mode)
    local ctype = nil
    if mode == "raw" then
        req.body = str(ui.body)
        ctype = str(ui.body_type)
    elseif mode == "form" then
        local parts = {}
        for _, p in ipairs(pairs_of(ui.form)) do
            if p.on then
                parts[#parts + 1] = httpfile.encode_component(p.name) .. "=" .. httpfile.encode_component(p.value)
            end
        end
        req.body = table.concat(parts, "&")
        ctype = "application/x-www-form-urlencoded"
    elseif mode == "graphql" then
        local vars = str(ui.graphql_variables)
        req.body = str(ui.graphql_query) .. (vars:match("%S") and ("\n\n" .. vars) or "")
        req.directives.graphql = ""
        ctype = "application/json"
    elseif mode == "file" and str(ui.body_file) ~= "" then
        req.body = "< " .. ui.body_file
    end
    if req.body == "" then
        req.body = nil
    end
    if req.body ~= nil and ctype ~= nil and ctype ~= "" and not has_type then
        req.headers[#req.headers + 1] = { name = "Content-Type", value = ctype }
    end

    -- the checks
    for line in (str(ui.checks) .. "\n"):gmatch("(.-)\n") do
        local name, what = line:match("^%s*>>%s*([%a_][%w_]*)%s*=%s*(.-)%s*$")
        local check = line:match("^%s*%?%?%s*(.-)%s*$")
        if name ~= nil then
            req.checks[#req.checks + 1] = { kind = "give", name = name, text = what }
        elseif check ~= nil and check ~= "" then
            req.checks[#req.checks + 1] = { kind = "check", text = check }
        end
    end

    -- the settings
    if ui.follow == false then
        req.directives["no-redirect"] = ""
    end
    if ui.cookies == false then
        req.directives["no-cookie-jar"] = ""
    end
    if tonumber(str(ui.timeout)) ~= nil then
        req.directives.timeout = str(ui.timeout)
    end
    return req
end

-- A JSON string of a text
local function json_string(s)
    return '"' .. s:gsub('[%c"\\]', function(c)
        local named = { ['"'] = '\\"', ["\\"] = "\\\\", ["\n"] = "\\n", ["\r"] = "\\r",
                        ["\t"] = "\\t" }
        return named[c] or string.format("\\u%04x", c:byte())
    end) .. '"'
end

-- The body of GraphQL as it goes: { "query": ..., "variables": ... }
function M.graphql_body(query, variables)
    local vars = (variables or ""):match("^%s*(.-)%s*$")
    return '{"query": ' .. json_string(query or "")
        .. (vars ~= "" and (', "variables": ' .. vars) or "") .. "}"
end

------------------------------------------------------------------------
-- What the windows show

local function show_tree()
    local rows = {}
    for fi, f in ipairs(st.files) do
        local fid = "f" .. fi
        rows[#rows + 1] = { id = fid, parent = "", label = f.name }
        local folders = {}
        for ri, r in ipairs(f.parsed.requests) do
            local name = r.name or (r.method .. " " .. r.url)
            local folder, leaf = name:match("^(.-)%s+/%s+(.+)$")
            local parent = fid
            if folder ~= nil then
                parent = fid .. "/" .. folder
                if not folders[folder] then
                    folders[folder] = true
                    rows[#rows + 1] = { id = parent, parent = fid, label = folder }
                end
            end
            rows[#rows + 1] = { id = fi .. ":" .. ri, parent = parent, label = leaf or name,
                                method = r.method }
        end
    end
    local env = st.api.environment()
    rest:call("set_tree", { rows = rows,
                            title = env and ("Collections (" .. env .. ")") or "Collections" })
end

local function show_request()
    local f, req = current()
    if req == nil then
        rest:call("set_request", { title = "REST request", method = "GET", url = "" })
        return
    end
    rest:call("set_request", M.to_ui(f, req, st.sel.file .. ":" .. st.sel.req))
end

local function body_file(result)
    local ctype = ""
    for _, h in ipairs(result.headers or {}) do
        if h.name:lower() == "content-type" then
            ctype = h.value:lower()
        end
    end
    if ctype:find("json", 1, true) then
        return "response.json"
    elseif ctype:find("html", 1, true) then
        return "response.html"
    elseif ctype:find("xml", 1, true) then
        return "response.xml"
    end
    return "response.txt"
end

local function size_text(n)
    if n >= 1024 * 1024 then
        return string.format("%.1f MB", n / 1024 / 1024)
    elseif n >= 1024 then
        return string.format("%.1f KB", n / 1024)
    end
    return string.format("%d B", n)
end

-- A tab of the response: its window of the viewer, made the first time
local function put_tab(name, title, text)
    text = (text ~= nil and text ~= "") and (text .. "\n") or "\n"
    local id = tabs[name]
    if id ~= nil and viewer:call("set_text", { id = id, text = text }) ~= nil then
        viewer:call("set_title", { id = id, title = title })
        viewer:call("scroll_to", { id = id, line = 0 })
        return
    end
    local r = viewer:call("open", { title = title, text = text, place = "bottom",
                                    size = RESPONSE_SIZE, focus = false })
    tabs[name] = r ~= nil and r.id or nil
end

-- The texts of the tabs of a response; nil: none yet
local function response_texts(shown)
    local out = { History = table.concat(st.api.history(), "\n") }
    if shown == nil then
        out.Body = "No response yet: Send, or F5, in the window of the request"
        return out, nil
    end
    local result = shown.result
    local ms = math.floor((result.total_ms or 0) + 0.5)
    local status
    if result.state == "complete" then
        status = string.format("%d  %d ms  %s", result.status, ms, size_text(result.body_size or 0))
        if shown.body ~= nil then
            out.Body = table.concat(st.api.body_lines(result, shown.body), "\n")
        elseif shown.error ~= nil then
            out.Body = tostring(shown.error)
        end
    else
        status = result.state
        out.Body = string.format("%s: %s", result.error_kind or result.state, result.error or "")
    end
    local headers = {}
    for _, h in ipairs(result.headers or {}) do
        headers[#headers + 1] = h.name .. ": " .. h.value
    end
    for _, h in ipairs(result.trailers or {}) do
        headers[#headers + 1] = h.name .. ": " .. h.value
    end
    out.Headers = table.concat(headers, "\n")
    local trace = { shown.label }
    for _, hop in ipairs(result.trace or {}) do
        trace[#trace + 1] = string.format("  %d  %s %s", hop.status, hop.method,
            shown.masked and "(a URL with a secret)" or hop.url)
    end
    trace[#trace + 1] = string.format("%s, %d ms, %d bytes", result.state, ms, result.body_size or 0)
    out.Trace = table.concat(trace, "\n")
    local tests = {}
    for _, v in ipairs(shown.verdicts or {}) do
        tests[#tests + 1] = string.format("%s  %s%s", v.ok and "ok  " or "FAIL", v.text,
            v.ok and "" or ("  (" .. tostring(v.why) .. ")"))
    end
    out.Tests = #tests > 0 and table.concat(tests, "\n") or "No check: the tab Scripts of the request"
    return out, status
end

-- The response in its tabs, Body in front; the status, the time and the size
-- in the title of Body
function M.show_response(shown)
    if st == nil or st.dir == nil then
        return
    end
    local texts, status = response_texts(shown)
    for _, name in ipairs(TABS) do
        put_tab(name, (name == "Body" and status ~= nil) and (name .. "  " .. status) or name,
            texts[name])
    end
    body = nil
    if shown ~= nil and shown.body ~= nil then
        body = { text = shown.body, file = body_file(shown.result) }
    end
    if tabs.Body ~= nil then
        viewer:call("show", { id = tabs.Body, focus = false })
        -- F4 there: the body in the editor, as it came
        local info = viewer:call("info", { id = tabs.Body })
        rest:call("set_body", { window = info ~= nil and info.window or 0,
                                name = body ~= nil and body.file or "",
                                text = body ~= nil and body.text or "" })
    end
end

-- The windows of the response go with those of the client
local function close_response()
    for name, id in pairs(tabs) do
        viewer:call("close", { id = id })
        tabs[name] = nil
    end
end

------------------------------------------------------------------------
-- What the user does

-- The request of the window, in the text of its file: the new text, the
-- request read from it, the file read from it
local function apply(ui, f)
    local text, index, base = f.text
    if st.draft ~= nil then
        text = httpfile.append(text, st.draft.name, "GET", "https://")
        local seeded, err = httpfile.parse(text)
        if seeded == nil then
            mc.ui.message("REST", string.format("Line %d: %s", err.line, err.message))
            return nil
        end
        index = #seeded.requests
        base = seeded.requests[index]
    else
        index = st.sel.req
        base = f.parsed.requests[index]
    end
    local new = httpfile.write(text, M.from_ui(ui, base))
    local parsed, err = httpfile.parse(new)
    if parsed == nil then
        mc.ui.message("REST", string.format("Line %d: %s", err.line, err.message))
        return nil
    end
    return new, parsed.requests[index], parsed
end

-- The files read again before one is written: the editor may have saved
-- one since.  The id of a request of the files as they were, in them as
-- they are; nil when it is gone from them
local function fresh_id(id)
    local before = st.files
    load_files()
    if files_changed(before, st.files) then
        id = same_request(before, id)
        if st.sel ~= nil then
            local selected = same_request(before, st.sel.file .. ":" .. st.sel.req)
            if not select_id(selected) then
                st.sel = nil
            end
        end
        show_tree()
    end
    return id
end

-- The request of the window chosen again in the files as they are now, to
-- be written into them: its file and false when it is gone or none
local function fresh_current()
    if st.draft ~= nil then
        local text, _, code = read(st.draft.path)
        if text == nil and not (st.draft.create and code == 2) then -- ENOENT
            mc.ui.message("REST", "The collection file could not be read")
            return nil
        end
        return { path = st.draft.path, name = st.draft.file, text = text or "", missing = text == nil }
    end
    if st.sel == nil then
        mc.ui.message("REST", "No request: choose one in Collections, or F3 there for a new one")
        return nil
    end
    local id = fresh_id(st.sel.file .. ":" .. st.sel.req)
    if id == nil or not select_id(id) then
        st.sel = nil
        mc.ui.message("REST", "The request is no longer in its file as it was: the file was "
            .. "changed in the editor.  Choose the request again in Collections")
        return nil
    end
    return current()
end

-- The field of the authorization holding a secret: the token of Bearer, the
-- password of Basic and Digest, the value of an API key
local SECRET_FIELD = { bearer = "auth_1", basic = "auth_2", digest = "auth_2", apikey = "auth_2" }
local SECRET_SUFFIX = { bearer = "TOKEN", basic = "PASSWORD", digest = "PASSWORD", apikey = "KEY" }

-- The name a secret of a request is offered: its host and what it is
function M.secret_name(url, auth)
    local host = (url or ""):match("^%a[%w+.-]*://([^/:?#{}]+)") or ""
    host = host:upper():gsub("[^%w]+", "_"):gsub("^_+", ""):gsub("_+$", "")
    if host == "" or host:match("^%d") then
        host = "API"
    end
    return host .. "_" .. (SECRET_SUFFIX[auth] or "SECRET")
end

-- A secret typed in the window goes into secrets.env, not into the file:
-- the field gets {{secret:NAME}}.  FALSE when the save is cancelled
local function keep_secrets(ui, f)
    local auth = str(ui.auth_type)
    local field = SECRET_FIELD[auth]
    if field == nil then
        return true
    end
    local value = str(ui[field])
    if value == "" or value:find("{{", 1, true) then
        return true
    end
    local name = st.api.keep_secret(st.dir_of(f.path), value, M.secret_name(str(ui.url), auth))
    if name == false then
        return false
    end
    if name ~= nil then
        ui[field] = "{{secret:" .. name .. "}}"
    end
    return true
end

local function save(ui)
    local f = fresh_current()
    if f == nil or not keep_secrets(ui, f) then
        return
    end
    local text, _, code = read(f.path)
    if (f.missing and code ~= 2) or (not f.missing and text ~= f.text) then -- ENOENT
        mc.ui.message("REST", "The collection changed. Choose the request again in Collections")
        return
    end
    local new, req = apply(ui, f)
    if new ~= nil and write_file(f.path, new) then
        load_files()
        st.sel, st.draft = nil, nil
        select_line(f.path, req.line)
        show_tree()
        show_request()
        mc.ui.status("REST: saved in " .. f.name)
        return true
    end
end

-- Another request is about to come into the window: the changes of the one
-- there saved, or not wanted; false when the user stays with it, or it
-- could not be saved
local function leave()
    local r = rest:call("leave", {})
    local answer = r ~= nil and r.answer or "clean"
    if answer == "save" then
        return save(rest:call("get_request", {}) or {}) == true
    end
    return answer ~= "cancel"
end

-- leave() on the way to the request of id: its id after that, since a save
-- may put another file among those of the directory; nil to stay
local function leave_for(id)
    local fi, ri = (id or ""):match("^(%d+):(%d+)$")
    local f = fi and st.files[tonumber(fi)]
    if not leave() then
        return nil
    end
    for i, now in ipairs(st.files) do
        if f ~= nil and now.path == f.path then
            return i .. ":" .. ri
        end
    end
    return nil
end

local function send(ui)
    -- the text of the file at the moment, with the request as the window has it
    local f = fresh_current()
    if f == nil then
        return
    end
    local new, req, parsed = apply(ui, f)
    if new == nil then
        return
    end
    local scripts = httpfile.scripts(httpfile.lines(new), req)
    local err = st.api.send(parsed, req, st.dir_of(f.path), f.path, scripts)
    if err ~= nil then
        mc.ui.message("REST", err)
    else
        M.busy(true)
    end
end

-- A request sent and its response not come yet (TRUE), or come: Send blocked, a wheel on the
-- frame of the request; the screen drawn again when it comes
function M.busy(on)
    rest:call("busy", { busy = on and true or false })
end

local function new_request(id)
    local fi = tonumber((id or ""):match("^f?(%d+)")) or (st.sel and st.sel.file) or 1
    local target = st.files[fi]
    local path = target and target.path or st.dir .. "/requests.http"
    local name = ask("New request", "Its name, Folder / Name for a folder:", "New request")
    if name == nil or name == "" then
        return
    end
    local text, err, code = read(path)
    if text == nil and not (target == nil and code == 2) then -- ENOENT
        mc.ui.message("REST", "Cannot read " .. path .. ": " .. tostring(err))
        return
    end
    local new, line = httpfile.append(text or "", name, "GET", "https://")
    if not write_file(path, new) then
        return
    end
    load_files()
    select_line(path, line)
end

-- A command of curl pasted: its request in the window in place of the one
-- there, to be saved or not; the name, the scripts and the checks stay
local function paste_curl(text)
    local req, lost = curl.parse(text)
    if req == nil then
        mc.ui.message("REST", "The command of curl: " .. lost)
        return
    end
    local f, base = current()
    local target = f or st.draft or st.files[1]
    local block = { path = target and target.path or st.dir .. "/requests.http",
                    text = M.curl_block(req) }
    local parsed, err = httpfile.parse(block.text)
    if parsed == nil or parsed.requests[1] == nil then
        mc.ui.message("REST", "The command of curl: " .. (err and err.message or "no request"))
        return
    end
    local old = (base ~= nil or st.draft ~= nil) and rest:call("get_request", {}) or {}
    if base == nil and st.draft == nil then
        local name = ask("New request", "Its name, Folder / Name for a folder:", "New request")
        if name == nil or name == "" then
            return
        end
        st.draft = { name = name, path = block.path, file = target and target.name or "requests.http",
                     create = target == nil }
    end
    local id = st.sel and (st.sel.file .. ":" .. st.sel.req) or ""
    local ui = M.to_ui(block, parsed.requests[1], id)
    ui.title = (st.draft and st.draft.name) or (base and base.name) or old.title or ui.title
    -- the body as the command has it: one with "###" or "??" lines would not read back
    if ui.body_mode == "raw" then
        ui.body = req.body
    end
    ui.pre, ui.post, ui.checks = str(old.pre), str(old.post), str(old.checks)
    ui.unsaved = true
    rest:call("set_request", ui)
    if #lost > 0 then
        mc.ui.message("REST", "Not carried over from the command of curl:\n" .. table.concat(lost, "\n"))
    else
        mc.ui.status("REST: the request of the command of curl, F2 saves it")
    end
end

local function delete_request(id)
    -- the request found in the file as it is now, its lines there
    id = fresh_id(id)
    local fi, ri = (id or ""):match("^(%d+):(%d+)$")
    local f = fi and st.files[tonumber(fi)]
    local r = f and f.parsed.requests[tonumber(ri)]
    if r == nil then
        mc.ui.message("REST", "The collection changed. Choose the request again in Collections")
        return
    end
    if not confirm("Delete", "Delete the request " .. (r.name or r.url) .. "?") then
        return
    end
    -- the window is empty after that: the changes of another request in it are not lost
    if st.draft ~= nil or st.sel == nil or id ~= st.sel.file .. ":" .. st.sel.req then
        id = leave_for(id)
        f = id ~= nil and st.files[tonumber(id:match("^%d+"))] or nil
        r = f and f.parsed.requests[tonumber(ri)]
        if r == nil then
            return
        end
    end
    if read(f.path) ~= f.text then
        fresh_id(id)
        mc.ui.message("REST", "The collection changed. Choose the request again in Collections")
        return
    end
    if write_file(f.path, httpfile.remove(f.text, r)) then
        st.sel = nil
        load_files()
        return true
    end
end

local function on_event(args)
    if args.what == "close" then
        close_response()
        st.dir = nil
        st.draft = nil
        return
    end
    if args.what == "open" then
        st.dir = args.dir or st.dir or (os.getenv("PWD") or ".")
        load_files()
        st.sel, st.draft = nil, nil
        if st.files[1] ~= nil and #st.files[1].parsed.requests > 0 then
            st.sel = { file = 1, req = 1 }
        end
        show_tree()
        show_request()
        M.show_response(st.api.response())
        return
    end
    if st.dir == nil then
        return
    end
    local what = args.what
    if what == "tree" then
        -- the row of the tree is of the files as they were: changed since, the
        -- tree is made again and the request found in them as they are
        local id = fresh_id(args.id)
        local m = rest:call("modified", {})
        if id ~= nil and st.draft == nil and st.sel ~= nil and m ~= nil and m.modified
            and id == st.sel.file .. ":" .. st.sel.req then
            -- the one in the window, changed: it stays as it is
            return
        end
        id = id ~= nil and leave_for(id) or nil
        if select_id(id) then
            st.draft = nil
            show_request()
        end
    elseif what == "send" then
        if st.api.running() then
            st.api.cancel()
        else
            send(args.request or {})
        end
    elseif what == "save" then
        save(args.request or {})
    elseif what == "curl" then
        paste_curl(args.text or "")
    elseif what == "env" then
        st.api.choose_environment(st.dir)
        show_tree()
    elseif what == "file" then
        local fi, ri = (args.id or ""):match("^(%d+):?(%d*)$")
        local f = fi and st.files[tonumber(fi)] or st.files[tonumber((args.id or ""):match("^f(%d+)") or 0)]
        local r = f and ri ~= "" and f.parsed.requests[tonumber(ri)] or nil
        if f ~= nil then
            rest:call("show_file", { path = f.path, line = r and r.line or 1 })
        end
    elseif what == "new" then
        if not leave() then
            return
        end
        st.draft = nil
        new_request(args.id)
        show_tree()
        show_request()
        -- the new request in front, to be filled
        rest:call("open", {})
    elseif what == "delete" then
        if delete_request(args.id) then
            st.draft = nil
            show_tree()
            show_request()
        end
    end
end

------------------------------------------------------------------------

-- Listen to the windows.  api is what init.lua lends: send (file, request,
-- dir, path, scripts) -> err, running, cancel, response, body_lines,
-- environment, choose_environment (dir), history, dir_of
function M.attach(api)
    st = { api = api, dir_of = api.dir_of, files = {} }
    if not subscribed then
        rest:on("event", function(args)
            local ok, err = pcall(on_event, args)
            if not ok then
                mc.ui.message("REST", tostring(err))
            end
        end)
        viewer:on("closed", function(args)
            for name, id in pairs(tabs) do
                if id == args.id then
                    tabs[name] = nil
                    if name == "Body" then
                        rest:call("set_body", { window = 0 })
                    end
                end
            end
        end)
        subscribed = true
    end
end

-- F5 in the editor on the request at line of the file at path: when the file is
-- one of the client's, the request is chosen and shown in its window, and
-- true says its response is for the windows of the client; nil when the
-- user stays with the changed request in the window: nothing is to be sent
function M.select_at(path, line)
    if st == nil or st.dir == nil then
        return false
    end
    fresh_id()
    for fi, f in ipairs(st.files) do
        if f.path == path then
            local r = httpfile.at(f.parsed, line)
            for ri, req in ipairs(f.parsed.requests) do
                if req == r then
                    local id = leave_for(fi .. ":" .. ri)
                    if not select_id(id) then
                        return nil
                    end
                    st.draft = nil
                    show_request()
                    return true
                end
            end
            return false
        end
    end
    return false
end

-- The text of a block of a .http file for a request of curl: what in its
-- body would read as the start of another request is moved by a space
function M.curl_block(req)
    local out = {}
    if req.directives["no-redirect"] ~= nil then
        out[#out + 1] = "# @no-redirect\n"
    end
    if req.directives.timeout ~= nil then
        out[#out + 1] = "# @timeout " .. req.directives.timeout .. "\n"
    end
    local copy = {}
    for k, v in pairs(req) do
        copy[k] = v
    end
    if copy.body ~= nil then
        copy.body = (("\n" .. copy.body):gsub("\n###", "\n ###"):sub(2))
    end
    out[#out + 1] = httpfile.format(copy)
    return table.concat(out)
end

-- Whether the windows of the client are open
function M.is_open()
    return st ~= nil and st.dir ~= nil
end

-- A command of curl of the clipboard into the window of the request
function M.paste_curl(text)
    if st == nil or st.dir == nil then
        return false
    end
    paste_curl(text)
    return true
end

-- The request as the window has it, saved or not: the file, the request,
-- the path; nil when there is none
function M.request_now()
    if st == nil or st.dir == nil then
        return nil
    end
    local f = fresh_current()
    if f == nil then
        return nil
    end
    local new, req, parsed = apply(rest:call("get_request", {}) or {}, f)
    if new == nil then
        return nil
    end
    return parsed, req, f.path
end

-- Whether a window of the client has the focus: its keys are its own
function M.focused()
    local r = rest:call("focused", {})
    return r ~= nil and r.focused == true
end

return M
