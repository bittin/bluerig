-- The hooks of the requests of a directory: http-hooks.lua beside the .http
-- files, code of Lua the user trusts, run with the user's rights.  Nothing
-- runs until the user trusts that file, that content: a change of it asks
-- again.  This is no sandbox: a count of instructions only stops a hook
-- that would hold the editor.
--
-- The file returns a table:
--   pre (req, ctx)   before a request goes: req.method, req.url,
--                    req.headers ({ { name, value } }), req.body may change;
--                    an error stops the request
--   post (res, ctx)  after its response: res.status, res.headers, res.body,
--                    res.ms; ctx.check (ok, message) adds a check,
--                    ctx.set (name, value) gives a value to the requests
--                    after it.  An error is a failed check, not of the network.
-- ctx.name and ctx.line tell which request it is.
--
-- The same is in the global rest of the hooks, as pm is in the scripts of
-- Postman: rest.request in pre, rest.response, rest.check and rest.set in
-- post, rest.name and rest.line in both.

local M = {}

-- rest of the hooks: one table, its fields those of the hook that runs
local object = {}

-- rest given the fields of a hook about to run, those of the one before gone
local function set_object(fields)
    for k in pairs(object) do
        object[k] = nil
    end
    for k, v in pairs(fields) do
        object[k] = v
    end
end

M.FILE = "http-hooks.lua"
M.MAX_INSTRUCTIONS = 10000000

-- The hooks of a text: { pre, post }, or nil and why
function M.load(text, path)
    local env = setmetatable({ rest = object }, { __index = _G })
    local chunk, err = load(text, "@" .. path, "t", env)
    if chunk == nil then
        return nil, err
    end
    local ok, hooks = M.call(chunk)
    if not ok then
        return nil, hooks
    end
    if type(hooks) ~= "table" then
        return nil, path .. " returns no table of hooks"
    end
    for _, name in ipairs({ "pre", "post" }) do
        if hooks[name] ~= nil and type(hooks[name]) ~= "function" then
            return nil, path .. ": " .. name .. " is not a function"
        end
    end
    return hooks
end

-- fn (...) with at most MAX_INSTRUCTIONS: true and what it returns, or
-- false and the error
function M.call(fn, ...)
    local function too_long()
        error("the hook runs too long: stopped", 2)
    end
    debug.sethook(too_long, "", M.MAX_INSTRUCTIONS)
    local result = table.pack(pcall(fn, ...))
    debug.sethook()
    if not result[1] then
        return false, tostring(result[2])
    end
    return true, table.unpack(result, 2, result.n)
end

local function copy_headers(list)
    local out = {}
    for i, h in ipairs(list or {}) do
        out[i] = { name = h.name, value = h.value }
    end
    return out
end

-- The pre hook on the arguments of start: spec changed in place.  true, or
-- false and why
function M.pre(hooks, spec, ctx)
    if hooks == nil or hooks.pre == nil then
        return true
    end
    local req = { method = spec.method, url = spec.url, headers = copy_headers(spec.headers),
                  body = spec.body }
    set_object({ request = req, name = ctx.name, line = ctx.line })
    local ok, err = M.call(hooks.pre, req, ctx)
    set_object({})
    if not ok then
        return false, "the pre hook: " .. err
    end
    for _, field in ipairs({ "method", "url" }) do
        if type(req[field]) ~= "string" then
            return false, "the pre hook: req." .. field .. " is not a string"
        end
    end
    if req.body ~= nil and type(req.body) ~= "string" then
        return false, "the pre hook: req.body is not a string"
    end
    local headers = {}
    for i, h in ipairs(type(req.headers) == "table" and req.headers or {}) do
        if type(h) ~= "table" or type(h.name) ~= "string" or h.value == nil then
            return false, "the pre hook: req.headers[" .. i .. "] is not { name, value }"
        end
        headers[i] = { name = h.name, value = tostring(h.value) }
    end
    spec.method, spec.url, spec.headers, spec.body = req.method, req.url, headers, req.body
    return true
end

-- The post hook on a response: its checks, { { line, text, ok, why } }, and
-- the values it gives, set by set (name, value)
function M.post(hooks, res, ctx, set)
    local verdicts = {}
    if hooks == nil or hooks.post == nil then
        return verdicts
    end
    local hook_ctx = {}
    for k, v in pairs(ctx) do
        hook_ctx[k] = v
    end
    hook_ctx.check = function(ok, message)
        verdicts[#verdicts + 1] = { line = ctx.line, text = "hook: " .. tostring(message or "check"),
                                    ok = ok and true or false, why = ok and nil or "false" }
    end
    hook_ctx.set = function(name, value)
        if type(name) == "string" and name:match("^[%a_][%w_]*$") and value ~= nil then
            set(name, tostring(value))
        end
    end
    local copy = { status = res.status, headers = copy_headers(res.headers), body = res.body,
                   ms = res.ms }
    set_object({ response = copy, check = hook_ctx.check, set = hook_ctx.set, name = ctx.name,
                 line = ctx.line })
    local ok, err = M.call(hooks.post, copy, hook_ctx)
    set_object({})
    if not ok then
        verdicts[#verdicts + 1] = { line = ctx.line, text = "the post hook", ok = false, why = err }
    end
    return verdicts
end

------------------------------------------------------------------------
-- What is trusted: a line "sha256 TAB directory" for each

function M.parse_trust(text)
    local trusted = {}
    for line in (text or ""):gmatch("[^\n]+") do
        local hash, dir = line:match("^(%x+)\t(.+)$")
        if hash ~= nil then
            trusted[dir] = hash
        end
    end
    return trusted
end

function M.format_trust(trusted)
    local dirs = {}
    for dir in pairs(trusted) do
        dirs[#dirs + 1] = dir
    end
    table.sort(dirs)
    local lines = {}
    for _, dir in ipairs(dirs) do
        lines[#lines + 1] = trusted[dir] .. "\t" .. dir
    end
    return #lines > 0 and (table.concat(lines, "\n") .. "\n") or ""
end

return M
