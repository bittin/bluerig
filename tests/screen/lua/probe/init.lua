-- The host of bluerig as a script sees it: every macro puts what it found in the text,
-- between brackets, for the test to read back

local function say(e, parts) e:insert("[" .. table.concat(parts, ";") .. "]") end

mc.macro { id = "editor", area = "editor", key = "Alt-1", description = "Probe the editor",
  action = function(ev)
    local e = assert(mc.editor.current())
    local o = {}
    local info = assert(e:info())
    o[#o+1] = "lines=" .. info.line_count .. " bytes=" .. info.byte_length .. " ro=" .. tostring(info.readonly) .. " mod=" .. tostring(info.modified)
    o[#o+1] = "path=" .. tostring(e:path())
    o[#o+1] = "tab=" .. tostring(e:tab_width())
    o[#o+1] = "ro=" .. tostring(e:is_readonly())
    o[#o+1] = "ovr=" .. tostring(e:overwrite())
    assert(e:set_overwrite(true)); o[#o+1] = "ovr2=" .. tostring(e:overwrite()); assert(e:set_overwrite(false))
    local line, col = e:cursor(); o[#o+1] = "cur=" .. tostring(line) .. ":" .. tostring(col)
    o[#o+1] = "text=" .. tostring(e:text { from = 0, to = 5 })
    o[#o+1] = "all=" .. tostring(#assert(e:text()))
    o[#o+1] = "get=" .. tostring(e:get_text(1, 5))
    assert(e:replace({ from = 0, to = 5, revision = e:info().revision }, "ALPHA"))
    assert(e:replace(11, 12, "G"))
    assert(e:edit { revision = e:info().revision, changes = { { from = 6, to = 10, text = "BETA" } } })
    local s = assert(e:selection()); o[#o+1] = "sel=" .. s.kind
    o[#o+1] = "seltext=" .. tostring(e:selected_text())
    assert(e:set_cursor(2, 1))
    local l2, c2 = e:cursor(); o[#o+1] = "cur2=" .. l2 .. ":" .. c2
    say(e, o)
    return mc.CONSUME
  end }

mc.macro { id = "dialog", area = "editor", key = "Alt-2", description = "Probe a dialog",
  action = function(ev)
    local e = assert(mc.editor.current())
    local d, err = mc.ui.dialog {
      title = "Probe dialog", width = 60,
      help = { node = "[Probe]" },
      controls = {
        { type = "label", text = "Name:" },
        { id = "name", type = "input", value = "old", width = 30, history = "probe-name",
          complete_on_tab = true, completion = { "files", "commands" } },
        { id = "flag", type = "checkbox", label = "&Flag", checked = false },
        { id = "pick", type = "select", label = "Pick:", value = "b",
          options = { { id = "a", label = "First" }, { id = "b", label = "Second" } } },
        { type = "separator" },
        { type = "vbox", controls = { { type = "label", text = "In a box" } } },
        { type = "hbox", expand_x = true, controls = {
            { type = "spacer", expand_x = true },
            { id = "ok", type = "button", label = "&OK", default = true },
            { id = "other", type = "button", label = "Ot&her" },
            { id = "cancel", type = "button", label = "&Cancel", cancel = true },
        } },
      } }
    if d == nil then say(e, { "dialog=" .. tostring(err) }); return mc.CONSUME end
    say(e, { "button=" .. tostring(d.button), "name=" .. tostring(d.values.name),
             "flag=" .. tostring(d.values.flag), "pick=" .. tostring(d.values.pick) })
    return mc.CONSUME
  end }

mc.macro { id = "process", area = "editor", key = "Alt-3", description = "Probe a process",
  action = function(ev)
    local e = assert(mc.editor.current())
    local o = {}
    local r = assert(mc.process.run { command = "printf out; printf err >&2; exit 3" })
    o[#o+1] = "out=" .. r.stdout .. " err=" .. r.stderr .. " code=" .. tostring(r.exit_code)
    local t = assert(mc.process.run { command = "printf 0123456789", max_output = 4 })
    o[#o+1] = "trunc=" .. t.stdout .. " " .. tostring(t.stdout_truncated)
    local k = assert(mc.process.run { command = "kill -9 $$" })
    o[#o+1] = "signal=" .. tostring(k.signal)
    local n, nerr = mc.process.run { command = "" }
    o[#o+1] = "empty=" .. tostring(n) .. " " .. tostring(nerr)
    say(e, o)
    return mc.CONSUME
  end }

mc.macro { id = "ui", area = "editor", key = "Alt-4", description = "Probe the ui",
  action = function(ev)
    local e = assert(mc.editor.current())
    local o = {}
    assert(mc.ui.status("probe status"))
    mc.ui.message("Probe message", "Hello from Lua")
    mc.log.debug("d"); mc.log.info("i"); mc.log.warn("w"); mc.log.error("e")
    o[#o+1] = "width=" .. mc.ui.text_width("\xe6\xbc\xa2a")
    local tty = assert(mc.tty.info("editor")); o[#o+1] = "colors=" .. tostring(tty.colors)
    local core = assert(mc.tty.info()); o[#o+1] = "core=" .. tostring(core.colors)
    local scan, serr = mc.syntax.scan("int x;", { type = "C Program" })
    o[#o+1] = "scan=" .. tostring(scan and scan.type) .. " " .. tostring(serr)
    say(e, o)
    return mc.CONSUME
  end }

mc.macro { id = "fail", area = "editor", key = "Alt-5", description = "Probe an error",
  action = function(ev) error("probe failed on purpose") end }

mc.macro { id = "selection", area = "editor", key = "Alt-7", description = "Probe the selection",
  action = function(ev)
    local e = assert(mc.editor.current())
    local s = assert(e:selection())
    local t = e:selected_text()
    assert(e:replace_selection("[" .. s.kind .. ":" .. tostring(t) .. "]"))
    return mc.CONSUME
  end }

mc.macro { id = "screen", area = "editor", key = "Alt-8", description = "Probe a screen",
  action = function(ev)
    local e = assert(mc.editor.current())
    local seen = {}
    local s = assert(mc.ui.screen {
      title = "Probe screen", status = "probe ready",
      layout = {
        { height = 1, { type = "label", text = "screen label" } },
        { weight = 1,
          { weight = 1, id = "grid", type = "table", row_count = 3,
            columns = { { id = "name", title = "Name", expands = true } },
            rows = function(first, count)
              local rows = {}
              for r = first, math.min(first + count, 3) - 1 do rows[#rows + 1] = { "cell " .. r } end
              return rows
            end } },
      },
      keys = { { key = "f2", label = "Mark", action = "mark" },
               { key = "f10", label = "Quit", action = "close" } },
      on_enter = function(scr, ev) seen.enter = ev.row end,
      on_action = function(scr, id, ev) seen.action = id; scr:status("marked") end,
      on_close = function(scr) seen.closed = true end,
    })
    assert(s:run())
    e:insert("[enter=" .. tostring(seen.enter) .. ";action=" .. tostring(seen.action)
             .. ";closed=" .. tostring(seen.closed) .. "]")
    return mc.CONSUME
  end }
