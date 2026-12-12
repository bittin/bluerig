-- A command of curl made into a request of a .http file, and a request made
-- into a command of curl.

local M = {}

-- The options that take a value and have nothing to do with the request
-- here; those with a letter by it
local IGNORED_VALUE = {
    output = true, ["write-out"] = true, ["cookie-jar"] = true, ["connect-timeout"] = true,
    retry = true, ["retry-delay"] = true, ["retry-max-time"] = true, stderr = true, trace = true,
    ["trace-ascii"] = true, ["max-redirs"] = true, ["speed-limit"] = true, ["speed-time"] = true,
    ["dump-header"] = true, ["limit-rate"] = true, ["keepalive-time"] = true,
    ["parallel-max"] = true, ["rate"] = true,
}

-- Those that take a value and change how the request goes: told as lost
local LOST_VALUE = {
    proxy = true, ["proxy-user"] = true, cacert = true, capath = true, cert = true,
    ["cert-type"] = true, key = true, ["key-type"] = true, pass = true, resolve = true,
    ["connect-to"] = true, interface = true, ["unix-socket"] = true, config = true,
    ["aws-sigv4"] = true, ciphers = true, ["tls-max"] = true, socks5 = true,
    ["socks5-hostname"] = true, noproxy = true, ["doh-url"] = true, ["dns-servers"] = true,
}

local TAKEN_VALUE = {
    request = true, header = true, data = true, ["data-ascii"] = true, ["data-binary"] = true,
    ["data-raw"] = true, ["data-urlencode"] = true, json = true, form = true,
    ["form-string"] = true, user = true, ["user-agent"] = true, referer = true, cookie = true,
    url = true, ["max-time"] = true, ["upload-file"] = true, ["oauth2-bearer"] = true,
    range = true, ["url-query"] = true,
}

local LOST_FLAG = { insecure = true, netrc = true, ntlm = true, negotiate = true, anyauth = true,
                    next = true }

local IGNORED_FLAG = {
    silent = true, ["show-error"] = true, verbose = true, include = true,
    fail = true, ["fail-with-body"] = true, globoff = true, ["remote-name"] = true,
    ["no-buffer"] = true, ["junk-session-cookies"] = true, ["remote-header-name"] = true,
    disable = true, ipv4 = true, ipv6 = true, append = true, ["list-only"] = true,
    ["remote-time"] = true, ["progress-bar"] = true, ["no-progress-meter"] = true,
    compressed = true, ["retry-connrefused"] = true,
}

local SHORT = {
    X = "request", H = "header", d = "data", F = "form", u = "user", A = "user-agent",
    e = "referer", b = "cookie", m = "max-time", T = "upload-file", r = "range", G = "get",
    I = "head", o = "output", w = "write-out", c = "cookie-jar", D = "dump-header",
    x = "proxy", U = "proxy-user", E = "cert", K = "config", k = "insecure", n = "netrc",
    L = "location", s = "silent", S = "show-error", v = "verbose", i = "include", f = "fail",
    g = "globoff", O = "remote-name", ["0"] = "http1.0", N = "no-buffer", j = "junk-session-cookies",
    J = "remote-header-name", q = "disable", Y = "speed-limit", y = "speed-time",
    ["4"] = "ipv4", ["6"] = "ipv6", a = "append", l = "list-only", R = "remote-time",
    [":"] = "next", ["#"] = "progress-bar",
}

-- Whether a text is a command of curl
function M.is_curl(text)
    return text ~= nil and text:match("^%s*%$?%s*curl%s") ~= nil
end

local ANSI = { n = "\n", t = "\t", r = "\r", a = "\a", b = "\b", f = "\f", v = "\v", e = "\27",
               E = "\27" }

-- The words of a command as a shell of POSIX reads them, up to its end, a
-- pipe or a redirection; nil and why when a quote is not closed
local function words_of(text)
    local words = {}
    local word = nil
    local i, len = 1, #text
    local function add(s)
        word = (word or "") .. s
    end
    local function flush()
        if word ~= nil then
            words[#words + 1] = word
            word = nil
        end
    end
    while i <= len do
        local c = text:sub(i, i)
        if c == "\\" then
            local brk = text:match("^\\[ \t]*\r?\n()", i)
            if brk ~= nil then
                i = brk
            elseif word == nil and text:match("^\\%s", i) then
                -- the end of a line become a space as it was pasted in a field of one line
                i = i + 2
            else
                add(text:sub(i + 1, i + 1))
                i = i + 2
            end
        elseif c == "'" then
            local close = text:find("'", i + 1, true)
            if close == nil then
                return nil, "a ' is not closed"
            end
            add(text:sub(i + 1, close - 1))
            i = close + 1
        elseif c == '"' then
            add("")
            i = i + 1
            while true do
                local d = text:sub(i, i)
                if d == "" then
                    return nil, 'a " is not closed'
                elseif d == '"' then
                    i = i + 1
                    break
                elseif d == "\\" then
                    local n = text:sub(i + 1, i + 1)
                    local brk = text:match("^\\\r?\n()", i)
                    if brk ~= nil then
                        i = brk
                    else
                        add(n:match('^["\\$`]$') and n or ("\\" .. n))
                        i = i + 2
                    end
                else
                    add(d)
                    i = i + 1
                end
            end
        elseif c == "$" and text:sub(i + 1, i + 1) == "'" then
            -- $'...' of bash, as browsers copy it
            add("")
            i = i + 2
            while true do
                local d = text:sub(i, i)
                if d == "" then
                    return nil, "a $' is not closed"
                elseif d == "'" then
                    i = i + 1
                    break
                elseif d == "\\" then
                    local n = text:sub(i + 1, i + 1)
                    local hex = text:match("^x(%x%x?)", i + 1)
                    local u = text:match("^u(%x%x?%x?%x?)", i + 1)
                    local oct = text:match("^([0-7][0-7]?[0-7]?)", i + 1)
                    if hex ~= nil then
                        add(string.char(tonumber(hex, 16)))
                        i = i + 2 + #hex
                    elseif u ~= nil then
                        local code = tonumber(u, 16)
                        local low = code >= 0xD800 and code < 0xDC00
                            and text:match("^\\u([Dd][C-Fc-f]%x%x)", i + 2 + #u)
                        i = i + 2 + #u
                        if low then
                            code = 0x10000 + ((code - 0xD800) << 10) + (tonumber(low, 16) - 0xDC00)
                            i = i + 6
                        end
                        add(utf8.char(code))
                    elseif oct ~= nil then
                        add(string.char(tonumber(oct, 8) & 255))
                        i = i + 1 + #oct
                    else
                        add(ANSI[n] or n)
                        i = i + 2
                    end
                else
                    add(d)
                    i = i + 1
                end
            end
        elseif c == "\n" then
            flush()
            -- a line of its own after the command is another command
            if #words > 0 then
                break
            end
            i = i + 1
        elseif c:match("%s") then
            flush()
            i = i + 1
        elseif c == "|" or c == ";" or c == ">" or c == "<" then
            if word ~= nil and c == ">" and word:match("^%d$") then
                word = nil  -- 2>
            end
            break
        elseif c == "&" and (word == nil or text:match("^&[&%s]", i) or i == len) then
            break
        else
            add(c)
            i = i + 1
        end
    end
    flush()
    return words
end

local function percent(s)
    return (s:gsub("[^%w%-._~]", function(c)
        return string.format("%%%02X", c:byte())
    end))
end

local function one_line(s)
    return (s:gsub("[\r\n]+", " "):gsub("^%s+", ""):gsub("%s+$", ""))
end

-- The value of --data-urlencode: "name=text", "=text" or "text"
local function urlencode_data(value)
    local at = value:find("[=@]")
    if at == nil then
        return percent(value)
    elseif value:sub(at, at) == "@" then
        return nil
    end
    local name = value:sub(1, at - 1)
    return (name ~= "" and (name .. "=") or "") .. percent(value:sub(at + 1))
end

-- The form of -F as the body of multipart/form-data, and its boundary
local function multipart(form, lost)
    local all = {}
    for _, f in ipairs(form) do
        all[#all + 1] = f.value
    end
    all = table.concat(all, "\n")
    local boundary = "BOUNDARY"
    while all:find(boundary, 1, true) do
        boundary = boundary .. "X"
    end
    local lines = {}
    for _, f in ipairs(form) do
        local name, value = f.value:match("^([^=]*)=(.*)$")
        if name == nil then
            lost[#lost + 1] = "-F " .. f.value
        else
            local path, ctype, filename
            local head = 'Content-Disposition: form-data; name="' .. name .. '"'
            if not f.plain then
                -- name=value;type=...;filename=...
                local rest = value
                while true do
                    local before, k, v = rest:match("^(.*);%s*(%l+)=([^;]*)$")
                    if k == "type" then
                        ctype = v
                    elseif k == "filename" then
                        filename = v:gsub('^"(.*)"$', "%1")
                    else
                        break
                    end
                    rest = before
                end
                value = rest
                path = value:match("^[@<](.+)$")
                if path ~= nil then
                    path = path:gsub('^"(.*)"$', "%1")
                    if value:sub(1, 1) == "@" then
                        filename = filename or path:match("([^/]+)$")
                    end
                else
                    value = value:gsub('^"(.*)"$', "%1")
                end
            end
            lines[#lines + 1] = "--" .. boundary
            lines[#lines + 1] = head .. (filename and ('; filename="' .. filename .. '"') or "")
            if ctype ~= nil then
                lines[#lines + 1] = "Content-Type: " .. ctype
            end
            lines[#lines + 1] = ""
            lines[#lines + 1] = path ~= nil and ("< " .. path) or value
        end
    end
    lines[#lines + 1] = "--" .. boundary .. "--"
    return table.concat(lines, "\n"), boundary
end

-- The request of a command of curl, as httpfile.format () takes it: { method,
-- url, version, headers, body, checks, directives }, and the list of what
-- of the command could not go into it; nil and why when it does not read
function M.parse(text)
    if not M.is_curl(text) then
        return nil, "not a command of curl"
    end
    local words, werr = words_of((text:gsub("^%s*%$?%s*", "")))
    if words == nil then
        return nil, werr
    end
    local lost = {}
    local req = { headers = {}, checks = {}, directives = {} }
    local data, form = {}, {}
    local opts = {}
    local suppressed = {}
    local urls = {}

    local function header(name, value)
        req.headers[#req.headers + 1] = { name = name, value = one_line(value) }
    end
    local function has(name)
        for _, h in ipairs(req.headers) do
            if h.name:lower() == name then
                return true
            end
        end
        return false
    end

    local function option(name, value, as)
        if name == "request" then
            req.method = value
        elseif name == "url" then
            urls[#urls + 1] = value
        elseif name == "header" then
            local hname, hvalue = value:match("^([^:%s]+)%s*:%s*(.-)%s*$")
            local empty = value:match("^([^:;%s]+);%s*$")
            if empty ~= nil then
                header(empty, "")
            elseif hname == nil or hname:sub(1, 1) == "@" then
                lost[#lost + 1] = as .. " " .. value
            elseif hvalue == "" then
                suppressed[hname:lower()] = true
            elseif hvalue ~= "" and hname:lower() ~= "accept-encoding"
                and hname:lower() ~= "content-length" then
                -- These two headers are libcurl's.
                header(hname, hvalue)
            end
        elseif name == "data" or name == "data-ascii" or name == "data-binary" then
            if value:sub(1, 1) == "@" then
                data[#data + 1] = { file = value:sub(2) }
            else
                data[#data + 1] = { text = value }
            end
        elseif name == "data-raw" then
            data[#data + 1] = { text = value }
        elseif name == "json" then
            opts.json = true
            data[#data + 1] = value:sub(1, 1) == "@" and { file = value:sub(2) } or { text = value }
        elseif name == "data-urlencode" then
            local encoded = urlencode_data(value)
            if encoded == nil then
                lost[#lost + 1] = as .. " " .. value
            else
                data[#data + 1] = { text = encoded }
            end
        elseif name == "url-query" then
            local encoded = value:sub(1, 1) == "+" and value:sub(2) or urlencode_data(value)
            if encoded == nil then
                lost[#lost + 1] = as .. " " .. value
            else
                opts.query = (opts.query and (opts.query .. "&") or "") .. encoded
            end
        elseif name == "form" then
            form[#form + 1] = { value = value }
        elseif name == "form-string" then
            form[#form + 1] = { value = value, plain = true }
        elseif name == "user" then
            opts.user = value
        elseif name == "oauth2-bearer" then
            header("Authorization", "Bearer " .. value)
        elseif name == "user-agent" then
            header("User-Agent", value)
        elseif name == "referer" then
            header("Referer", (value:gsub(";auto$", "")))
        elseif name == "range" then
            header("Range", "bytes=" .. value)
        elseif name == "cookie" then
            if value:find("=", 1, true) then
                header("Cookie", value)
            else
                lost[#lost + 1] = as .. " " .. value
            end
        elseif name == "max-time" then
            if tonumber(value) ~= nil then
                req.directives.timeout = value
            end
        elseif name == "upload-file" then
            opts.upload = value
        elseif LOST_VALUE[name] then
            lost[#lost + 1] = as .. " " .. value
        end
    end
    local function flag(name, as)
        if name == "get" or name == "head" or name == "digest" or name == "location" then
            opts[name] = true
        elseif name == "no-location" then
            opts.location = false
        elseif name == "http1.0" or name == "http1.1" then
            req.version = name:sub(5)
        elseif name == "http2" then
            req.version = "2"
        elseif LOST_FLAG[name] then
            lost[#lost + 1] = as
        elseif not IGNORED_FLAG[name] then
            return "unknown option " .. as
        end
    end
    local function takes_value(name)
        return TAKEN_VALUE[name] or LOST_VALUE[name] or IGNORED_VALUE[name]
    end

    local i = 2
    local only_words = false
    while i <= #words do
        local w = words[i]
        if only_words or w == "-" or w:sub(1, 1) ~= "-" then
            urls[#urls + 1] = w
        elseif w == "--" then
            only_words = true
        elseif w:sub(1, 2) == "--" then
            local name, value = w:sub(3), nil
            if name:match("^[^=]+=") then
                name, value = name:match("^([^=]+)=(.*)$")
            end
            if takes_value(name) then
                if value == nil then
                    i = i + 1
                    value = words[i]
                end
                if value == nil then
                    return nil, w .. " without its value"
                end
                option(name, value, "--" .. name)
            else
                local err = flag(name, "--" .. name)
                if err ~= nil then
                    return nil, err
                end
            end
        else
            -- letters together: -sSL, -XPOST
            local k = 2
            while k <= #w do
                local letter = w:sub(k, k)
                local name = SHORT[letter] or letter
                if takes_value(name) then
                    local value = w:sub(k + 1)
                    if value == "" then
                        i = i + 1
                        value = words[i]
                    end
                    if value == nil then
                        return nil, "-" .. letter .. " without its value"
                    end
                    option(name, value, "-" .. letter)
                    break
                end
                local err = flag(name, "-" .. letter)
                if err ~= nil then
                    return nil, err
                end
                k = k + 1
            end
        end
        i = i + 1
    end

    if #urls == 0 then
        return nil, "no URL in the command"
    end
    for k = 2, #urls do
        lost[#lost + 1] = urls[k]
    end
    req.url = urls[1]:gsub("%s", function(c) return string.format("%%%02X", c:byte()) end)
    if not req.url:match("^%a[%w+.-]*://") and not req.url:match("^{{") then
        req.url = "http://" .. req.url
    end
    if not opts.location then
        req.directives["no-redirect"] = ""
    end

    if opts.user ~= nil and not has("authorization") then
        local user, password = opts.user:match("^([^:]*):(.*)$")
        user, password = user or opts.user, password or ""
        header("Authorization", opts.digest and ("Digest " .. user .. " " .. password)
            or ("Basic " .. user .. ":" .. password))
    end

    -- the body
    local method = "GET"
    local query = opts.query
    if #form > 0 then
        method = "POST"
        local body, boundary = multipart(form, lost)
        req.body = body
        for k = #req.headers, 1, -1 do
            if req.headers[k].name:lower() == "content-type" then
                table.remove(req.headers, k)  -- its boundary is not that of the body
            end
        end
        header("Content-Type", "multipart/form-data; boundary=" .. boundary)
    elseif opts.upload ~= nil then
        method = "PUT"
        req.body = "< " .. opts.upload
    elseif #data > 0 then
        local texts = {}
        for _, d in ipairs(data) do
            if d.file == nil then
                texts[#texts + 1] = d.text
            elseif #data > 1 or opts.get then
                lost[#lost + 1] = "-d @" .. d.file
            end
        end
        local joined = table.concat(texts, opts.json and "" or "&")
        if opts.get then
            query = (query and (query .. "&") or "") .. joined
        else
            method = "POST"
            req.body = #data == 1 and data[1].file ~= nil and ("< " .. data[1].file) or joined
            if opts.json then
                if not has("content-type") and not suppressed["content-type"] then
                    header("Content-Type", "application/json")
                end
                if not has("accept") and not suppressed.accept then header("Accept", "application/json") end
            elseif not has("content-type") and not suppressed["content-type"] then
                header("Content-Type", "application/x-www-form-urlencoded")
            end
        end
    end
    if query ~= nil and query ~= "" then
        query = query:gsub("%s", "%%20")
        req.url = req.url .. (req.url:find("?", 1, true) and "&" or "?") .. query
    end
    req.method = req.method or (opts.head and "HEAD") or method
    if not req.method:match("^%a+$") then
        return nil, "no such method: " .. req.method
    end
    return req, lost
end

------------------------------------------------------------------------

local function quote(s)
    if s:match("^[%w%-._~/:=@%%+,]+$") then
        return s
    end
    return "'" .. s:gsub("'", "'\\''") .. "'"
end

-- The command of curl of a request as httpfile.resolve () gives it with
-- raw_auth; body_file the path of the file that is its body, nil for none.
-- nil and why when it cannot be a command.
function M.format(spec, body_file)
    if (spec.body or ""):find("\0", 1, true) then
        return nil, "The body holds bytes that a command line cannot have"
    end
    local parts = {}
    local function add(...)
        parts[#parts + 1] = table.concat({ ... }, " ")
    end
    local has_body = body_file ~= nil or (spec.body ~= nil and spec.body ~= "")
    local has_type = false
    local first = "curl"
    if spec.redirect == nil or spec.redirect.follow ~= false then
        first = first .. " -L"
    end
    if spec.url:find("[%[%]{}]") then
        first = first .. " -g"
    end
    if spec.method == "HEAD" and not has_body then
        first = first .. " -I"
    elseif spec.method ~= (has_body and "POST" or "GET") then
        first = first .. " -X " .. quote(spec.method)
    end
    add(first, quote(spec.url))
    if spec.http_version == "1.0" or spec.http_version == "1.1" then
        add("--http" .. spec.http_version)
    elseif spec.http_version == "2" then
        add("--http2")
    end
    if spec.timeout_ms ~= nil then
        add("-m", string.format("%g", spec.timeout_ms / 1000))
    end
    if spec.auth ~= nil then
        add("--digest -u", quote(spec.auth.user .. ":" .. spec.auth.password))
    end
    for _, h in ipairs(spec.headers) do
        local basic = h.name:lower() == "authorization" and h.value:match("^[Bb][Aa][Ss][Ii][Cc]%s+(.+)$")
        if basic and not basic:find(":", 1, true) and basic:match("^%S+%s+%S") then
            basic = basic:gsub("%s+", ":", 1)
        end
        has_type = has_type or h.name:lower() == "content-type"
        if basic and basic:find(":", 1, true) then
            add("-u", quote(basic))
        else
            add("-H", quote(h.value ~= "" and (h.name .. ": " .. h.value) or (h.name .. ";")))
        end
    end
    if has_body then
        if not has_type then
            add("-H 'Content-Type:'")  -- none, not the one curl would add
        end
        if body_file ~= nil then
            add("--data-binary", quote("@" .. body_file))
        else
            add("--data-raw", quote(spec.body))
        end
    end
    return table.concat(parts, " \\\n  ")
end

return M
