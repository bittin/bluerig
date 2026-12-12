-- Collections of other clients made into .http files, and the report of a
-- run made into JUnit.
--
-- Each import gives the text of the .http file, the scripts that cannot go
-- there (kept as data, never run), and a report of what was lost on the way.

local jsonparse = require("jsonparse")
local checks = require("checks")

local M = {}

local NULL = checks.NULL

local function is_table(v)
    return type(v) == "table" and v ~= NULL
end

local function str(v)
    if v == nil or v == NULL then
        return nil
    end
    return tostring(v)
end

local function read_json(text)
    local roots, err = jsonparse.parse(text)
    if roots == nil then
        return nil, string.format("line %d: %s", err.line, err.message)
    end
    if roots[1] == nil then
        return nil, "no JSON in it"
    end
    return checks.value_of(roots[1])
end

-- One line of text: what a header or a request line may hold
local function one_line(s)
    return (tostring(s):gsub("[\r\n]+", " "))
end

local function sorted_keys(t)
    local keys = {}
    for k in pairs(t) do
        keys[#keys + 1] = k
    end
    table.sort(keys)
    return keys
end

------------------------------------------------------------------------
-- JSON written back, for the examples of OpenAPI

local function json_string(s)
    return '"' .. s:gsub('[%c"\\]', function(c)
        local named = { ['"'] = '\\"', ["\\"] = "\\\\", ["\n"] = "\\n", ["\r"] = "\\r", ["\t"] = "\\t" }
        return named[c] or string.format("\\u%04x", c:byte())
    end) .. '"'
end

local function is_list(t)
    local n = 0
    for _ in pairs(t) do
        n = n + 1
    end
    return n == #t
end

function M.json_encode(v, indent)
    indent = indent or ""
    if v == NULL or v == nil then
        return "null"
    elseif type(v) == "boolean" then
        return tostring(v)
    elseif type(v) == "number" then
        if math.type(v) == "integer" or v ~= math.floor(v) then
            return tostring(v)
        end
        return string.format("%d", v)
    elseif type(v) == "string" then
        return json_string(v)
    end
    local inner = indent .. "  "
    local parts = {}
    if next(v) ~= nil and is_list(v) then
        for _, item in ipairs(v) do
            parts[#parts + 1] = inner .. M.json_encode(item, inner)
        end
        return "[\n" .. table.concat(parts, ",\n") .. "\n" .. indent .. "]"
    end
    if next(v) == nil then
        return "{}"
    end
    for _, k in ipairs(sorted_keys(v)) do
        parts[#parts + 1] = inner .. json_string(tostring(k)) .. ": " .. M.json_encode(v[k], inner)
    end
    return "{\n" .. table.concat(parts, ",\n") .. "\n" .. indent .. "}"
end

------------------------------------------------------------------------
-- Postman, collections v2.0 and v2.1

local function postman_url(url)
    if type(url) == "string" then
        return url
    end
    if not is_table(url) then
        return nil
    end
    if str(url.raw) ~= nil then
        return str(url.raw)
    end
    -- the parts, when there is no raw
    local host = is_table(url.host) and table.concat(url.host, ".") or str(url.host) or ""
    local path = is_table(url.path) and table.concat(url.path, "/") or str(url.path) or ""
    local out = (str(url.protocol) and (url.protocol .. "://") or "") .. host .. "/" .. path
    if is_table(url.query) and #url.query > 0 then
        local q = {}
        for _, p in ipairs(url.query) do
            if p.disabled ~= true then
                q[#q + 1] = (str(p.key) or "") .. "=" .. (str(p.value) or "")
            end
        end
        out = out .. "?" .. table.concat(q, "&")
    end
    return out
end

local function kv_of(list, key)
    for _, p in ipairs(is_table(list) and list or {}) do
        if p.key == key then
            return str(p.value)
        end
    end
    return nil
end

-- The header of an auth of Postman; nil and why when there is none
local function postman_auth(auth)
    if not is_table(auth) or auth.type == "noauth" then
        return nil
    end
    if auth.type == "bearer" then
        return "Authorization: Bearer " .. (kv_of(auth.bearer, "token") or "{{token}}")
    elseif auth.type == "basic" then
        return "Authorization: Basic " .. (kv_of(auth.basic, "username") or "{{user}}") .. ":"
            .. (kv_of(auth.basic, "password") or "{{password}}")
    elseif auth.type == "digest" then
        return "Authorization: Digest " .. (kv_of(auth.digest, "username") or "{{user}}") .. " "
            .. (kv_of(auth.digest, "password") or "{{password}}")
    elseif auth.type == "apikey" and kv_of(auth.apikey, "in") ~= "query" then
        return (kv_of(auth.apikey, "key") or "X-API-Key") .. ": " .. (kv_of(auth.apikey, "value") or "{{apikey}}")
    end
    return nil, "the auth " .. tostring(auth.type) .. " is not carried over"
end

-- The headers and the body of a body of Postman
local function postman_body(body, lost, where)
    if not is_table(body) or body.disabled == true then
        return {}, nil
    end
    local mode = body.mode
    if mode == "raw" then
        local headers = {}
        local lang = is_table(body.options) and is_table(body.options.raw) and body.options.raw.language
        if lang == "json" then
            headers[1] = "Content-Type: application/json"
        elseif lang == "xml" then
            headers[1] = "Content-Type: application/xml"
        end
        return headers, str(body.raw)
    elseif mode == "urlencoded" then
        local pairs_of = {}
        for _, p in ipairs(is_table(body.urlencoded) and body.urlencoded or {}) do
            if p.disabled ~= true then
                pairs_of[#pairs_of + 1] = (str(p.key) or "") .. "=" .. (str(p.value) or "")
            end
        end
        return { "Content-Type: application/x-www-form-urlencoded" }, table.concat(pairs_of, "&")
    elseif mode == "formdata" then
        local lines = {}
        for _, p in ipairs(is_table(body.formdata) and body.formdata or {}) do
            if p.disabled ~= true then
                lines[#lines + 1] = "--BOUNDARY"
                if p.type == "file" then
                    local src = is_table(p.src) and str(p.src[1]) or str(p.src)
                    local name = (src or "file"):match("([^/\\]+)$") or "file"
                    lines[#lines + 1] = string.format('Content-Disposition: form-data; name="%s"; filename="%s"',
                        str(p.key) or "", name)
                    lines[#lines + 1] = ""
                    if src == nil then
                        lost[#lost + 1] = where .. ": a file of a form without its path"
                    end
                    lines[#lines + 1] = "< " .. (src or "./FILE")
                else
                    lines[#lines + 1] = string.format('Content-Disposition: form-data; name="%s"', str(p.key) or "")
                    lines[#lines + 1] = ""
                    lines[#lines + 1] = str(p.value) or ""
                end
            end
        end
        lines[#lines + 1] = "--BOUNDARY--"
        return { "Content-Type: multipart/form-data; boundary=BOUNDARY" }, table.concat(lines, "\n")
    elseif mode == "file" then
        local src = is_table(body.file) and str(body.file.src) or nil
        if src == nil then
            lost[#lost + 1] = where .. ": a body of a file without its path"
        end
        return {}, "< " .. (src or "./FILE")
    elseif mode == "graphql" and is_table(body.graphql) then
        local q = { query = str(body.graphql.query) or "" }
        local vars = body.graphql.variables
        if type(vars) == "string" and vars ~= "" then
            local parsed = read_json(vars)
            q.variables = parsed
        end
        return { "Content-Type: application/json" }, M.json_encode(q)
    end
    lost[#lost + 1] = where .. ": a body of mode " .. tostring(mode) .. " is not carried over"
    return {}, nil
end

local function postman_scripts(item, where, scripts)
    for _, ev in ipairs(is_table(item.event) and item.event or {}) do
        local exec = is_table(ev.script) and ev.script.exec or nil
        local code = is_table(exec) and table.concat(exec, "\n") or str(exec)
        if code ~= nil and code:match("%S") then
            scripts[#scripts + 1] = string.format("// %s, %s\n%s\n", where, tostring(ev.listen), code)
        end
    end
end

local function postman_items(items, prefix, out, lost, scripts, inherited_auth)
    for _, item in ipairs(is_table(items) and items or {}) do
        local name = one_line(str(item.name) or "request")
        local where = prefix ~= "" and (prefix .. " / " .. name) or name
        postman_scripts(item, where, scripts)
        local auth = is_table(item.auth) and item.auth or inherited_auth
        if is_table(item.item) then
            postman_items(item.item, where, out, lost, scripts, auth)
        elseif is_table(item.request) or type(item.request) == "string" then
            local req = type(item.request) == "string" and { url = item.request, method = "GET" } or item.request
            local url = postman_url(req.url)
            if url == nil or url == "" then
                lost[#lost + 1] = where .. ": no URL, not carried over"
            else
                local lines = { "### " .. where, one_line((str(req.method) or "GET"):upper() .. " " .. url) }
                local req_auth = is_table(req.auth) and req.auth or auth
                local header, why = postman_auth(req_auth)
                if header ~= nil then
                    lines[#lines + 1] = one_line(header)
                elseif why ~= nil then
                    lost[#lost + 1] = where .. ": " .. why
                end
                local body_headers, body = postman_body(req.body, lost, where)
                local content_type
                for _, h in ipairs(is_table(req.header) and req.header or {}) do
                    if h.disabled ~= true and str(h.key) ~= nil then
                        local line = one_line(h.key .. ": " .. (str(h.value) or ""))
                        if h.key:lower():match("^%s*content%-type%s*$") then
                            content_type = content_type or line
                        else
                            lines[#lines + 1] = line
                        end
                    end
                end
                if body_headers[1] and body_headers[1]:match("^Content%-Type: multipart/") then
                    -- The boundary must match the generated body.
                    content_type = body_headers[1]
                end
                if content_type or body_headers[1] then
                    lines[#lines + 1] = content_type or body_headers[1]
                end
                if body ~= nil and body ~= "" then
                    lines[#lines + 1] = ""
                    -- a line ### of a body would start a request
                    lines[#lines + 1] = (body:gsub("\r\n", "\n"):gsub("^###", " ###"):gsub("\n###", "\n ###"))
                end
                out[#out + 1] = table.concat(lines, "\n")
                if url:find("{{%$") then
                    lost[#lost + 1] = where .. ": the dynamic variables {{$...}} of Postman have no value here"
                end
            end
        end
    end
end

-- A collection of Postman: { http, scripts, report }, or nil and why
function M.postman(text)
    local c, err = read_json(text)
    if c == nil then
        return nil, err
    end
    if not is_table(c) or not is_table(c.item) then
        return nil, "not a collection of Postman: no item"
    end
    local schema = is_table(c.info) and str(c.info.schema) or ""
    if schema ~= "" and not schema:find("v2%.") then
        return nil, "a collection of Postman v2.0 or v2.1 is read, not " .. schema
    end
    local out, lost, scripts = {}, {}, {}
    local head = { "# Imported from the collection of Postman "
        .. one_line(is_table(c.info) and str(c.info.name) or "") }
    for _, v in ipairs(is_table(c.variable) and c.variable or {}) do
        if str(v.key) ~= nil and str(v.key):match("^[%a_][%w_]*$") then
            head[#head + 1] = "@" .. v.key .. " = " .. one_line(str(v.value) or "")
        elseif str(v.key) ~= nil then
            lost[#lost + 1] = "the variable " .. v.key .. ": not a name a .http file takes"
        end
    end
    postman_scripts(c, "the collection", scripts)
    postman_items(c.item, "", out, lost, scripts, is_table(c.auth) and c.auth or nil)
    if #scripts > 0 then
        lost[#lost + 1] = string.format("%d %s of Postman not run here: kept apart, as text", #scripts,
            #scripts == 1 and "script" or "scripts")
    end
    return {
        http = table.concat(head, "\n") .. "\n\n" .. table.concat(out, "\n\n") .. "\n",
        scripts = #scripts > 0 and table.concat(scripts, "\n") or nil,
        report = lost, count = #out,
    }
end

------------------------------------------------------------------------
-- OpenAPI 3, in JSON

local METHODS = { "get", "put", "post", "delete", "options", "head", "patch", "trace" }

local function example_of(media)
    if not is_table(media) then
        return nil
    end
    if media.example ~= nil then
        return media.example
    end
    if is_table(media.examples) then
        for _, k in ipairs(sorted_keys(media.examples)) do
            local e = media.examples[k]
            if is_table(e) and e.value ~= nil then
                return e.value
            end
        end
    end
    if is_table(media.schema) and media.schema.example ~= nil then
        return media.schema.example
    end
    return nil
end

-- A description of OpenAPI 3 in JSON: { http, report }, or nil and why
function M.openapi(text)
    if text:match("^%s*[%a_]") or text:match("^%s*%-%-%-") then
        return nil, "YAML is not read: convert the description to JSON first"
    end
    local d, err = read_json(text)
    if d == nil then
        return nil, err
    end
    if not is_table(d) or str(d.openapi) == nil or not str(d.openapi):match("^3%.") then
        if is_table(d) and d.swagger ~= nil then
            return nil, "Swagger 2.0 is not read: convert it to OpenAPI 3 first"
        end
        return nil, "not a description of OpenAPI 3"
    end
    local lost = {}
    local base = is_table(d.servers) and is_table(d.servers[1]) and str(d.servers[1].url) or nil
    local head = { "# Imported from the description of OpenAPI "
        .. one_line(is_table(d.info) and (str(d.info.title) or "") or "") }
    if base == nil then
        lost[#lost + 1] = "no server: {{baseUrl}} has to be given"
        base = "http://localhost"
    end
    head[#head + 1] = "@baseUrl = " .. one_line(base:gsub("/$", ""))

    local out = {}
    local paths = is_table(d.paths) and d.paths or {}
    for _, path in ipairs(sorted_keys(paths)) do
        local item = paths[path]
        for _, method in ipairs(METHODS) do
            local op = is_table(item) and item[method] or nil
            if is_table(op) then
                local where = method:upper() .. " " .. path
                local title = str(op.summary) or str(op.operationId) or where
                local url = "{{baseUrl}}" .. path:gsub("{([%w_%.%-]+)}", "{{%1}}")
                local query, headers = {}, {}
                local params = {}
                for _, p in ipairs(is_table(item.parameters) and item.parameters or {}) do
                    params[#params + 1] = p
                end
                for _, p in ipairs(is_table(op.parameters) and op.parameters or {}) do
                    params[#params + 1] = p
                end
                for _, p in ipairs(params) do
                    if is_table(p) and p["$ref"] ~= nil then
                        lost[#lost + 1] = where .. ": a parameter by $ref is not followed"
                    elseif is_table(p) and str(p.name) ~= nil then
                        local var = p.name:gsub("[^%w_]", "_")
                        if p["in"] == "query" then
                            query[#query + 1] = p.name .. "={{" .. var .. "}}"
                        elseif p["in"] == "header" then
                            headers[#headers + 1] = p.name .. ": {{" .. var .. "}}"
                        elseif p["in"] == "cookie" then
                            lost[#lost + 1] = where .. ": the cookie " .. p.name .. " is not set"
                        end
                    end
                end
                if #query > 0 then
                    url = url .. "?" .. table.concat(query, "&")
                end
                local lines = { "### " .. one_line(title), method:upper() .. " " .. url }
                for _, h in ipairs(headers) do
                    lines[#lines + 1] = h
                end
                local rb = op.requestBody
                if is_table(rb) and rb["$ref"] ~= nil then
                    lost[#lost + 1] = where .. ": a body by $ref is not followed"
                elseif is_table(rb) and is_table(rb.content) then
                    local ctype = is_table(rb.content["application/json"]) and "application/json"
                        or sorted_keys(rb.content)[1]
                    lines[#lines + 1] = "Content-Type: " .. ctype
                    local example = example_of(rb.content[ctype])
                    lines[#lines + 1] = ""
                    if example == nil then
                        lost[#lost + 1] = where .. ": no example of its body: {} instead"
                        lines[#lines + 1] = "{}"
                    elseif type(example) == "string" and ctype ~= "application/json" then
                        lines[#lines + 1] = example
                    else
                        lines[#lines + 1] = M.json_encode(example)
                    end
                end
                out[#out + 1] = table.concat(lines, "\n")
            end
        end
    end
    if #out == 0 then
        return nil, "no operation in its paths"
    end
    return { http = table.concat(head, "\n") .. "\n\n" .. table.concat(out, "\n\n") .. "\n",
             report = lost, count = #out }
end

------------------------------------------------------------------------
-- JUnit

local function xml(s)
    return (tostring(s):gsub("[<>&\"']", { ["<"] = "&lt;", [">"] = "&gt;", ["&"] = "&amp;",
                                         ['"'] = "&quot;", ["'"] = "&apos;" })
        :gsub("[%z\1-\8\11\12\14-\31]", "?"))
end

-- The results of a run, { { line, label, status, ms, error, verdicts } },
-- as a testsuite of JUnit
function M.junit(name, results, stamp)
    local failures, errors, total_ms = 0, 0, 0
    local cases = {}
    for _, r in ipairs(results) do
        local body = {}
        if r.error ~= nil then
            errors = errors + 1
            body[#body + 1] = string.format('    <error message="%s"/>', xml(r.error))
        else
            local failed = {}
            for _, v in ipairs(r.verdicts or {}) do
                if not v.ok then
                    failed[#failed + 1] = string.format("line %d: %s (%s)", v.line, v.text, tostring(v.why))
                end
            end
            if #failed > 0 then
                failures = failures + 1
                body[#body + 1] = string.format('    <failure message="%s">%s</failure>',
                    xml(failed[1]), xml(table.concat(failed, "\n")))
            end
        end
        total_ms = total_ms + (r.ms or 0)
        cases[#cases + 1] = string.format('  <testcase classname="%s" name="%s" time="%.3f">%s%s</testcase>',
            xml(name), xml(string.format("line %d: %s", r.line, r.label)), (r.ms or 0) / 1000,
            #body > 0 and "\n" or "", #body > 0 and (table.concat(body, "\n") .. "\n  ") or "")
    end
    return string.format('<?xml version="1.0" encoding="UTF-8"?>\n'
        .. '<testsuite name="%s" tests="%d" failures="%d" errors="%d" time="%.3f" timestamp="%s">\n%s\n</testsuite>\n',
        xml(name), #results, failures, errors, total_ms / 1000, xml(stamp or ""), table.concat(cases, "\n"))
end

return M
