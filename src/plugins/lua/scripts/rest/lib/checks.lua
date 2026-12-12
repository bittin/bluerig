-- What a response is checked against, and what it gives the requests after
-- it; the files of the environments and of the secrets.
--
-- A check, after ??:
--   status == 200            duration < 500            body contains "ok"
--   header content-type contains json                 header etag exists
--   json $.items[0].id == 7  json $.name matches ^A
-- the operators ==, !=, <, <=, >, >= (numbers when both sides are),
-- contains, matches (a pattern of Lua), exists.  A value given on, after
-- >> name =, is any of these subjects: json $.token, header location...

local jsonparse = require("jsonparse")

local M = {}

------------------------------------------------------------------------
-- JSON

local function decode_string(raw)
    local s = raw:sub(2, -2)
    local out = {}
    local i = 1
    while i <= #s do
        local c = s:sub(i, i)
        if c ~= "\\" then
            out[#out + 1] = c
            i = i + 1
        else
            local e = s:sub(i + 1, i + 1)
            local simple = { ['"'] = '"', ["\\"] = "\\", ["/"] = "/", b = "\b", f = "\f",
                             n = "\n", r = "\r", t = "\t" }
            if simple[e] ~= nil then
                out[#out + 1] = simple[e]
                i = i + 2
            elseif e == "u" then
                local code = tonumber(s:sub(i + 2, i + 5), 16) or 63
                i = i + 6
                -- a pair of surrogates is one character
                if code >= 0xD800 and code <= 0xDBFF and s:sub(i, i + 1) == "\\u" then
                    local low = tonumber(s:sub(i + 2, i + 5), 16)
                    if low ~= nil and low >= 0xDC00 and low <= 0xDFFF then
                        code = 0x10000 + (code - 0xD800) * 0x400 + (low - 0xDC00)
                        i = i + 6
                    end
                end
                if code >= 0xD800 and code <= 0xDFFF then
                    code = 0xFFFD
                end
                out[#out + 1] = utf8.char(code)
            else
                out[#out + 1] = e
                i = i + 2
            end
        end
    end
    return table.concat(out)
end

-- The value of a node as Lua has it: a string, a number, a boolean, M.NULL,
-- or a table.
M.NULL = setmetatable({}, { __tostring = function() return "null" end })

function M.value_of(node)
    if node.t == "string" then
        return decode_string(node.raw)
    elseif node.t == "number" then
        return tonumber(node.raw)
    elseif node.t == "literal" then
        if node.raw == "true" then
            return true
        elseif node.raw == "false" then
            return false
        end
        return M.NULL
    elseif node.t == "array" then
        local list = {}
        for i, item in ipairs(node.items) do
            list[i] = M.value_of(item)
        end
        return list
    end
    local object = {}
    for _, member in ipairs(node.members) do
        object[member.value.name] = M.value_of(member.value)
    end
    return object
end

-- The node at path in the first value of roots: $.a.b, $.a[0], $["a b"].
-- nil and why when it is not there.
function M.json_at(roots, path)
    local node = roots[1]
    if node == nil then
        return nil, "no JSON"
    end
    if path:sub(1, 1) ~= "$" then
        return nil, "a path starts with $"
    end
    local pos = 2
    while pos <= #path do
        local key, index, stop
        if path:sub(pos, pos) == "." then
            key, stop = path:match("^([%w_%-]+)()", pos + 1)
        elseif path:sub(pos, pos + 1) == "[\"" then
            key, stop = path:match('^%["([^"]*)"%]()', pos)
        elseif path:sub(pos, pos) == "[" then
            index, stop = path:match("^%[(%d+)%]()", pos)
        end
        if stop == nil then
            return nil, "cannot read the path at " .. path:sub(pos)
        end
        if key ~= nil then
            local found
            if node.t == "object" then
                for _, member in ipairs(node.members) do
                    if member.value.name == key then
                        found = member.value
                    end
                end
            end
            if found == nil then
                return nil, "no " .. key .. " in " .. path:sub(1, pos - 1)
            end
            node = found
        else
            local n = tonumber(index)
            if node.t ~= "array" or node.items[n + 1] == nil then
                return nil, "no [" .. index .. "] in " .. path:sub(1, pos - 1)
            end
            node = node.items[n + 1]
        end
        pos = stop
    end
    return node
end

------------------------------------------------------------------------
-- The subjects of a response

local function header_of(response, name)
    for _, h in ipairs(response.headers or {}) do
        if h.name:lower() == name:lower() then
            return h.value
        end
    end
    return nil
end

-- The value of a subject, as text, and the rest of the line; nil, the rest
-- and why when there is none.
local function subject(response, text)
    local word, rest = text:match("^(%S+)%s*(.-)$")
    if word == "status" then
        return tostring(response.status), rest
    elseif word == "duration" then
        return tostring(math.floor(response.ms + 0.5)), rest
    elseif word == "body" then
        return response.body or "", rest
    elseif word == "header" then
        local name
        name, rest = rest:match("^(%S+)%s*(.-)$")
        if name == nil then
            return nil, "", "header and its name"
        end
        local value = header_of(response, name)
        if value == nil then
            return nil, rest, "no header " .. name
        end
        return value, rest
    elseif word == "json" then
        local path
        path, rest = rest:match("^(%S+)%s*(.-)$")
        if path == nil then
            return nil, "", "json and a path, $.id for one"
        end
        if response.roots == nil then
            local roots = response.body ~= nil and jsonparse.parse(response.body) or nil
            response.roots = roots or false
        end
        if response.roots == false then
            return nil, rest, "the body is not JSON"
        end
        local node, why = M.json_at(response.roots, path)
        if node == nil then
            return nil, rest, why
        end
        if node.t == "number" then
            return node.raw, rest
        end
        local value = M.value_of(node)
        if type(value) == "table" and value ~= M.NULL then
            return node.t == "array" and "[array]" or "{object}", rest
        end
        return tostring(value), rest
    end
    return nil, rest, "no subject " .. tostring(word)
end

local function unquote(s)
    return s:match('^"(.*)"$') or s:match("^'(.*)'$") or s
end

-- A decimal's sign, significant digits and the position of its decimal point.
local function decimal(text)
    local mantissa, exponent = text:match("^([+-]?[%d.]+)[eE]([+-]?%d+)$")
    mantissa = mantissa or text
    local sign, whole, fraction = mantissa:match("^([+-]?)(%d*)%.?(%d*)$")
    if whole == nil or #whole + #fraction == 0 then
        return nil
    end
    local digits = whole .. fraction
    local first = digits:find("[1-9]")
    if first == nil then
        return 0, "", 0
    end
    local power = tonumber(exponent or "0")
    if power < -math.maxinteger // 2 or power > math.maxinteger // 2 then
        return nil, nil, nil, true
    end
    return sign == "-" and -1 or 1, digits:sub(first):gsub("0+$", ""), #whole - first + 1 + power
end

local function numeric_order(a, b)
    local sa, da, ea, unsupported_a = decimal(a)
    local sb, db, eb, unsupported_b = decimal(b)
    if sa == nil or sb == nil then
        if unsupported_a or unsupported_b then
            return nil
        end
        local na, nb = tonumber(a), tonumber(b)
        if na ~= nil and nb ~= nil then
            return na == nb and 0 or (na < nb and -1 or 1)
        end
        return nil
    end
    if sa ~= sb then
        return sa < sb and -1 or 1
    end
    if ea ~= eb then
        return (ea < eb and -1 or 1) * sa
    end
    if da ~= db then
        return (da < db and -1 or 1) * sa
    end
    return 0
end

-- Whether a check holds: true, or false and what was found.
function M.check(response, text)
    local value, rest, why = subject(response, text)
    local op, expected = rest:match("^(%S+)%s*(.-)$")
    if op == "exists" then
        if value == nil then
            return false, why
        end
        return true
    end
    if value == nil then
        return false, why
    end
    if op == nil then
        return false, "an operator is missing"
    end
    expected = unquote(expected)
    local order = numeric_order(value, expected)
    local holds
    if op == "==" then
        holds = order == 0 or value == expected
    elseif op == "!=" then
        holds = not (order == 0 or value == expected)
    elseif op == "<" or op == "<=" or op == ">" or op == ">=" then
        if order == nil then
            return false, "not numbers: " .. value .. " " .. op .. " " .. expected
        end
        holds = (op == "<" and order < 0) or (op == "<=" and order <= 0)
            or (op == ">" and order > 0) or (op == ">=" and order >= 0)
    elseif op == "contains" then
        holds = value:find(expected, 1, true) ~= nil
    elseif op == "matches" then
        local ok, found = pcall(string.find, value, expected)
        if not ok then
            return false, "not a pattern: " .. expected
        end
        holds = found ~= nil
    else
        return false, "no operator " .. op
    end
    if holds then
        return true
    end
    local shown = #value > 60 and (value:sub(1, 57) .. "...") or value
    return false, "it is " .. shown
end

-- The value a subject gives; nil and why when none.
function M.give(response, text)
    local value, rest, why = subject(response, text)
    if value == nil then
        return nil, why
    end
    if rest ~= "" then
        return nil, "after the subject: " .. rest
    end
    return value
end

------------------------------------------------------------------------
-- Files

-- KEY=value a line, maybe after export, # for a comment; the value without
-- the spaces around it nor one pair of quotes, nothing in it expanded.
-- { KEY = value }, or nil and { line, message }.
function M.parse_env(text)
    local values = {}
    local n = 0
    for line in (text .. "\n"):gmatch("(.-)\r?\n") do
        n = n + 1
        if not line:match("^%s*$") and not line:match("^%s*#") then
            -- export KEY=value, as a shell would have it, or KEY=value
            local key, value = line:match("^%s*export%s+([%a_][%w_%.%-]*)%s*=%s*(.-)%s*$")
            if key == nil then
                key, value = line:match("^%s*([%a_][%w_%.%-]*)%s*=%s*(.-)%s*$")
            end
            if key == nil then
                return nil, { line = n, message = "a line is KEY=value" }
            end
            -- one pair of quotes around it goes; nothing in it is expanded
            values[key] = value:match('^"(.*)"$') or value:match("^'(.*)'$") or value
        end
    end
    return values
end

-- The environments of http-client.env.json: { name = { var = text } }; nil
-- and why when it does not read.
function M.parse_environments(text)
    local roots, err = jsonparse.parse(text)
    if roots == nil then
        return nil, string.format("line %d: %s", err.line, err.message)
    end
    local all = roots[1] ~= nil and M.value_of(roots[1]) or {}
    if type(all) ~= "table" then
        return nil, "an object of environments is expected"
    end
    local out = {}
    for name, vars in pairs(all) do
        if type(vars) == "table" and vars ~= M.NULL then
            out[name] = {}
            for var, value in pairs(vars) do
                if type(value) ~= "table" then
                    out[name][var] = tostring(value)
                end
            end
        end
    end
    return out
end

return M
