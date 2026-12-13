-- SPDX-License-Identifier: MIT
-- Region priority for the emulators' searches, with IKEMEN GO's own module
-- (ikemen_regions.lua, from RollinJay/IkemenGo-Nakama, which registers the RPC
-- ikemen_region_info): players of the same region meet first, then those of nearby
-- regions, then anyone. The emulators write the same terms into their tickets
-- themselves, so that a search works on a server without this module; here the server
-- writes them, so that a modified emulator cannot pull a player out of their region
-- early, and so that IKEMEN_REGION_MATCHING holds.

local nk = require("nakama")
local regions = require("ikemen_regions")

local function before_matchmaker_add(context, envelope)
    local add = envelope.matchmaker_add
    if type(add) == "table" then
        regions.apply(context, add)
    end
    return envelope
end

local function matched(context, users)
    local ok, err = pcall(regions.matched, context, users)
    if not ok then
        nk.logger_warn("emulator matchmaking: " .. tostring(err))
    end
    return nil -- Nakama relays the match
end

-- A party's ticket would not go through before_matchmaker_add.
local function no_parties()
    error({ "Parties are not used by these games", 9 })
end

nk.register_rt_before(before_matchmaker_add, "MatchmakerAdd")
nk.register_matchmaker_matched(matched)
for _, id in ipairs({ "PartyCreate", "PartyJoin", "PartyMatchmakerAdd" }) do
    nk.register_rt_before(no_parties, id)
end
nk.run_once(function(context)
    regions.log_settings(context)
end)
