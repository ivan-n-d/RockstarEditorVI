-- VISE Luau probe: does VEHICLE::SET_VEHICLE_LOD_MULTIPLIER (0x615133F0A0A1D4E4)
-- make seated peds stay drawn (LOD) when a vehicle is far from the camera?
-- This is the open `vlod` question from docs/notes.md (build 71-72 / task list):
-- peds in the seats of the clip's vehicles are not drawn until they get out.
--
-- How it works (all inside vise.on_tick, natives only via pcall):
--   1. Every 0.5 s, enumerate ALL vehicles in the World pool (World.get_all_vehicles,
--      as 11_entity_pools_and_radar.luau does), not one random one. The old version
--      called GET_RANDOM_VEHICLE_IN_SPHERE once per scan and marked that one handle
--      "known" forever, so a seated vehicle could be missed and the counters stayed 0.
--   2. For each vehicle, GET_VEHICLE_MODEL_NUMBER_OF_SEATS (u64->i32, model hash
--      from ENTITY::GET_ENTITY_MODEL "h->u64"), then for every seat
--      GET_PED_IN_VEHICLE_SEAT (h,i32->h, seat -1 = driver, 0..n-1 = passengers).
--      GET_PED_IN_VEHICLE_SEAT makes a script handle for the found ped, so it is
--      only called on the 0.5 s scan, not every tick. The counters are recomputed
--      from scratch on every scan, so they cannot stay 0 after a first empty scan.
--   3. If a vehicle has at least one seated ped, apply the multiplier (key below)
--      to that vehicle. Default OFF: no multiplier is applied until the user
--      presses the key; pressing it again resets to 1.0 (no multiplier).
--   4. HUD (vise.ui.on_hud): shows the current multiplier, number of vehicles
--      with seated peds, and the distance of the nearest seated vehicle, so the
--      user can watch whether the seated peds stay drawn at 20-40 m.
--
-- Controls (no overlap with the stock examples):
--   NUMPAD7 : toggle multiplier 1.0 <-> 2.0 (re-applied to all known vehicles)
--   NUMPAD8: clear the known-vehicle set (re-enumerate from scratch)
--   NUMPAD9: show/hide HUD
--
-- Caveat (from the notes): SET_VEHICLE_LOD_MULTIPLIER is a VEHICLE call, not a
-- PED call -- it multiplies the LOD distance of the vehicle itself; whether it
-- also reaches the peds seated in it is exactly what this probe tests. If the
-- seated peds stay invisible, the native does not help and the question goes
-- back to the C++ side (lod.cpp / actor LOD hold).
--
-- Offline: natives unavailable -> the script logs once and idles.
-- Put this file into the installed VISE bundle's scripts/ (hot-reload) and
-- press NUMPAD7 during a clip playback with seated people. Do NOT put it into
-- plugins/ (that is for .asi, not .luau).
--
-- Fix 2026-12-28 (keys dead + HUD stuck at 0): this file used World.pool_available()
-- / World.get_all_vehicles() but never required the module -- the stock example
-- 11_entity_pools_and_radar.luau does `local World = require("world_helpers")`. The
-- first scan_once() (0.5 s after load) indexed a nil global, vise.log showed
-- "vlod_probe.luau:101: attempt to index nil with 'pool_available'" and the host
-- stopped the on_tick handler ("on_tick handler stopped; edit and save to reload"),
-- so NUMPAD7/8/9 were never polled and the HUD counters stayed 0 forever. The require
-- is now present; the scan also resets applied_count per pass and tags the HUD when
-- the entity-pool natives are unavailable, so a 0 reading is unambiguous.

local World = require("world_helpers")

local MULTIPLIERS = { 1.0, 2.0 }
local current_index = 1 -- start at 1.0 (no effect)
local show_hud = true
local MAX_SCAN_VEHICLES = 200
local SCAN_RADIUS = 200.0

local known_vehicles = {} -- handle -> true (dedup)
local last_scan = 0.0
local vehicles_with_seated = 0
local nearest_seated_dist = -1.0
local seated_peds_seen = 0
local applied_count = 0
local reported_once = false
local pool_ready = false
local reported_pool_once = false
local last_beat = 0.0
local first_scan_done = false

local function player_pos()
    local ok, ped = pcall(vise.native.call, "PLAYER::PLAYER_PED_ID", "->h")
    if not ok or not vise.native.handle_valid(ped) then return nil end
    local ok2, x, y, z = pcall(vise.native.call, "ENTITY::GET_ENTITY_COORDS", "h,b->v3", ped, true)
    if not ok2 or type(x) ~= "number" or type(y) ~= "number" or type(z) ~= "number" then return nil end
    return x, y, z
end

local function entity_coords(veh)
    local ok, x, y, z = pcall(vise.native.call, "ENTITY::GET_ENTITY_COORDS", "h,b->v3", veh, true)
    if ok and type(x) == "number" and type(y) == "number" and type(z) == "number" then
        return x, y, z
    end
    return nil
end

local function seated_ped_count(veh)
    local ok_model, model = pcall(vise.native.call, "ENTITY::GET_ENTITY_MODEL", "h->u64", veh)
    if not ok_model or model == nil then return 0 end
    local ok_seats, seats = pcall(vise.native.call, "VEHICLE::GET_VEHICLE_MODEL_NUMBER_OF_SEATS", "u64->i32", model)
    if not ok_seats or type(seats) ~= "number" or seats < 1 then return 0 end
    local count = 0
    for seat = -1, seats - 1 do
        local ok_ped, ped = pcall(vise.native.call, "VEHICLE::GET_PED_IN_VEHICLE_SEAT", "h,i32->h", veh, seat)
        if ok_ped and ped ~= nil and vise.native.handle_valid(ped) then
            local ok_ex, exists = pcall(vise.native.call, "ENTITY::DOES_ENTITY_EXIST", "h->b", ped)
            if ok_ex and exists then count = count + 1 end
        end
    end
    return count
end

local function apply_multiplier(veh)
    local ok = pcall(vise.native.call, "VEHICLE::SET_VEHICLE_LOD_MULTIPLIER", "h,f32->", veh, MULTIPLIERS[current_index])
    if ok then applied_count = applied_count + 1 end
    return ok
end

local function scan_once()
    local px, py, pz = player_pos()
    if not px then return end
    -- Recompute from scratch every scan: the old version accumulated and marked
    -- one random vehicle "known" forever, so the counters stayed 0.
    vehicles_with_seated = 0
    seated_peds_seen = 0
    nearest_seated_dist = -1.0
    known_vehicles = {}
    applied_count = 0
    if not World.pool_available() then
        pool_ready = false
        if not reported_pool_once then
            reported_pool_once = true
            vise.log("vlod_probe: entity-pool natives unavailable (VISE::_POOL_SNAPSHOT) -- no vehicles to scan")
        end
        return
    end
    pool_ready = true
    for _, veh in ipairs(World.get_all_vehicles(MAX_SCAN_VEHICLES)) do
        if veh == nil or not vise.native.handle_valid(veh) then continue end
        local ok_ex, exists = pcall(vise.native.call, "ENTITY::DOES_ENTITY_EXIST", "h->b", veh)
        if not ok_ex or not exists then continue end
        local vx, vy, vz = entity_coords(veh)
        if not vx then continue end
        local dx, dy, dz = vx - px, vy - py, vz - pz
        local dist = math.sqrt(dx * dx + dy * dy + dz * dz)
        if dist > SCAN_RADIUS then continue end
        known_vehicles[veh] = true
        local n = seated_ped_count(veh)
        if n > 0 then
            vehicles_with_seated = vehicles_with_seated + 1
            seated_peds_seen = seated_peds_seen + n
            if current_index > 1 then apply_multiplier(veh) end
            if nearest_seated_dist < 0 or dist < nearest_seated_dist then nearest_seated_dist = dist end
        end
    end
end

vise.on_tick(function(dt)
    if not vise.native.available() then
        if not reported_once then
            reported_once = true
            vise.log("vlod_probe: natives unavailable (offline host) -- idling")
        end
        return
    end

    if vise.input.just_pressed("NUMPAD7") then
        current_index = (current_index % #MULTIPLIERS) + 1
        vise.log("vlod_probe: multiplier -> " .. MULTIPLIERS[current_index])
        -- re-apply to every known vehicle at once
        for veh in pairs(known_vehicles) do
            apply_multiplier(veh)
        end
    end

    if vise.input.just_pressed("NUMPAD8") then
        known_vehicles = {}
        vehicles_with_seated = 0
        seated_peds_seen = 0
        nearest_seated_dist = -1.0
        applied_count = 0
        vise.log("vlod_probe: known-vehicle set cleared")
    end

    if vise.input.just_pressed("NUMPAD9") then
        show_hud = not show_hud
        vise.log("vlod_probe: HUD " .. (show_hud and "shown" or "hidden"))
    end

    -- scan at most once every 0.5 s (GET_PED_IN_VEHICLE_SEAT makes handles)
    last_scan = last_scan + dt
    if last_scan >= 0.5 then
        last_scan = 0.0
        scan_once()
        if not first_scan_done then
            first_scan_done = true
            vise.log(string.format("vlod_probe: first scan done -- %d vehicles known, %d with seated peds", vehicles_with_seated, seated_peds_seen))
        end
    end

    -- a heartbeat now and then (T3, 29.12: the numpad keys never registered and vise.log could not tell whether the probe lives):
    -- every 15 s what its scans see, so a session's log answers that even when no key is pressed
    last_beat = last_beat + dt
    if last_beat >= 15 then
        last_beat = 0
        vise.log(string.format("vlod_probe: %d vehicles known, %d with seated peds, %d applied, nearest seated %.1f m (-1: none), HUD %s", vehicles_with_seated, seated_peds_seen, applied_count, nearest_seated_dist, show_hud and "on" or "off"))
    end
end)

vise.ui.on_hud(function()
    if not show_hud then return end
    local x, y, w = 24, 24, 300
    local h = 64
    vise.ui.draw_rect(x, y, w, h, 0.06, 0.05, 0.11, 0.84, 8.0)
    vise.ui.draw_text(x + 12, y + 12,
        string.format("vlod_probe  NUMPAD7: x%.1f  NUMPAD8: rescan", MULTIPLIERS[current_index]),
        0.78, 0.66, 1.0, 1.0)
    local pool_tag = if pool_ready then "" else "  [pool OFF]"
    vise.ui.draw_text(x + 12, y + 30,
        string.format("vehicles w/ seated: %d  peds: %d  applied: %d%s", vehicles_with_seated, seated_peds_seen, applied_count, pool_tag),
        0.88, 0.92, 0.98, 0.95)
    if nearest_seated_dist >= 0 then
        vise.ui.draw_text(x + 12, y + 48,
            string.format("nearest seated vehicle: %.1f m", nearest_seated_dist),
            0.88, 0.92, 0.98, 0.95)
    end
end)

vise.log("vlod_probe ready: NUMPAD7 toggles SET_VEHICLE_LOD_MULTIPLIER 1.0 <-> 2.0")
