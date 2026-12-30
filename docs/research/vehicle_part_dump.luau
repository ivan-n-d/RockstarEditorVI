-- VISE Luau dump: vehicle part parameters (task 7, vehicle damage capture).
-- Dumps, for the player's vehicle, every part and every parameter of the
-- VISE vehicle builtins (vise_builtins.hpp, namespace vise::vehicle):
--   VISEVPMC (0x5649534556504D43) _GET_VEHICLE_PARAM_COUNT() -> i32
--   VISEVPMI (0x5649534556504D49) _GET_VEHICLE_PARAM_AT(i) -> {u32 param_hash, i32 tag}
--   VISEVPPC (0x5649534556505043) _GET_VEHICLE_PART_COUNT(veh) -> i32
--   VISEVPPI (0x5649534556505049) _GET_VEHICLE_PART_ID_AT(veh, index) -> u32
--   VISEVPGF (0x5649534556504746) _GET_VEHICLE_PART_PARAM_F32(veh, part, param) -> (b, f32)
--   VISEVPGI (0x5649534556504749) _GET_VEHICLE_PART_PARAM_I32(veh, part, param) -> (b, i32)
--   VISEVPGB (0x5649534556504742) _GET_VEHICLE_PART_PARAM_BOOL(veh, part, param) -> (b, b)
-- Tags: 0 unknown, 1 boolean, 2 f32, 3 u32, 4 i32 (PartParamTag).
-- The hashes are ASCII "VISE..." builtins, not in the native-map catalog;
-- vise.native.call accepts a 64-bit hex hash as target.
--
-- Goal: dump a damaged vehicle (body/engine/petrol health from the catalog
-- natives) and compare against a fresh one -- the parameters that differ are
-- damage state. This is the first step of task 7 (capture vehicle damage);
-- writing/restoring is NOT done here (read-only probe).
--
-- Controls (active while in a vehicle):
--   NUMPAD4 : dump the player's current vehicle (once per press)
--   (HUD always on; no toggle key -- the F-keys and the other numpads are
--    taken by other scripts in scripts/examples/.)
-- HUD: vehicle health summary + last dump line count.
-- Offline: natives unavailable -> logs once and idles.

local show_hud = true
local last_dump_lines = 0
local last_health = ""
local reported = false

local function dump_vehicle(veh)
    local ok, pc = pcall(vise.native.call, "0x5649534556504D43", "->i32")
    if not ok or pc == nil or pc < 0 then
        vise.log("veh_dump: VISEVPMC failed")
        return
    end
    local params = {}
    for i = 0, pc - 1 do
        local ok2, ph, tag = pcall(vise.native.call, "0x5649534556504D49", "i32->u32,i32", i)
        if ok2 and ph ~= nil then
            params[#params + 1] = { hash = ph, tag = tag }
        end
    end
    local ok3, part_count = pcall(vise.native.call, "0x5649534556505043", "h->i32", veh)
    if not ok3 or part_count == nil or part_count < 0 then
        vise.log("veh_dump: VISEVPPC failed")
        return
    end
    local lines = 0
    for pi = 0, part_count - 1 do
        local ok4, part_id = pcall(vise.native.call, "0x5649534556505049", "h,i32->u32", veh, pi)
        if not ok4 or part_id == nil or part_id == 0 then
            vise.log(string.format("veh_dump: part %d unreadable", pi))
        else
            for _, p in ipairs(params) do
                local v, v2
                if p.tag == 1 then
                    local ok5, b, val = pcall(vise.native.call, "0x5649534556504742", "h,u32,u32->b,b", veh, part_id, p.hash)
                    if ok5 and b then v, v2 = "bool", val end
                elseif p.tag == 2 then
                    local ok5, b, val = pcall(vise.native.call, "0x5649534556504746", "h,u32,u32->b,f32", veh, part_id, p.hash)
                    if ok5 and b then v, v2 = "f32", val end
                elseif p.tag == 4 then
                    local ok5, b, val = pcall(vise.native.call, "0x5649534556504749", "h,u32,u32->b,i32", veh, part_id, p.hash)
                    if ok5 and b then v, v2 = "i32", val end
                else
                    local ok5, b, val = pcall(vise.native.call, "0x5649534556504749", "h,u32,u32->b,i32", veh, part_id, p.hash)
                    if ok5 and b then v, v2 = "i32?", val end
                end
                if v then
                    lines = lines + 1
                    vise.log(string.format("veh_dump: part=%08X param=%08X tag=%s value=%s", part_id, p.hash, v, tostring(v2)))
                end
            end
        end
    end
    last_dump_lines = lines
    vise.log(string.format("veh_dump: %d lines dumped (params=%d parts=%d)", lines, #params, part_count))
end

vise.on_tick(function()
    if not vise.native.available() then
        if not reported then
            reported = true
            vise.log("veh_dump: natives unavailable (offline host) -- idling")
        end
        return
    end
    if vise.input.just_pressed("NUMPAD4") then
        local ok, ped = pcall(vise.native.call, "PLAYER::PLAYER_PED_ID", "->h")
        if ok and vise.native.handle_valid(ped) then
            local ok2, veh = pcall(vise.native.call, "PED::GET_VEHICLE_PED_IS_USING", "h,b->h", ped, false)
            if ok2 and vise.native.handle_valid(veh) then
                local ok_b, body = pcall(vise.native.call, "VEHICLE::GET_VEHICLE_BODY_HEALTH", "h->f32", veh)
                local ok_e, eng = pcall(vise.native.call, "VEHICLE::GET_VEHICLE_ENGINE_HEALTH", "h->f32", veh)
                local ok_p, petrol = pcall(vise.native.call, "VEHICLE::GET_VEHICLE_PETROL_TANK_HEALTH", "h->f32", veh)
                if ok_b and ok_e and ok_p then
                    last_health = string.format("body=%.2f engine=%.2f petrol=%.2f", body, eng, petrol)
                end
                dump_vehicle(veh)
            else
                vise.log("veh_dump: not in a vehicle")
            end
        end
    end
end)

vise.ui.on_hud(function()
    vise.ui.draw_rect(24, 24, 320, 56, 0.06, 0.05, 0.11, 0.84, 8.0)
    vise.ui.draw_text(36, 36, "veh_dump  NUMPAD4: dump current vehicle", 0.78, 0.66, 1.0, 1.0)
    if last_health ~= "" then
        vise.ui.draw_text(36, 54, last_health, 0.88, 0.92, 0.98, 0.95)
    end
    vise.ui.draw_text(36, 72, string.format("last dump: %d lines", last_dump_lines), 0.88, 0.92, 0.98, 0.95)
end)

vise.log("veh_dump ready: NUMPAD4 dumps the player's vehicle part parameters")
