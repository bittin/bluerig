-- A package with a settings dialog of its own, for Manage plugins
assert(mc.settings(function()
    mc.ui.message("Probe settings", "The settings of the probe")
end))
