-- abse_ctl.lua -- the Switch controller bridge, inside Angry Birds Seasons' Lua.
--
-- abse_lua.c loads this once per Lua universe (it defines the global table
-- __abse) and then, once per game update, calls
--     __abse.frame(cmd, px, py, zoom, flags, focus, reveal)
-- from inside the game's own Lua (a math.* call of the game's). It reads the
-- game's globals -- the same ones its touch code reads -- and returns what the
-- port's controls need as one line of tokens:
--     game mode sw sh ready bx by lx ly pull aiming special tx ty sig req
--     fstate clock lkey flags n, then n items:
--     x y w h ax ay shape prio id vis dis key role spr
-- (positions are fractions of the game's screen, -1 when absent; tx ty = a
-- button for the port to touch; sig names the screen or popup on top; req =
-- lines for the log ('note:...'), comma-separated, '-' for nothing; fstate =
-- the focused button as drawn now, id:scale:pu:pv in thousandths (a button
-- held down by a finger is drawn smaller about its pivot, pu pv in its box),
-- '-' none; clock = the game's own clock; lkey = in a level, the key of its
-- button on its episode's page (the focus comes back there), 0 none; flags: 1
-- the pause page is on top, 2 a page is turning, 4 the main menu, 8 a slider
-- of the main menu is open, 16 the screen scrolls, 32 it is turning toward
-- the focused button, 64 the credits (the left stick's up / down scroll them:
-- py), 128 the level's own menu (power-ups, the Mighty Eagle: '-' / B close
-- it), 256 a popup with no buttons (A taps it, as a finger anywhere does);
-- special: 1 a flying bird's power unused, 2 one aimed where it is touched
-- (the Teleport bird: it goes where the finger lifts); for items: ax, ay =
-- where to tap, shape 0 box / 1 round, prio = how good a first focus it is,
-- id = the same item across updates, vis = 0 when it is off the screen, dis =
-- 1 a locked button, key = the same button when its screen is made again,
-- role = 0 a button, 1 the screen's back / close button (B presses it), 2 / 3
-- the previous / next page's arrow (L / R press them; not focus stops), 4 / 5
-- the previous / next tab (the episode page's seasons, the shop's pages: L / R
-- press them; focus stops too), spr = its picture SPRITE:flip (1 mirrored
-- across, 2 up-down) or '-': the focus ring follows its outline. In: flags 4
-- the focused button's state wanted, 8 the free shop, 16 a finger is on the
-- screen; focus = the focused item's id (0: none), reveal = the item a push
-- put the focus on, off the screen (its page turns to it). The script also
-- carries out the camera, pause, restart, paging and slider requests.
--
-- What it reads (Seasons 6.6.2's scripts; Angry Birds Forever's port has the
-- same menus, Classic 7.3.0's; the level is Angry Birds Space's older kind):
--   the level   levelStartPosition (the slingshot's rest point, physics),
--               currentBirdName / objects.world[name], birdReady,
--               selectedBird (held), flyingBird, birdSpecialtyAvailable,
--               levelCompleted / isLevelEnding(); physicsToScreenTransform.
--               A touch within shootRange (2.2) of the bird grabs it
--               (updateGame), the band follows the finger up to
--               shootMaxLength (5.4), and a release past g_restDistance (2)
--               shoots (launchBird), else the bird goes back
--   the camera  doItAllCamera: cameraAnimationSlider runs 0 (the slingshot's
--               camera, objects.birdCameraData[deviceModel]) to 1 (the
--               castle's); currentZoomedScale with maxZoomLevel false is the
--               zoom (minWorldScale .. the camera's own sx); sweepSpeed 0
--               keeps the view where it is; returnToBirdCamera() /
--               panToCastleCamera() send it to either end
--   the HUD     menuManager.menus.root in a level is GameHud ('gameHud'): its
--               'pausePage' (visible: paused), 'pauseButton' (hidden under a
--               tutorial too), 'powerup_button' (ui.PowerupSlider),
--               'eagleButton', 'restart_button'; goToMenu(true) pauses,
--               hud:returnToGame() resumes
--   the menus   menuManager.menus[name] for name in menuManager.input_order
--               (notifications = the popups, root = the page);
--               ui.Frame.onPointerEvent hands a child (x - self.x, y -
--               self.y), topmost first, skipping children not visible and
--               active; a frame with its own onPointerEvent is a button of
--               some kind. Picture buttons hit-test (ui.Image.hitTest) the
--               frame's w, h and pivot (px, py: the sprite's) times
--               ui.Frame.getCumulativeScale and privateScaleX/Y. ScrollFrame
--               (scroll, next, previous, current_anchor / target_anchor)
--               pages; the episode carousel (EpisodeScrollFrame) scrolls
--               freely: target_anchor nil at rest, velX while it coasts. A
--               locked level is an ImageButton with enabled = false (its
--               touch answers DISABLED_LEVEL). A popup is a visible child of
--               notificationsFrame that is not timed
--               (hasPermanentVisibleChildren): it takes every touch
--   the shop    CloudPayment (iap_new.lua) over NativeCloudPayment, the
--               store; IngameCurrencyState, the bird coins
--   main menu   optionsSlider / externalSlider (MainMenuSlider, state OPEN /
--               OPENING / CLOSING / CLOSED), toggled by optionsButton /
--               externalButton
-- Every access to the game is guarded: a missing global or a changed
-- function makes this report less, never break the game. MIT.

local A = {}
__abse = A

local type, pcall, tostring, tonumber, pairs, ipairs, getmetatable, setmetatable = type, pcall, tostring,
  tonumber, pairs, ipairs, getmetatable, setmetatable
local rawget, rawset, getfenv, setfenv, real_G = rawget, rawset, getfenv, setfenv, _G
local sfind, slower, sfmt, ssub = string.find, string.lower, string.format, string.sub
local os_time, os_date = os and os.time, os and os.date

-- The game's scripts do not keep their globals in the Lua state's globals
-- table: the engine gives them an environment of their own (gamelogic.lua's
-- `this`; the real globals hold it as `gamelua`, which the menus use). This
-- script is called from inside one of the game's Lua functions (a math.*
-- call), so that environment is also found by walking up the call stack
-- (getfenv(level)) to the first one holding menuManager. Everything below
-- reads the game's names through ENV: the game's environment first, then the
-- state's globals; it writes the game's globals with gset (an assignment here
-- would land in ENV).
-- A name read is kept for the rest of the update (the game does not run
-- while this script does; gset changes it): the scan reads the same few
-- names hundreds of times an update. (NONE: kept as missing.)
local GAME -- the game's environment, once found
local frame_no = 0
local GC = {c = {}, at = -1, none = {}, idx = function(g, k) return g[k] end}
local ENV = setmetatable({}, {__index = function(_, k)
  if GC.at ~= frame_no then
    GC.c, GC.at = {}, frame_no
  else
    local c = GC.c[k]
    if c ~= nil then
      if c == GC.none then return nil end
      return c
    end
  end
  local g = GAME
  local v
  if g then
    v = rawget(g, k)
    if v == nil then
      local mt = getmetatable(g)
      if mt and mt.__index then
        local ok, v2 = pcall(GC.idx, g, k)
        if ok then v = v2 end
      end
    end
  end
  if v == nil then v = rawget(real_G, k) end
  if v == nil then GC.c[k] = GC.none else GC.c[k] = v end
  return v
end})
setfenv(1, ENV)

local function gset(k, v)
  if GAME then rawset(GAME, k, v) end
  GC.c[k] = nil
end

local function find_game()
  local gl = rawget(real_G, 'gamelua')
  if type(gl) == 'table' and type(rawget(gl, 'menuManager')) == 'table' then return gl, 0 end
  for lvl = 2, 24 do
    -- (a level that was a tail call has no environment: skip it; the stack
    -- ends at "invalid level")
    local ok, e = pcall(getfenv, lvl)
    if not ok and sfind(tostring(e), 'invalid level', 1, true) then break end
    if ok and type(e) == 'table' and e ~= real_G and type(rawget(e, 'menuManager')) == 'table' then
      return e, lvl
    end
  end
  if type(rawget(real_G, 'menuManager')) == 'table' then return real_G, 0 end
  return nil
end
local concat = table.concat
local mabs, mmin, mmax, mexp = math.abs, math.min, math.max, math.exp

local MODE_MENU, MODE_AIM, MODE_FLIGHT, MODE_WAIT, MODE_PAUSED, MODE_ENDED = 1, 2, 3, 4, 5, 6
-- (tables, not locals: the main chunk is near Lua 5.1's 200 locals)
local CMD = {SLING = 1, CASTLE = 2, PAUSE = 3, RESTART = 4, PAGE_NEXT = 5, PAGE_PREV = 6, POWERUPS = 7,
             CLOSE_SIDE = 8, CAMERA_DEFAULT = 9, NAME_DONE = 10}
local FLAG = {PAUSE_PAGE = 1, TURNING = 2, MAIN_MENU = 4, SIDE_OPEN = 8, PAGED = 16, REVEALING = 32, CREDITS = 64,
              HUD_MENU = 128, TAP_ANYWHERE = 256, ASK_NAME = 512}
local ROLE_BUTTON, ROLE_BACK, ROLE_PREV, ROLE_NEXT, ROLE_TAB_PREV, ROLE_TAB_NEXT = 0, 1, 2, 3, 4, 5
-- in: flags from the port
local IN = {ITEMS = 1, LOG = 2, FSTATE = 4, FREE_SHOP = 8, TOUCH = 16, INPUT = 32, ALL_HATS = 64}
local function bit(v, b) return v % (b + b) >= b end

local function num(v)
  if type(v) == 'number' then return v end
  return nil
end

local function call(f, ...)
  if type(f) ~= 'function' then return nil end
  local ok, r, r2 = pcall(f, ...)
  if ok then return r, r2 end
  return nil
end

local function screen_w()
  local w = num(screenWidth)
  if w and w > 0 then return w end
  return 1024
end

local function screen_h()
  local h = num(screenHeight)
  if h and h > 0 then return h end
  return 768
end

local function p2s(x, y)
  if type(physicsToScreenTransform) ~= 'function' then return nil end
  local ok, sx, sy = pcall(physicsToScreenTransform, x, y)
  if ok and type(sx) == 'number' and type(sy) == 'number' then return sx, sy end
  return nil
end

local function frame_dt()
  local dt = num(g_dt) or 1 / 60
  if dt <= 0 or dt > 0.1 then dt = 1 / 60 end
  return dt
end

local touch_now = false -- a finger is on the screen (this update)
local reqs = {}
local function note(s) reqs[#reqs + 1] = 'note:' .. tostring(s):gsub('[^%w_:%.%-;=+]', '_') end
-- The moment-to-moment log (each screen's buttons, page turns, the camera,
-- the focus's centring): only with config.ini [debug] log_lua, for bug
-- reports -- each screen's list of buttons alone was a string per button
-- every update.
local verbose = false
local function vnote(s) if verbose then note(s) end end
-- a name for the log: letters, digits and dots
local function lname(v) return (ssub(tostring(v), 1, 28):gsub('[^%w]', '.')) end

-- ------------------------------------------------------------ the UI tree
local function mm() if type(menuManager) == 'table' then return menuManager end end

local function base_handler()
  if type(ui) == 'table' and type(ui.Frame) == 'table' then return ui.Frame.onPointerEvent end
  return nil
end

local function live(f)
  return type(f) == 'table' and f.visible ~= false and f.active ~= false
end

-- a frame that answers pointer events itself (a button of some kind)
local function handles(f, base)
  local h = f.onPointerEvent
  return type(h) == 'function' and h ~= base
end

-- a direct child by name (Frame.lookup; getChild searches every descendant)
local function child(f, name)
  if type(f) ~= 'table' then return nil end
  local lk = rawget(f, 'lookup')
  if type(lk) == 'table' and type(lk[name]) == 'table' then return lk[name] end
  local c = call(f.getChild, f, name)
  if type(c) == 'table' then return c end
  return nil
end

local function root_page()
  local m = mm()
  local r = m and type(m.menus) == 'table' and m.menus.root
  if type(r) == 'table' then return r end
  return nil
end

-- the HUD of a level (menuManager.menus.root then, 'gameHud'): it has the
-- pause page
local function hud()
  local r = root_page()
  if not r or r.name ~= 'gameHud' then return nil end
  local p = child(r, 'pausePage')
  if type(p) == 'table' then return r, p end
  return nil
end

-- A popup: a visible child of the notifications frame that is not timed (an
-- achievement's toast is, and lets touches through); it takes every touch,
-- whatever its size (popups are frames of no size whose answer to anything
-- not their own is 'BLOCK'). (Classic's isAnyBlockingChildVisible is not in
-- Seasons.) A child that blocks the game's input (a power-up's effect) too.
local function popup_up()
  local nf = notificationsFrame
  if type(nf) ~= 'table' then return false end
  if call(nf.hasPermanentVisibleChildren, nf) then return true end
  if call(nf.blocksGameInput, nf) then return true end
  return false
end

local function blocking_popup(f)
  if f ~= notificationsFrame then return false end
  return popup_up()
end

local function names_of(f)
  return slower(tostring(f.returnValue or '') .. ' ' .. tostring(f.name or '') .. ' ' ..
                tostring(f.image or f.enabledImage or ''))
end

-- how good a first focus a button is
-- (Facebook's, Twitter's and Toons TV's (OPEN_CHANNEL_TOONS) last: the main
-- menu's Play button is BUTTON_TOONS_PLAY -- 'toons' made it 0)
local PRIO = {
  {'facebook', 0}, {'fbbutton', 0}, {'twitter', 0}, {'qzbutton', 0}, {'channel', 0},
  {'buttonrestart', 10}, -- the pause page: retry first
  {'skip_to_level_end', 10}, -- a level's skip, the moment it shows (all pigs gone)
  {'next_level', 9}, -- the level's end: on to the next level
  {'continue_playing', 6}, -- the main menu: Play first
  {'claim', 9}, {'check', 9}, {'_ok', 8}, {'ok_', 8}, {'play', 8}, {'next', 8}, {'continue', 8},
  {'resume', 8}, {'confirm', 8}, {'accept', 8}, {'collect', 8}, {'yes', 7}, {'restart', 5}, {'retry', 5},
  {'close', 1}, {'btn_x', 1}, {'back', 1}, {'cancel', 1}, {'shop', 1},
}
-- the game's own pick on a scrolling page (an episode's newest open level,
-- the episode the carousel shows): over any other button there
local PICK = 9

-- An episode's page of the episode data (getLocalEpisode / getAnyEpisode:
-- Seasons has no g_episodes)
local function episode_page(meta)
  if type(meta) ~= 'table' or meta.episode == nil then return nil end
  local ep = call(getLocalEpisode, meta.episode)
  if type(ep) ~= 'table' then ep = call(getAnyEpisode, meta.episode) end
  local pages = type(ep) == 'table' and ep.pages
  local pg = type(pages) == 'table' and num(meta.page) and pages[meta.page]
  if type(pg) == 'table' then return pg end
  return nil
end

-- An episode's newest open level (the open level furthest on: its meta's
-- page, then level), the first focus on its page -- found once an update for
-- each scrolling page. Pages of extras (golden eggs, Facebook, Twitter and
-- QZone levels, Intel: world_number -1) do not count; an episode of nothing
-- else: its first open level.
local newest_of = setmetatable({}, {__mode = 'k'})
local function newest_level(sf)
  local c = newest_of[sf]
  if c and c.at > frame_no - 30 and c.at <= frame_no then return c.b end
  local best, bk
  local first, fk
  -- (the first open level not completed yet: where the player is -- an
  -- advent calendar opens its doors by date, all at once, and "the open level
  -- furthest on" was its last door; round 4)
  local undone, uk
  local sw = settingsWrapper
  local done_fn = type(sw) == 'table' and sw.isLevelCompletedByName
  local function regular(meta)
    local pg = episode_page(meta)
    if not pg then return true end
    return not pg.extra and pg.world_number ~= -1
  end
  local function walk(f, depth)
    if depth > 4 or type(f) ~= 'table' then return end
    if f.returnValue == 'GOTO_LEVEL' and f.enabled ~= false and type(f.meta) == 'table' then
      local k = (num(f.meta.page) or 0) * 1000 + (num(f.meta.level) or 0)
      if regular(f.meta) then
        if not bk or k > bk then best, bk = f, k end
        local name = f.meta.levelName
        if type(done_fn) == 'function' and type(name) == 'string' and (not uk or k < uk) then
          local ok, done = pcall(done_fn, sw, name)
          if ok and not done then undone, uk = f, k end
        end
      elseif not fk or k < fk then
        first, fk = f, k
      end
    end
    local ch = f.children
    if type(ch) == 'table' then
      for i = 1, #ch do walk(ch[i], depth + 1) end
    end
  end
  walk(sf, 0)
  best = undone or best or first
  newest_of[sf] = {at = frame_no, b = best}
  return best
end

-- The episode the carousel opens on: the game keeps the one last centred
-- (g_latestAnchor, its id; PLAY scrolls back to it), else the one holding
-- the level last played (settingsWrapper:getLastPlayedLevel(), kept between
-- runs). The episode page's first focus.
local last_pack = {level = false}
local function current_pack(f)
  if type(f.episode) ~= 'string' or not sfind(tostring(f.name), '^episode') then return false end
  local la = g_latestAnchor
  if type(la) == 'string' then return f.episode == la end
  local sw = settingsWrapper
  local lvl = type(sw) == 'table' and call(sw.getLastPlayedLevel, sw)
  if type(lvl) ~= 'string' or lvl == '' then return false end
  if last_pack.level ~= lvl then
    last_pack.level, last_pack.ep = lvl, nil
    local keys = allLocalEpisodeKeys
    if type(keys) ~= 'table' then keys = allEpisodeKeys end
    if type(keys) == 'table' then
      for _, key in ipairs(keys) do
        local ep = call(getLocalEpisode, key)
        local pages = type(ep) == 'table' and ep.pages
        if type(pages) == 'table' then
          for _, pg in pairs(pages) do
            local lv = type(pg) == 'table' and pg.levels
            if type(lv) == 'table' then
              for _, l in pairs(lv) do
                if type(l) == 'table' and l.name == lvl then last_pack.ep = key end
              end
            end
          end
        end
      end
    end
    vnote(sfmt('the episode last played: %s (its level %s)', lname(last_pack.ep), lname(lvl)))
  end
  return last_pack.ep ~= nil and f.episode == last_pack.ep
end

-- the level's own menu ('-': the power-ups, the Mighty Eagle, the power
-- birds): its first focus is the first power-up
local hud_menu -- (below)
local function hud_prio(f)
  local n = slower(tostring(f.name or ''))
  if n == 'powerup1' then return 8 end
  if sfind(n, '^powerup%d') then return 7 end
  if n == 'eaglebutton' then return 6 end
  if sfind(n, 'button$') and (sfind(n, 'teleport') or sfind(n, 'shockwave') or sfind(n, 'bombsaway')) then return 6 end
  return 1
end

-- by its names alone (what the scan keeps for each button)
local function name_prio(f)
  local s = names_of(f)
  for _, p in ipairs(PRIO) do
    if sfind(s, p[1], 1, true) then return p[2] end
  end
  return 3
end

-- np: name_prio(f), when the caller has it
local function prio_of(f, sf, np)
  if hud_menu and hud_menu.on then return hud_prio(f) end
  if sf and f.returnValue == 'GOTO_LEVEL' and f.enabled ~= false and newest_level(sf) == f then return PICK end
  if sf and current_pack(f) then return PICK end
  return np or name_prio(f)
end

local function cumulative_scale(f)
  local F = type(ui) == 'table' and ui.Frame
  local sx, sy = call(F and F.getCumulativeScale, f)
  return num(sx) or 1, num(sy) or 1
end

-- The frame's box in its parent's coordinates, and where to touch it.
-- A picture (ui.Image and the buttons made from it) is drawn with its
-- sprite's pivot at (x, y) and hit-tested (ui.Image.hitTest) over the frame's
-- w and h -- the sprite's size, set with its picture -- about its pivot (px,
-- py: the sprite's; w / 2, h / 2 without one; hanchor / vanchor LEFT, RIGHT,
-- TOP, BOTTOM put it at an edge), times ui.Frame.getCumulativeScale (the
-- frame's scale and every frame's above it) and privateScaleX / Y. A button
-- held down is drawn smaller (its scaleX is originalScaleX x 0.9 while down):
-- its box is the one it has at rest. Mirrored (a negative scale), the picture
-- lies the other way about the pivot; the touch stays in the middle of the
-- box. A BGBox button: its blocks' box; an InvisibleButton: width x height
-- about (x, y); other frames: w, h, px, py.
local function sprite_drawn(f)
  local U = ui
  if type(U) ~= 'table' then return false end
  local ds, ht = f.drawSelf, f.hitTest
  return (type(U.ImageButton) == 'table' and (ds == U.ImageButton.drawSelf or ht == U.ImageButton.hitTest)) or
         (type(U.Image) == 'table' and (ds == U.Image.drawSelf or ht == U.Image.hitTest))
end

-- A picture button whose picture cannot be measured for a moment keeps the
-- box it last had, about its place. Weak: frames go.
local good_box = setmetatable({}, {__mode = 'k'})
local box_said = setmetatable({}, {__mode = 'k'})
local function box(f, sd)
  local x, y = num(f.x) or 0, num(f.y) or 0
  if sd == nil then sd = sprite_drawn(f) end
  if sd then
    local bw, bh = num(f.w), num(f.h)
    local img = type(f.image) == 'string' and f.image ~= '' and f.image or nil
    local px, py = num(f.px), num(f.py)
    if (not bw or not bh or bw <= 0 or bh <= 0) and img and type(res) == 'table' then
      bw, bh = call(res.getSpriteBounds, img)
      bw, bh = num(bw), num(bh)
      if bw and bh and bw > 0 and bh > 0 and not px then
        px, py = call(res.getSpritePivot, img)
        px, py = num(px), num(py)
      end
    end
    if bw and bh and bw > 0 and bh > 0 then
      px, py = px or bw * 0.5, py or bh * 0.5
      if f.hanchor == 'LEFT' then px = 0 elseif f.hanchor == 'RIGHT' then px = bw end
      if f.vanchor == 'TOP' then py = 0 elseif f.vanchor == 'BOTTOM' then py = bh end
      local csx, csy = cumulative_scale(f)
      csx, csy = csx * (num(f.privateScaleX) or 1), csy * (num(f.privateScaleY) or 1)
      local ox, oy, s_x, s_y = num(f.originalScaleX), num(f.originalScaleY), num(f.scaleX), num(f.scaleY)
      if ox and s_x and s_x ~= 0 then csx = csx * ox / s_x end
      if oy and s_y and s_y ~= 0 then csy = csy * oy / s_y end
      local ax, ay = mabs(csx), mabs(csy)
      if ax > 0 and ay > 0 then
        local x0 = csx >= 0 and x - px * ax or x - (bw - px) * ax
        local y0 = csy >= 0 and y - py * ay or y - (bh - py) * ay
        local tx, ty = x0 + bw * ax * 0.5, y0 + bh * ay * 0.5
        local g = good_box[f]
        if not g then
          g = {}
          good_box[f] = g
        end
        g[1], g[2], g[3], g[4], g[5], g[6] = x0 - x, y0 - y, bw * ax, bh * ay, tx - x, ty - y
        return x0, y0, bw * ax, bh * ay, tx, ty
      end
    end
    local g = good_box[f]
    if g then
      if not box_said[f] then
        box_said[f] = true
        vnote(sfmt('box: %s (picture %s not measured now) keeps its last box', lname(f.name or f.returnValue),
                  lname(f.image)))
      end
      return x + g[1], y + g[2], g[3], g[4], x + g[5], y + g[6]
    end
  end
  -- a BGBox button: its blocks' size about its left / top blocks
  if type(f.getTotalW) == 'function' and type(f.getTotalH) == 'function' then
    local tw, th = num(call(f.getTotalW, f)), num(call(f.getTotalH, f))
    if tw and th and tw > 0 and th > 0 then
      local lw, tb = num(call(f.getLeftBlockW, f)) or 0, num(call(f.getTopBlockH, f)) or 0
      local csx, csy = cumulative_scale(f)
      csx, csy = mabs(csx), mabs(csy)
      local x0, y0 = x - lw * csx, y - tb * csy
      return x0, y0, tw * csx, th * csy, x0 + tw * csx * 0.5, y0 + th * csy * 0.5
    end
  end
  local w, h = num(f.w) or 0, num(f.h) or 0
  local sx, sy = num(f.scaleX) or 1, num(f.scaleY) or 1
  if (w <= 0 or h <= 0) and num(f.width) and num(f.height) and f.width > 0 and f.height > 0 then
    -- an InvisibleButton: width x height about its place
    w, h = f.width * mabs(sx), f.height * mabs(sy)
    return x - w * 0.5, y - h * 0.5, w, h, x, y
  end
  if w <= 0 or h <= 0 then return nil end
  local px, py = num(f.px) or 0, num(f.py) or 0
  local x0, y0
  if sx >= 0 then x0 = x - px * sx else sx = -sx; x0 = x - (w - px) * sx end
  if sy >= 0 then y0 = y - py * sy else sy = -sy; y0 = y - (h - py) * sy end
  return x0, y0, w * sx, h * sy, x0 + w * sx * 0.5, y0 + h * sy * 0.5
end

-- Where each picture button was last drawn: ImageButton.drawSelf(self, x, y,
-- sx, sy, ...) draws its picture with its pivot at x + self.x, y + self.y
-- (Image.drawSelf). A button the scan places more than 30 px from where it
-- is drawn, the same way three scans running and no page sliding, is placed
-- where it is drawn (and the log says so once).
local drawn_at = setmetatable({}, {__mode = 'k'})
local walk_at = setmetatable({}, {__mode = 'k'})
local drift = setmetatable({}, {__mode = 'k'})
local function hook_draw()
  local IB = type(ui) == 'table' and ui.ImageButton
  if type(IB) ~= 'table' or rawget(IB, '__abse_drawSelf') then return end
  local orig = rawget(IB, 'drawSelf')
  if type(orig) ~= 'function' then return end
  rawset(IB, '__abse_drawSelf', orig)
  rawset(IB, 'drawSelf', function(self, x, y, ...)
    local r = drawn_at[self]
    if not r then
      r = {}
      drawn_at[self] = r
    end
    r[1], r[2], r[3] = (num(x) or 0) + (num(self.x) or 0), (num(y) or 0) + (num(self.y) or 0), frame_no
    return orig(self, x, y, ...)
  end)
end

local items, nitems, big
-- every button of the screen, all its pages (an episode of six pages of
-- levels has well over a hundred buttons)
local MAXB = 256

-- stable ids for the frames seen (weak: a frame that goes, goes)
local ids, next_id = setmetatable({}, {__mode = 'k'}), 10
local function id_of(f)
  local i = ids[f]
  if not i then
    i = next_id
    next_id = next_id + 1
    ids[f] = i
  end
  return i
end

-- what the last scan saw of each item, by id: the scrolling page it is in
-- and where it is against that page's box (for bringing the focused item
-- into view)
local seen, seen_next = {}, {}

-- the frames behind the ids (the focused one's sprite)
local frame_of = setmetatable({}, {__mode = 'v'})
-- this scan's items for the log: id=name;x.y
local desc = {}

-- A key for the button that stays the same when its screen is made again
-- (an episode, a level, a pause page button): its name, else what it
-- returns and its picture -- two hashes of it, 12 bits each, in 24 bits
-- (lua_Number is a 4-byte float here: integers are exact to 2^24). Level
-- buttons go by their level's name (meta.levelName: their own names are
-- page and place, the same in every episode); the shop's cards' buy buttons
-- by their card's name.
local level_keys = {}
-- this scan: a level's end screen (LevelEndRoot) -- its buttons' keys get
-- the screen's own address, so a new end screen never comes back to the
-- button used on the last one (Restart): it starts on its best, Next
local key_salt

local function key_of(f)
  local meta = f.meta
  local s
  if type(meta) == 'table' and type(meta.levelName) == 'string' then
    s = 'L:' .. meta.levelName
  elseif f.name == 'buyButton' and type(f.parent) == 'table' and type(f.parent.name) == 'string' then
    s = f.parent.name .. '/buy'
  elseif type(f.name) == 'string' and f.name ~= '' and f.name ~= 'UNDEFINED' then
    s = f.name
  else
    s = tostring(f.returnValue or '') .. '|' .. tostring(f.image or '')
  end
  if key_salt then s = s .. key_salt end
  local a, b = 0, 0
  for i = 1, #s do
    local c = s:byte(i)
    a = (a * 251 + c) % 4093
    b = (b * 241 + c) % 4091
  end
  return a * 4096 + b + 1
end

-- an item: the frame and its box; its line is made once the scan is done
-- (the tabs' roles need every tab)
local function add_item(f, x, y, w, h, tx, ty, shape, prio, id, vis, dis, key, role, spr)
  if nitems >= MAXB then return end
  nitems = nitems + 1
  items[nitems] = {f = f, x = x, y = y, w = w, h = h, tx = tx, ty = ty, shape = shape, prio = prio, id = id,
                   vis = vis, dis = dis, key = key, role = role, spr = spr}
end

local function item_line(it)
  local sw, sh = screen_w(), screen_h()
  return sfmt('%.4f %.4f %.4f %.4f %.4f %.4f %d %d %d %d %d %d %d %s', it.x / sw, it.y / sh, it.w / sw, it.h / sh,
              it.tx / sw, it.ty / sh, it.shape, it.prio, it.id, it.vis, it.dis, it.key, it.role, it.spr)
end

-- a button's picture for the focus ring's shape: SPRITE:flip, '-' none
local function sprite_of(f)
  if type(f.image) ~= 'string' or f.image == '' then return '-' end
  local img = ssub(f.image:gsub('[^%w_]', ''), 1, 39)
  if img == '' then return '-' end
  local csx, csy = cumulative_scale(f)
  return sfmt('%s:%d', img, (csx < 0 and 1 or 0) + (csy < 0 and 2 or 0))
end

-- An item (its middle x, y; its size w, h) on the screen: its middle on the
-- screen, and inside its page's clip give or take 30% of its size.
local function on_screen(clip, x, y, w, h)
  if x < 0 or y < 0 or x > screen_w() or y > screen_h() then return false end
  if clip then
    local mx, my = (w or 0) * 0.3, (h or 0) * 0.3
    return x >= clip[1] - mx and y >= clip[2] - my and x <= clip[3] + mx and y <= clip[4] + my
  end
  return true
end

-- The arrows of a scrolling page (SCROLL_LEFT / SCROLL_RIGHT, left_button /
-- right_button: the PC edition's, and the power-up tutorial's): not focus
-- stops -- a push past the last item on the screen turns the page -- but L /
-- R press them, as a finger would. (On Android the episode and level pages
-- have none: L / R turn the page, or press a tab -- below.)
local function arrow_role(f)
  local img = slower(tostring(f.image or ''))
  local rv = tostring(f.returnValue or '')
  if rv == 'SCROLL_LEFT' or (f.name == 'left_button' and sfind(img, 'button_arrow_', 1, true)) then return ROLE_PREV end
  if rv == 'SCROLL_RIGHT' or (f.name == 'right_button' and sfind(img, 'button_arrow_', 1, true)) then return ROLE_NEXT end
  return nil
end

-- Tabs: the episode page's seasons (TAB_CLICKED, meta the year; the one
-- showing is activeTab.activeItem) and the shop's pages (GOTO_PRODUCT, meta
-- the page; the one showing is the shop's currentScrollIndex). The tabs
-- either side of the one showing are what L / R press (the game's own tab,
-- with its click), and stay focus stops.
local shop_page -- this scan: the shop's page showing, or nil
local active_tab -- this scan: the episode page's season tab showing, or nil
local function tab_group(f)
  local rv = f.returnValue
  if rv == 'TAB_CLICKED' then return 1, f == active_tab end
  if rv == 'GOTO_PRODUCT' and shop_page and num(f.meta) then return 2, f.meta == shop_page end
  return nil
end

-- The screen's back or close button (B presses it, as a finger would: it
-- goes in, clicks, and does what it does): one per screen, the best of the
-- candidates (scored here; buttons() gives the role to the best, topmost
-- first among equals, after the scan):
--   3  the game's own back buttons (backButton, the ones that click
--      'menu_back'); on the pause page Resume (BACK_TO_GAME); on the main
--      menu only an open slider's button (it closes the slider; nothing
--      quits from there)
--   2  BACK, BACK_TO_..., RETURN_TO_... (the level's end's menu button: what
--      Android's back does there), GOTO_MAIN_MENU
--   1  a popup's or page's close button: CLOSE..., ..._CLOSE, CANCEL
-- A button that removes something (the quest log's X on a quest,
-- CLOSE_QUEST: "dismiss this quest?") is never B: B leaves the screen by
-- its back button, and the X is a focus stop like any button.
local side_btn -- this scan: the main menu's open slider's button
local main_menu -- this scan: the main menu is the page
local pause_open -- this scan: a level's pause page is up
local pause_pp   -- this scan: that pause page (its frame)
local NOT_BACK = {CLOSE_QUEST = true, CLOSE_TIDBIT_CONFIRM = false}
local function back_static(f)
  local rv = type(f.returnValue) == 'string' and string.upper(f.returnValue) or ''
  if NOT_BACK[rv] then return 0 end
  if f.name == 'backButton' or f.clickSound == 'menu_back' then return 3 end
  if rv == 'BACK' or sfind(rv, '^BACK_TO_') or sfind(rv, '^RETURN_TO_') or rv == 'GOTO_MAIN_MENU' or
     rv == 'SUBPAGE_BACK_CLICKED' then
    return 2
  end
  if sfind(rv, '^CLOSE') or sfind(rv, '_CLOSE$') or rv == 'CANCEL' then return 1 end
  return 0
end
-- st: back_static(f), when the caller has it
local function back_score(f, st)
  if main_menu then return f == side_btn and 3 or 0 end
  if pause_open then
    -- the pause page's own buttons: only Resume; a popup over it (the quest
    -- log, opened from it) goes by its own (its close button) -- round 8's B
    -- there resumed the level under the open quest log
    local g, under = f, false
    for _ = 1, 10 do
      if type(g) ~= 'table' then break end
      if g == pause_pp then
        under = true
        break
      end
      g = g.parent
    end
    if under then return (f.name == 'buttonResume' or f.returnValue == 'BACK_TO_GAME') and 3 or 0 end
  end
  return st or back_static(f)
end

local sig_frame -- the topmost frame that takes every touch, this scan
local sig_child  -- the topmost child of a menu holding buttons (an overlay of the page), this scan
local pager      -- the topmost scrolling page seen, this scan

local function is_pager(f)
  return type(f.scroll) == 'table' and type(f.next) == 'function' and type(f.previous) == 'function'
end

-- Collect the buttons under f, topmost first; ox, oy = where f's coordinate
-- space starts on screen. Returns whether f (or a frame in it) takes every
-- touch: then what is under it is hidden and not collected.
local turning -- (below: a page is turning)
-- A frame that is only a container of buttons, never one itself: a slider
-- (the main menu's MainMenuSlider, the HUD's power-ups: a state 'OPEN' /
-- 'CLOSED'... and toggle()) -- its buttons are the items. (A ToggleButton's
-- state is a number.)
local function container_only(f)
  return type(f.state) == 'string' and type(f.toggle) == 'function'
end
-- The scan runs every update, over every frame of the screen (a page of
-- packs is some 700): what does not change from one update to the next is
-- kept (weak: frames go).
--   SC.fact[f]: a frame's own facts -- does it answer touches, and for a
--     button its id, key, picture, roles, priority by name, back score --
--     made again every half second (and for a new level end screen: keys)
--   SC.quiet[f]: a frame whose children hold nothing to press (no frame
--     there answers a touch, scrolls or takes every touch: a pack's picture,
--     title and counts): its children are not walked again until the frame
--     number kept, or until their number changes. Never the menus' own
--     children (popups come and go there).
--   SC.h, SC.s: frames answering touches and scrolling frames walked so far
local SC = {fact = setmetatable({}, {__mode = 'k'}), quiet = setmetatable({}, {__mode = 'k'}), h = 0, s = 0,
            hid = setmetatable({}, {__mode = 'k'}), far = setmetatable({}, {__mode = 'k'})}

-- A hidden frame: is there a frame answering touches in it (it may show any
-- moment, its buttons with it)? Looked at again every second.
local function hidden_buttons(f, base)
  local c = SC.hid[f]
  if c and c[1] > frame_no then return c[2] end
  local found = false
  local function look(g, depth)
    if found or depth > 8 or type(g) ~= 'table' then return end
    if handles(g, base) then
      found = true
      return
    end
    local ch = g.children
    if type(ch) == 'table' then
      for i = 1, #ch do look(ch[i], depth + 1) end
    end
  end
  look(f, 0)
  if not c then
    c = {}
    SC.hid[f] = c
  end
  c[1], c[2] = frame_no + 50 + (frame_no % 20), found
  return found
end

-- The game's popups (ui.MessageBox, the prompts...): wherever one is added
-- (the Bird Wear tutorial goes into the journal popup itself, not onto the
-- page), what is under it takes no touch.
-- (the classes in ui or the game's globals; calendar.* in the calendar table)
local MODAL_CLASSES = {'MessageBox', 'ConfirmPrompt', 'Prompt', 'ImagePrompt', 'ConfirmImagePrompt', 'TidbitPopup',
                       'AppraterPopup', 'SlingScopeOfferPopup', 'TournamentStarLockPopup', 'TournamentTutorialPopup',
                       'BuyAttemptsPopup', 'ShowTournamentSummary', 'OpenTournamentEgg', 'BuyEpisodePopup',
                       'UnlockEpisodePopup', 'AssetDownloaderPrompt', 'TutorialBirdRewardPopup', 'IngameCurrencyPopup',
                       'BuyPowerupsPopup', 'BirdCoinPopup', 'BoomboxReminderPopup', 'BoomerangBirdPopup',
                       'PowerbirdReminderPopup', 'CombinedTutorialPopup', 'PigsDayConfirmPopup', 'RewardPopup',
                       'StarPopup', 'facebookLoginPopup', 'calendar.NoAccessPopup', 'calendar.PigsDayPopup',
                       'calendar.TimerPopup'}
function SC.modal(f)
  local U = ui
  if type(U) ~= 'table' then return false end
  local set = SC.modal_set
  if not set or SC.modal_ui ~= U or frame_no - (SC.modal_at or 0) > 600 then
    set = {}
    for _, n in ipairs(MODAL_CLASSES) do
      local t, k = n:match('^(%w+)%.(%w+)$')
      local c
      if t then
        local tt = (GAME and rawget(GAME, t)) or rawget(real_G, t)
        c = type(tt) == 'table' and rawget(tt, k) or nil
      else
        c = rawget(U, n) or (GAME and rawget(GAME, n)) or rawget(real_G, n)
      end
      if type(c) == 'table' then set[c] = true end
    end
    -- (made again now and then: the game defines some as it goes)
    SC.modal_set, SC.modal_ui, SC.modal_at = set, U, frame_no
  end
  local m = getmetatable(f)
  for _ = 1, 5 do
    if m == nil then return false end
    if set[m] then return true end
    m = getmetatable(m)
  end
  return false
end

local function facts(f, base)
  local fa = SC.fact[f]
  if fa and fa.till > frame_no and fa.salt == key_salt and fa.base == base then return fa end
  if not fa then
    fa = {}
    SC.fact[f] = fa
  end
  fa.till = frame_no + 24 + (SC.h % 12) -- (spread: not all on one update)
  fa.salt, fa.base = key_salt, base
  fa.h = handles(f, base)
  fa.co = fa.h and container_only(f)
  fa.sd = sprite_drawn(f)
  fa.modal = SC.modal(f)
  fa.bw = nil
  if fa.h and not fa.co then
    -- its box about its place (x, y): the scan moves it with the frame, and
    -- measures it again only for the focus (a pack's card is measured once
    -- in half a second, not every update)
    local x0, y0, w0, h0, tx0, ty0 = box(f, fa.sd)
    if x0 then
      local fx, fy = num(f.x) or 0, num(f.y) or 0
      fa.bx, fa.by, fa.bw, fa.bh, fa.btx, fa.bty = x0 - fx, y0 - fy, w0, h0, tx0 - fx, ty0 - fy
    end
    fa.id = id_of(f)
    fa.key = key_of(f)
    fa.role = arrow_role(f) or ROLE_BUTTON
    fa.spr = sprite_of(f)
    fa.np = name_prio(f)
    fa.bs = back_static(f)
    local meta = f.meta
    fa.lvl = type(meta) == 'table' and type(meta.levelName) == 'string' and meta.levelName or nil
  end
  return fa
end

local collect
-- top: f is the topmost child of a menu's root (the page): a popup pushed
-- onto the page (EID_PUSH_FRAME: the first-time tutorials, the level's end
-- screens) is a frame of no size that takes every touch (its answer to
-- anything not its own is 'BLOCK'): what is under it is hidden.
collect = function(f, ox, oy, depth, clip, base, sf, top, layer)
  if depth > 20 then return false end
  if not live(f) then
    -- The tab showing in the journal (CHANGE_TAB): the game hides its button
    -- and draws the tab's picture in its place. It stays a focus stop (A on
    -- it does nothing), so the focus stays on a tab just pressed.
    if not (type(f) == 'table' and f.visible == false and f.active ~= false and f.returnValue == 'CHANGE_TAB') then
      -- hidden: a button, or frames that may hold some, keep its parent's
      -- children walked (they may show any moment)
      if type(f) == 'table' and hidden_buttons(f, base) then SC.h = SC.h + 1 end
      return false
    end
  end
  local fx, fy = num(f.x) or 0, num(f.y) or 0
  local cx, cy, cclip, csf = ox + fx, oy + fy, clip, sf
  if type(f.scroll) == 'table' then
    SC.s = SC.s + 1
    if is_pager(f) then csf = f end
    -- a ScrollFrame: its children are moved by the scroll (not scaled in
    -- Seasons), shown inside its clip (screen coordinates, as
    -- ScrollFrame.draw hands it to setScreenClipRect), else its box
    cx = cx - (num(f.scroll.x) or 0)
    cy = cy - (num(f.scroll.y) or 0)
    local w, h = num(f.w) or 0, num(f.h) or 0
    local fc = f.clip
    if type(fc) == 'table' and num(fc.x) and num(fc.y) and num(fc.w) and num(fc.h) and fc.w > 0 and fc.h > 0 then
      cclip = {fc.x, fc.y, fc.x + fc.w, fc.y + fc.h}
    elseif w > 0 and h > 0 then
      cclip = {ox + fx, oy + fy, ox + fx + w, oy + fy + h}
    end
    if is_pager(f) and not pager then pager = f end
  end
  local before = nitems
  local blocks = false
  local ch = f.children
  if type(ch) == 'table' then
    local q = depth >= 2 and SC.quiet[f]
    if not (q and q[1] > frame_no and q[2] == #ch) then
      local h0, s0 = SC.h, SC.s
      local sc0 = SC.cur
      if type(f.scroll) == 'table' then SC.cur = f end
      local first = depth == 0
      for i = #ch, 1, -1 do
        local c = ch[i]
        local cfa = type(c) == 'table' and SC.fact[c]
        if collect(c, cx, cy, depth + 1, cclip, base, csf, first or (cfa and cfa.modal) or false,
                   depth == 0 and c or layer) then
          blocks = true
          break
        end
        if first and live(c) then first = false end
      end
      SC.cur = sc0
      if depth >= 2 and not blocks and nitems == before and SC.h == h0 and SC.s == s0 then
        if not q then
          q = {}
          SC.quiet[f] = q
        end
        q[1], q[2] = frame_no + 20 + (#ch % 8), #ch
      elseif q then
        SC.quiet[f] = nil
      end
    end
  end
  local fa = facts(f, base)
  local btn = fa.h and not fa.co
  if fa.h then SC.h = SC.h + 1 end
  local inner = nitems > before -- buttons inside f (f is a container of them)
  if top and inner and btn and not (fa.bw or box(f, fa.sd)) then
    blocks = true
  end
  if fa.modal and inner then blocks = true end
  if btn then
    local x, y, w, h, tx, ty
    if fa.bw and f ~= SC.focus_f then
      x, y, w, h, tx, ty = fx + fa.bx, fy + fa.by, fa.bw, fa.bh, fx + fa.btx, fy + fa.bty
    else
      x, y, w, h, tx, ty = box(f, fa.sd)
    end
    if x then
      x, y, tx, ty = ox + x, oy + y, ox + tx, oy + ty
      -- placed where it is drawn, when the scan has it far off (above)
      local px_, py_ = ox + fx, oy + fy
      local r, pw = drawn_at[f], walk_at[f]
      if not pw then
        walk_at[f] = {px_, py_, true}
      end
      if r and pw and r[3] >= frame_no - 2 and not (sf and turning(sf)) then
        local dx, dy = r[1] - pw[1], r[2] - pw[2]
        local d = drift[f]
        if dx * dx + dy * dy > 900 then
          if d and mabs(d[1] - dx) < 4 and mabs(d[2] - dy) < 4 then
            d[3] = d[3] + 1
          else
            d = {dx, dy, 1}
            drift[f] = d
          end
        else
          drift[f] = nil
          d = nil
        end
        if d and d[3] >= 3 then
          x, y, tx, ty = x + d[1], y + d[2], tx + d[1], ty + d[2]
          if not d[4] then
            d[4] = true
            vnote(sfmt('box: %s is drawn %.0f.%.0f from where the scan has it: placed where it is drawn',
                      lname(f.name or f.returnValue or f.image), d[1], d[2]))
          end
        end
      end
      if pw then pw[1], pw[2] = px_, py_ end
      if w * h >= big then blocks = true end
      -- (a locked level or a disabled button is a stop for the focus too, as
      -- on a console -- A on it does what a touch does -- but never the
      -- first one; a disabled button is a stop only when it still answers a
      -- touch: disabledReturnValue)
      local dis = (f.enabled == false or f.disabled == true) and 1 or 0
      if nitems == before and w * h < big and not (num(f.alpha) and f.alpha <= 0.05) and
         (dis == 0 or f.disabledReturnValue ~= nil) then
        local round = (w / h > 0.8 and w / h < 1.25) and 1 or 0
        -- (a level's button is a tile: a rounded box when its picture's
        -- outline is not known -- the advent calendar's square doors got a
        -- circle; round 4)
        if fa.lvl then round = 0 end
        -- (+2: a card on the episode strip -- a push along it stays on it)
        if sf and sf.freeScroll == true and type(sf.getEpisodeAt) == 'function' then round = round + 2 end
        local vis = on_screen(clip, x + w * 0.5, y + h * 0.5, w, h) and 1 or 0
        local id = fa.id
        local role = fa.role
        local key = fa.key
        if fa.lvl then level_keys[fa.lvl] = key end
        frame_of[id] = f
        local pr = (dis == 1 or role == ROLE_PREV or role == ROLE_NEXT) and 0 or prio_of(f, sf, fa.np)
        seen_next[id] = {p = sf, x = x + w * 0.5, y = y + h * 0.5, w = w, h = h, clip = clip, vis = vis, prio = pr}
        add_item(f, x, y, w, h, tx, ty, round, pr, id, vis, dis, key, role, fa.spr)
        local it = items[nitems]
        if role == ROLE_BUTTON then it.bscore = back_score(f, fa.bs) end
        it.layer = layer or f
        -- (for the updates between scans: the scrolling frame it is in and
        -- its scroll now, its parent's place, its clip, its seen entry)
        local sc = SC.cur
        it.sc = sc
        if sc then it.ssx, it.ssy = num(sc.scroll.x) or 0, num(sc.scroll.y) or 0 end
        it.ox, it.oy, it.clip, it.seen, it.fa = ox, oy, clip, seen_next[id], fa
        if verbose then
          local nm = type(f.name) == 'string' and f.name ~= 'UNDEFINED' and f.name or f.returnValue or f.image
          desc[#desc + 1] = sfmt('%d=%s;%.0f.%.0f%s%s%s', id, lname(nm), x + w * 0.5, y + h * 0.5,
                                 dis == 1 and '+locked' or '', vis == 1 and '' or '+off',
                                 (items[nitems].bscore or 0) > 0 and ('+back' .. items[nitems].bscore) or
                                   role >= ROLE_PREV and '+arrow' or '')
        end
      end
    end
  end
  if not blocks and depth == 0 and blocking_popup(f) then
    blocks = true
  end
  if depth == 1 and inner and not sig_child then sig_child = f end
  if blocks and not sig_frame then sig_frame = f end
  return blocks
end

-- the menus, in the order the touches reach them
local function menus_in_order()
  local m = mm()
  local out = {}
  if not m or type(m.menus) ~= 'table' then return out end
  local order = type(m.input_order) == 'table' and m.input_order or {'notifications', 'root'}
  for _, name in ipairs(order) do
    local f = m.menus[name]
    if type(f) == 'table' then out[#out + 1] = {name = name, f = f} end
  end
  return out
end

local open_slider, is_main_menu

-- After the scan: the tabs either side of the one showing take their roles
-- (by their place on the screen, left and right of it)
local function tab_roles()
  local groups = {}
  for i = 1, nitems do
    local it = items[i]
    local g, cur = tab_group(it.f)
    if g and it.role == ROLE_BUTTON then
      local t = groups[g]
      if not t then
        t = {}
        groups[g] = t
      end
      t[#t + 1] = it
      if cur then t.cur = it end
    end
  end
  for _, t in pairs(groups) do
    local c = t.cur
    if c then
      local prev, next_
      for _, it in ipairs(t) do
        if it ~= c then
          local d = (it.x + it.w * 0.5) - (c.x + c.w * 0.5)
          if d < 0 and (not prev or d > (prev.x + prev.w * 0.5) - (c.x + c.w * 0.5)) then prev = it end
          if d > 0 and (not next_ or d < (next_.x + next_.w * 0.5) - (c.x + c.w * 0.5)) then next_ = it end
        end
      end
      if prev then prev.role = ROLE_TAB_PREV end
      if next_ then next_.role = ROLE_TAB_NEXT end
    end
  end
end

local tap_anywhere -- this scan: a popup with no buttons is on top

-- Between scans. The whole scan (above) runs when the screen may have
-- changed: a new page or popup (QS: the page, its frames showing, the popups
-- showing, the episode page's frame, the pause page), a button pressed or a
-- finger -- then again 1, 2, 4, 8, 16 and 30 updates after, while things
-- open and move (round 2 scanned every update for 20-30 updates: on
-- hardware a scan costs some 20 ms of a 16.7 ms frame, and each one dropped
-- a frame) -- and once a second.
-- The updates between move each item with the scrolling frame it is in (the
-- episode strip as it glides) and measure the focused one again (its ring);
-- with nothing moved, the last list goes back as it was.
local LS = {at = -100, bt = -100, sig = 'none', q = {}, qs = {},
            STEPS = {[0] = true, [1] = true, [2] = true, [4] = true, [8] = true, [16] = true, [30] = true}}
function LS.trigger() LS.bt = frame_no end
function LS.quick(q)
  local m = mm()
  local root = root_page()
  q[1] = root or false
  q[2] = m and m.allowInput ~= false or false
  local n, top, shown = 0, false, 0
  local ch = root and root.children
  if type(ch) == 'table' then
    n = #ch
    top = ch[n] or false
    for i = 1, n do
      if live(ch[i]) then shown = shown + 1 end
    end
  end
  q[3], q[4], q[5] = n, top, shown
  local nf = notificationsFrame
  local nn, ns = 0, 0
  ch = type(nf) == 'table' and nf.children
  if type(ch) == 'table' then
    nn = #ch
    for i = 1, nn do
      if live(ch[i]) then ns = ns + 1 end
    end
  end
  q[6], q[7] = nn, ns
  local cmf = root and child(root, 'combinedMenuFrame')
  q[8] = type(cmf) == 'table' and cmf.currentFrame or false
  local _, pp = hud()
  q[9] = type(pp) == 'table' and pp.visible == true
  return q
end

function LS.light()
  local ff = SC.focus_f
  local any = false
  for i = 1, nitems do
    local it = items[i]
    local moved = false
    local sc = it.sc
    if sc then
      local s = sc.scroll
      if type(s) == 'table' then
        local sx, sy = num(s.x) or it.ssx, num(s.y) or it.ssy
        local dx, dy = sx - it.ssx, sy - it.ssy
        if dx ~= 0 or dy ~= 0 then
          it.x, it.y, it.tx, it.ty = it.x - dx, it.y - dy, it.tx - dx, it.ty - dy
          it.ox, it.oy = it.ox - dx, it.oy - dy
          it.ssx, it.ssy = sx, sy
          moved = true
        end
      end
    end
    if it.f == ff and it.fa then
      local x, y, w, h, tx, ty = box(ff, it.fa.sd)
      if x then
        x, y, tx, ty = it.ox + x, it.oy + y, it.ox + tx, it.oy + ty
        if x ~= it.x or y ~= it.y or w ~= it.w or h ~= it.h or tx ~= it.tx or ty ~= it.ty then
          it.x, it.y, it.w, it.h, it.tx, it.ty = x, y, w, h, tx, ty
          moved = true
        end
      end
    end
    if moved then
      local cx, cy = it.x + it.w * 0.5, it.y + it.h * 0.5
      it.vis = on_screen(it.clip, cx, cy, it.w, it.h) and 1 or 0
      local e = it.seen
      if e then e.x, e.y, e.w, e.h, e.vis = cx, cy, it.w, it.h, it.vis end
      any = true
    end
  end
  return any
end

-- The episode strip's cards more than a card and a half beyond its clip
-- (SC.far): the game updates all 31 every frame (EpisodeButton.update: ten
-- getChild calls, the episode's lock and star checks, the cloud icon --
-- with Frame.update under it, half of a menu frame on hardware, round 5's
-- [prof]); the far ones are not updated (OX.cull_cards) until they come near.
function LS.mark_far()
  local far = SC.far
  for i = 1, nitems do
    local it = items[i]
    if it.shape and it.shape >= 2 then
      local c = it.clip
      local cx, m = it.x + it.w * 0.5, it.w * 1.5
      if c and (cx < c[1] - m or cx > c[3] + m) then far[it.f] = true else far[it.f] = nil end
    end
  end
end

function LS.lines()
  -- each item's line, made again only when something in it changed
  local lines = {}
  local sw, sh = screen_w(), screen_h()
  for i = 1, nitems do
    local it = items[i]
    local fa = SC.fact[it.f]
    local c = fa and fa.line
    if c and c[1] == it.x and c[2] == it.y and c[3] == it.w and c[4] == it.h and c[5] == it.tx and
       c[6] == it.ty and c[7] == it.prio and c[8] == it.vis and c[9] == it.dis and c[10] == it.role and
       c[11] == it.shape and c[12] == sw and c[13] == sh and c[14] == it.key and c[15] == it.spr then
      lines[i] = c[16]
    else
      local ln = item_line(it)
      if fa then
        c = c or {}
        fa.line = c
        c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8] = it.x, it.y, it.w, it.h, it.tx, it.ty, it.prio, it.vis
        c[9], c[10], c[11], c[12], c[13], c[14], c[15], c[16] = it.dis, it.role, it.shape, sw, sh, it.key, it.spr, ln
      end
      lines[i] = ln
    end
  end
  LS.list = concat(lines, ' ')
  return LS.list
end

local function buttons(full)
  pcall(hook_draw)
  -- the screen as it was at the last scan: only follow the scroll
  local q = LS.quick(LS.qs)
  local same = LS.q[1] ~= nil
  for i = 1, 9 do
    if q[i] ~= LS.q[i] then same = false end
    LS.q[i] = q[i]
  end
  if not same then LS.trigger() end
  local since = frame_no - LS.bt
  if not full and same and not (since >= 0 and LS.STEPS[since]) and frame_no - LS.at < 60 and LS.sig ~= 'busy' then
    -- (an item that moved, the focused one measured again: the lines again)
    if LS.light() or not LS.list then
      LS.mark_far()
      return nitems, LS.lines(), LS.sig
    end
    return nitems, LS.list, LS.sig
  end
  -- (counted, for the log: how often and why the whole scan runs)
  local why = full and 'asked' or not same and 'screen' or (since >= 0 and LS.STEPS[since]) and 'after' or 'second'
  LS.n = LS.n or {}
  LS.n[why] = (LS.n[why] or 0) + 1
  if frame_no - (LS.n_at or 0) >= 600 then
    local n = LS.n
    local total = (n.asked or 0) + (n.screen or 0) + (n.after or 0) + (n.second or 0)
    if total > 30 then
      note(sfmt('scans: %d whole scans in 10 s -- screen changes %d, after a press or change %d, once a second %d, '
                .. 'asked %d', total, n.screen or 0, n.after or 0, n.second or 0, n.asked or 0))
    end
    LS.n, LS.n_at = {}, frame_no
  end
  LS.at = frame_no
  SC.cur = nil
  items, nitems = {}, 0
  big = screen_w() * screen_h() * 0.7
  sig_frame, sig_child, pager = nil, nil, nil
  tap_anywhere = false
  seen_next = {}
  desc = {}
  local m = mm()
  main_menu = is_main_menu()
  local _, pp = hud()
  pause_open = type(pp) == 'table' and pp.visible == true
  pause_pp = pp
  side_btn = nil
  if main_menu then
    local ok, _, b = pcall(open_slider)
    if ok then side_btn = b end
  end
  local root = root_page()
  key_salt = root and root.name == 'LevelEndRoot' and tostring(root) or nil
  -- the shop's page showing, the season showing
  shop_page, active_tab = nil, nil
  if root then pcall(function()
    if root.name == 'shop' then shop_page = num(root.currentScrollIndex) end
    local esf = child(root, 'episodeSelectionFrame')
    local at = esf and child(esf, 'activeTab')
    if type(at) == 'table' and type(at.activeItem) == 'table' then active_tab = at.activeItem end
  end) end
  -- (another season's tab: the game moves the strip there -- the spring
  -- toward the last focused pack stops, or it would pull the strip back)
  LS.tab = active_tab
  if m and m.allowInput == false then
    LS.sig = 'busy'
    return 0, '', 'busy'
  end
  local base = base_handler()
  local page -- the menu the buttons came from: the popups, else the page
  for _, e in ipairs(menus_in_order()) do
    local before = nitems
    local ok, b = pcall(collect, e.f, 0, 0, 0, nil, base, nil)
    if ok and nitems > before and not page then page = e.f end
    if ok and b then
      page = page or e.f
      if nitems == before and e.f == notificationsFrame then tap_anywhere = true end
      break
    end
  end
  seen = seen_next
  pcall(tab_roles)
  -- the back button: the best candidate of the topmost layer that has one
  -- (a popup's or a pushed screen's before the page's under it), the first
  -- among equals
  local bi, bs, bl = nil, 0, nil
  for i = 1, nitems do
    local it = items[i]
    local sc = it.bscore or 0
    if sc > 0 and it.role == ROLE_BUTTON then
      if not bl then bl = it.layer end
      if it.layer == bl and sc > bs then bi, bs = i, sc end
    end
  end
  if bi then items[bi].role = ROLE_BACK end
  -- The screen's name: the page (menuManager's root, or the popups' frame),
  -- the overlay of it the buttons are in (a popup, the HUD's tutorial, pause
  -- page or end screen), and the episode page's frame showing (its tabs at the
  -- bottom swap the shop, the quests... in the same page). A new name is a
  -- new screen for the focus.
  if not page and root then page = root end
  local sig = (page and ssub(tostring(page), 8) or 'none') .. '/' .. (sig_child and ssub(tostring(sig_child), 8) or '-')
  local cmf = root and child(root, 'combinedMenuFrame')
  if type(cmf) == 'table' and cmf.currentFrame ~= nil then sig = sig .. '/' .. lname(cmf.currentFrame) end
  sig = ssub(sig:gsub('%s', ''), 1, 31)
  LS.sig = sig
  LS.mark_far()
  return nitems, LS.lines(), sig
end

-- The episode page's strip of packs (EpisodeScrollFrame: freeScroll, its
-- target_anchor nil at rest, velX while a finger's fling coasts): the
-- focused pack is always brought to the middle, by a spring on the strip's
-- scroll (critically damped, about a quarter of a second) -- a held push
-- glides along the packs at the repeat's pace, the ring on the pack as it
-- comes (the first build only turned the strip when the focus left its
-- clip, and the ring ran out past the packs while it caught up). A finger
-- on the strip takes it over.
local CAR = {K = 15}
local function is_carousel(p)
  return type(p) == 'table' and p.freeScroll == true and type(p.getEpisodeAt) == 'function'
end
-- the anchor that puts the item (seen[id]) nearest the middle of its clip
local function centring_anchor(e)
  local p = e.p
  local an, sc = p.anchors, p.scroll
  if type(an) ~= 'table' or #an < 1 or type(sc) ~= 'table' then return nil end
  local c = e.clip
  local mx = c and (c[1] + c[3]) * 0.5 or screen_w() * 0.5
  local cx = num(sc.x) or 0
  local best, bd
  for k = 1, #an do
    local a = an[k]
    if type(a) == 'table' then
      local d = mabs(e.x + (cx - (num(a.x) or 0)) - mx)
      if not bd or d < bd then best, bd = k, d end
    end
  end
  return best
end
local function car_target(id)
  local e = seen[id]
  if not e or not is_carousel(e.p) or e.p.dragging == true then return false end
  local k = centring_anchor(e)
  local a = k and e.p.anchors[k]
  if type(a) ~= 'table' or not num(a.x) then return false end
  if CAR.p ~= e.p then CAR.v = 0 end
  CAR.p, CAR.k, CAR.tx, CAR.id = e.p, k, a.x, id
  CAR.moving = true
  return true
end
-- each update: the strip toward its target
local function car_step()
  local p = CAR.p
  if not p or not CAR.moving then return end
  if p.dragging == true or touch_now then
    CAR.moving = false -- (a finger's)
    return
  end
  local sc = p.scroll
  if type(sc) ~= 'table' or not num(sc.x) then
    CAR.moving = false
    return
  end
  local dt = frame_dt()
  local x, v, k = sc.x, CAR.v or 0, CAR.K
  -- (the critically damped spring's own solution over dt: it never
  -- overshoots, however long the frame -- round 5's step-by-step sum went
  -- wild at k dt > 1.5, a menu hitch, and threw the strip end to end)
  local d = x - CAR.tx
  local c = v + k * d
  local e = mexp(-k * dt)
  x = CAR.tx + (d + c * dt) * e
  v = (v - k * c * dt) * e
  if mabs(CAR.tx - x) < 0.5 and mabs(v) < 8 then
    x, v = CAR.tx, 0
    CAR.moving = false
    p.current_anchor = CAR.k
  end
  sc.x, CAR.v = x, v
  p.target_anchor, p.velX = nil, nil
end

local turn_why -- what turned the page last (for the log)

-- A push moved the focus onto an item off the screen in a scrolling page
-- (past the last episode or level on the screen): the page goes straight to
-- the stop (anchor) that shows it -- of those that show it whole, the one
-- nearest where the page is heading -- a little quicker than the game's own
-- turn. Asked for every update until the item is on the screen, so a held
-- push that runs on just re-aims the page, which follows the focus without
-- waiting for each turn to settle. A page without stops is turned a step at
-- a time. Only for that: the port asks with the item's id (reveal) and stops
-- asking once it is on the screen. A page turned by a finger is left where
-- the finger put it.
local REVEAL_VELOCITY = 14 -- ScrollFrame's ease toward its stop (next / previous use 8)
local last_reveal = -100
local revealing -- the page and stop the focus last turned toward
local function reveal(id)
  local e = seen[id]
  if e and is_carousel(e.p) then
    if car_target(id) then turn_why = sfmt('the focus (id %d), centred', id) end
    return
  end
  if not e or e.vis == 1 or type(e.p) ~= 'table' then return end
  local p = e.p
  local c = e.clip
  local lo, hi = c and c[1] or 0, c and c[3] or screen_w()
  local tlo, thi = c and c[2] or 0, c and c[4] or screen_h()
  local an, sc = p.anchors, p.scroll
  if type(an) == 'table' and #an > 0 and type(sc) == 'table' and p.dragging ~= true then
    local cx, cy = num(sc.x) or 0, num(sc.y) or 0
    local hw, hh = (e.w or 0) * 0.5, (e.h or 0) * 0.5
    -- (the episode carousel has no target at rest: the stop it is at)
    local t = num(p.target_anchor) or num(p.current_anchor) or 1
    local best, bd
    for k = 1, #an do
      local a = an[k]
      if type(a) == 'table' then
        local ix = e.x + (cx - (num(a.x) or 0))
        local iy = e.y + (cy - (num(a.y) or 0))
        -- whole inside the clip, give or take 30% of it (as on_screen), its
        -- middle on the screen
        local tx, ty = 0.6 * hw + 1, 0.6 * hh + 1
        local inx = (hi - lo >= 2 * hw) and (ix - hw >= lo - tx and ix + hw <= hi + tx) or (ix >= lo and ix <= hi)
        local iny = (thi - tlo >= 2 * hh) and (iy - hh >= tlo - ty and iy + hh <= thi + ty) or (iy >= tlo and iy <= thi)
        if inx and iny and ix >= 0 and ix <= screen_w() and iy >= 0 and iy <= screen_h() then
          local d = mabs(k - t)
          if not bd or d < bd then best, bd = k, d end
        end
      end
    end
    if not best then
      -- No stop shows it whole where it lies now: the last item that way:
      -- the strip's end stop at once.
      local horiz = #an < 2 or type(an[2]) ~= 'table' or (num(an[2].x) or 0) ~= (num(an[1].x) or 0)
      local back = horiz and e.x < lo or (not horiz) and e.y < tlo
      local last = true
      for oid, o in pairs(seen) do
        if oid ~= id and o.p == p then
          local v, w = horiz and o.x or o.y, horiz and e.x or e.y
          if (back and v < w) or (not back and v > w) then
            last = false
            break
          end
        end
      end
      if last then best = back and 1 or #an end
    end
    if best then
      if best ~= p.target_anchor then
        turn_why = sfmt('the focus (id %d at %.0f.%.0f)', id, e.x, e.y)
        p.target_anchor = best
        p.velX = nil -- (the carousel's coasting stops)
      end
      if (num(p.velocity) or 0) < REVEAL_VELOCITY then p.velocity = REVEAL_VELOCITY end
      revealing = {p = p, k = best}
      return
    end
  end
  if turning(p) or frame_no - last_reveal < 20 then return end
  local back = e.x < lo or e.y < tlo
  local on = e.x > hi or e.y > thi
  if back or on then
    last_reveal = frame_no
    turn_why = sfmt('the focus (id %d at %.0f.%.0f)', id, e.x, e.y)
    if on then pcall(p.next, p) else pcall(p.previous, p) end
  end
end

-- A page is turning while a finger drags it, while it coasts (the episode
-- carousel's velX), while its anchors differ, or while its scroll has not
-- reached the target anchor's place. The episode carousel scrolls freely:
-- its current_anchor is always the nearest stop, and its target_anchor is
-- nil at rest (cleared on arrival).
turning = function(p)
  if type(p) ~= 'table' then return false end
  if p.dragging == true then return true end
  if CAR.moving and CAR.p == p then return true end
  if num(p.velX) and mabs(p.velX) > 0 then return true end
  local c, t = num(p.current_anchor), num(p.target_anchor)
  if c ~= nil and t ~= nil and c ~= t then return true end
  if not t or type(p.anchors) ~= 'table' or type(p.scroll) ~= 'table' then return false end
  local a = p.anchors[t]
  if type(a) ~= 'table' then return false end
  local dx, dy = (num(a.x) or 0) - (num(p.scroll.x) or 0), (num(a.y) or 0) - (num(p.scroll.y) or 0)
  return dx * dx + dy * dy > 4
end

-- a visible button (any depth) whose returnValue / name / image mentions word:
-- its middle on screen
local function find_button(f, ox, oy, word, depth, base)
  if depth > 20 or not live(f) then return nil end
  if handles(f, base) and sfind(names_of(f), word, 1, true) then
    local x, y, w, h, tx, ty = box(f)
    if x then return ox + tx, oy + ty end
  end
  local ch = f.children
  if type(ch) == 'table' then
    local fx, fy = num(f.x) or 0, num(f.y) or 0
    if type(f.scroll) == 'table' then
      fx = fx - (num(f.scroll.x) or 0)
      fy = fy - (num(f.scroll.y) or 0)
    end
    for i = #ch, 1, -1 do
      local x, y = find_button(ch[i], ox + fx, oy + fy, word, depth + 1, base)
      if x then return x, y end
    end
  end
  return nil
end

local function tap_button(root, word)
  local ok, x, y = pcall(find_button, root, 0, 0, word, 0, base_handler())
  if ok and x then return x / screen_w(), y / screen_h() end
  return nil
end

-- ------------------------------------------------------------ the camera
-- The right stick works the camera: left / right move the view along the
-- level, up / down zoom in / out (ZR / ZL zoom too), the level's floor
-- staying at the bottom, as on the Vita's Trilogy.
--   The level's camera (doItAllCamera) sits between the slingshot's camera
-- (cameraAnimationSlider 0) and the castle's (1); a finger's drag moves the
-- slider by its pixels over the distance between the two cameras on screen.
-- The stick does the same: the slider moves, sweepSpeed 0 keeps the view
-- where it is put, a bird followed in the air is let go (cameraTargetObject
-- nil), and the game's own return to the slingshot after the shot is off
-- (allowResetToBirdCamera; Y gives the camera back). The zoom is
-- currentZoomedScale with maxZoomLevel off, between minWorldScale (the
-- whole level) and the camera's own scale (the game's closest), as a pinch
-- sets it. doItAllCamera eases the view toward these at 3.5 a second -- slow
-- for a stick -- so the view is put at once where the eased one would end
-- (getTempBirdCamera / getTempCastleCamera, the cameras as the zoom has
-- them); the stick's own speed eases in and out instead, as in Angry Birds
-- Forever's port: 1.15 screens a second at full stick, x(1 + 1.2 dt) a
-- second's zoom.
local CAM = {
  PAN_SPEED = 1.15, -- screen widths per second, full stick
  ZOOM_SPEED = 1.2, -- zoom per second, full stick: x(1 + 1.2 dt) each update
  EASE = 26,        -- 1/s: how quickly the camera's speed follows the stick
  TAKEOVER = 7,     -- 1/s: how quickly the view eases from the game's camera into the stick's limits
  GROUND = 0.45,    -- zoomed all the way out: this much of the band of ground the game shows
                    -- below its own views (round 2's 0 was too strict, round 1's 1 too much)
  x = 0, y = 0, z = 0,  -- the right stick and the zoom buttons
  vx = 0, vz = 0,       -- the camera's own speeds (eased toward the stick's)
  moving = false, touch = false,
  y_sling_at = -1000,   -- when Y last sent the camera to the slingshot (the stick forgets it)
}
local stick_camera, shot_camera, cam_tween, cam_tween_step
do
local function curve(v, p)
  if v == 0 then return 0 end
  local a = mabs(v) ^ p
  return v < 0 and -a or a
end

-- the level's two cameras (objects.birdCameraData / castleCameraData for the
-- device model)
local function cams()
  local o = objects
  local dm = deviceModel
  if type(o) ~= 'table' or dm == nil then return nil end
  local b = type(o.birdCameraData) == 'table' and o.birdCameraData[dm]
  local c = type(o.castleCameraData) == 'table' and o.castleCameraData[dm]
  if type(b) == 'table' and type(c) == 'table' and num(b.px) and num(c.px) and num(b.sx) and num(c.sx) then
    return b, c
  end
  return nil
end

local shot -- the last shot: {bird, at, steered, lx, ly, still, done}

-- How far the view goes, for slider s: its bottom on the line the game's
-- own views have at their own zoom (the slingshot's, the castle's, between
-- them by s) -- zoomed out, lower by up to CAM.GROUND of the band of ground
-- under that line (to bottomLimit) -- and the furthest zoom out that keeps
-- its top inside the level (objects.topLimit: past it the game's
-- repositionScreen pushes the view down -- at minWorldScale the view is the
-- level's whole height, from topLimit to bottomLimit, all of that band).
-- Zoomed out the view shows more sky and more of the level's width, and a
-- little more ground; at the game's zoom it is the game's own view exactly.
-- (Round 1 held the bottom on bottomLimit: zoomed out, and after Y, the view
-- sat low over the whole band; round 2 showed none of it.)
-- Returns the line, the furthest zoom out, the extra ground there, and the
-- game's own zoom.
local function view_limits(s)
  local b, c = cams()
  if not b or not num(b.py) or not num(c.py) then return nil end
  local H = screen_h()
  local bl, cl = b.py + H * 0.5 / b.sx, c.py + H * 0.5 / c.sx
  local line = bl + (cl - bl) * s
  local gl = num(groundLimit)
  if gl and gl < line then line = gl end
  local zdef = b.sx + (c.sx - b.sx) * s
  local floor = type(objects) == 'table' and num(objects.bottomLimit)
  local extra = (floor and floor > line) and (floor - line) * CAM.GROUND or 0
  local zmin = num(minWorldScale) or 0
  local top = type(objects) == 'table' and num(objects.topLimit)
  if top and line + extra - top > 1 then zmin = mmax(zmin, H / (line + extra - top)) end
  if zmin > zdef then zmin = zdef end
  return line, zmin, extra, zdef
end

-- The view put at once where doItAllCamera would ease it to for slider s
-- (getTempBirdCamera / getTempCastleCamera: the cameras as the zoom has
-- them), its bottom on the line above (view_limits).
local function place_view(s, zoom)
  local ok, tb = pcall(getTempBirdCamera)
  local ok2, tc = pcall(getTempCastleCamera)
  local as = animationScreen
  if not (ok and ok2 and type(tb) == 'table' and type(tc) == 'table' and num(tb.px) and num(tc.px) and num(tb.sx) and
          num(tc.sx) and type(as) == 'table') then
    return
  end
  local zs = tb.sx + (tc.sx - tb.sx) * s
  local x, y = tb.px + (tc.px - tb.px) * s, nil
  local set_zoom = zoom and animateScale ~= false
  local line, zmin, extra, zdef = view_limits(s)
  if line and zs > 0 then
    if zs < zmin then
      -- (a pan to where the level is lower: no further out than fits)
      zs = zmin
      gset('currentZoomedScale', zs)
      set_zoom = animateScale ~= false
    end
    -- the extra ground comes in as the view zooms out (none at the game's zoom)
    local t = zdef > zmin and (zdef - zs) / (zdef - zmin) or 0
    if t < 0 then t = 0 elseif t > 1 then t = 1 end
    y = line + extra * t - screen_h() * 0.5 / zs
  end
  -- Taking the view over from the game's own camera (its overview at a
  -- level's start, a shot's follow -- zoomed out further, or lower, than the
  -- stick goes): the difference between the view on the screen and the one
  -- asked for here fades out over a fraction of a second, from the first
  -- update the controller places the view after a pause, instead of the view
  -- jumping into the stick's limits. (Round 3 jumped.)
  local sc = screen
  if frame_no - (CAM.pv_at or -100) > 2 then
    local cx, cy, cz = type(sc) == 'table' and num(sc.x), type(sc) == 'table' and num(sc.y), num(worldScale)
    CAM.off_x = cx and (cx - x) or 0
    CAM.off_y = (cy and y) and (cy - y) or 0
    CAM.off_z = (cz and cz > 0) and (cz - zs) or 0
  else
    local k = mexp(-CAM.TAKEOVER * frame_dt())
    CAM.off_x, CAM.off_y, CAM.off_z = CAM.off_x * k, CAM.off_y * k, CAM.off_z * k
    if mabs(CAM.off_x) < 0.5 then CAM.off_x = 0 end
    if mabs(CAM.off_y) < 0.5 then CAM.off_y = 0 end
    if mabs(CAM.off_z) < 0.0005 then CAM.off_z = 0 end
  end
  CAM.pv_at = frame_no
  as.x = x + CAM.off_x
  if y then as.y = y + CAM.off_y end
  if (set_zoom or CAM.off_z ~= 0) and animateScale ~= false then gset('animationWorldScale', zs + CAM.off_z) end
end

-- A camera move of the controller's (Y, L, the D-pad's views, back to the
-- slingshot to take a bird): the slider and the zoom from where they are to
-- the end's own, over a fixed time with an ease in and out -- the same move
-- every time, whatever the level's size (the game's returnToBirdCamera
-- sweeps at a speed of its own, quick in a small level, slow in a wide
-- one). At the end the game's own default zoom for that end (maxZoomLevel).
-- The stick, or a finger, ends it.
cam_tween = function(s1, dur, why)
  local b, c = cams()
  if not b then
    if s1 <= 0 then call(returnToBirdCamera) else call(panToCastleCamera) end
    return
  end
  local s0 = num(cameraAnimationSlider) or 0
  if s0 < 0 then s0 = 0 elseif s0 > 1 then s0 = 1 end
  local z1 = (s1 < 0.5 and b or c).sx
  local z0 = num(currentZoomedScale) or num(worldScale) or z1
  CAM.tween = {s0 = s0, s1 = s1, z0 = z0, z1 = z1, t = 0, dur = dur}
  gset('cameraTargetObject', nil)
  gset('sweepSpeed', 0)
  if type(doItAllCamera) == 'function' then gset('cameraFunction', doItAllCamera) end
  gset('showTapIcon', false)
  vnote(sfmt('camera: %s (slider %.2f to %.2f, zoom %.3f to %.3f, %.2f s)', why, s0, s1, z0, z1, dur))
end

cam_tween_step = function()
  local tw = CAM.tween
  if not tw then return end
  if CAM.touch or CAM.moving then
    CAM.tween = nil
    return
  end
  tw.t = tw.t + frame_dt()
  local u = tw.dur > 0 and tw.t / tw.dur or 1
  if u >= 1 then u = 1 end
  local k = u * u * (3 - 2 * u)
  local s = tw.s0 + (tw.s1 - tw.s0) * k
  gset('cameraAnimationSlider', s)
  gset('cameraAnimationSliderTarget', s)
  gset('sweepSpeed', 0)
  gset('cameraTargetObject', nil)
  gset('currentZoomedScale', tw.z0 + (tw.z1 - tw.z0) * k)
  gset('maxZoomLevel', u >= 1)
  gset('oldZoomLevel', zoomLevel)
  place_view(s, u >= 1 and 'snap' or 'zoom')
  if u >= 1 then CAM.tween = nil end
end

stick_camera = function()
  if CAM.touch then
    -- a finger works it
    CAM.vx, CAM.vz, CAM.moving = 0, 0, false
    return
  end
  local dt = frame_dt()
  -- one axis at a time unless pushed well between them (a pan does not
  -- also zoom, nor a zoom pan)
  local sx, sy = CAM.x, CAM.y
  if mabs(sy) < mabs(sx) * 0.45 then sy = 0 elseif mabs(sx) < mabs(sy) * 0.45 then sx = 0 end
  local want_vx, want_vz = curve(sx, 1.6) * CAM.PAN_SPEED, (CAM.z + curve(sy, 1.5)) * CAM.ZOOM_SPEED
  local k = 1 - mexp(-CAM.EASE * dt)
  CAM.vx = CAM.vx + (want_vx - CAM.vx) * k
  CAM.vz = CAM.vz + (want_vz - CAM.vz) * k
  if want_vx == 0 and mabs(CAM.vx) < 0.01 then CAM.vx = 0 end
  if want_vz == 0 and mabs(CAM.vz) < 0.01 then CAM.vz = 0 end
  if CAM.vx == 0 and CAM.vz == 0 then
    CAM.moving = false
    return
  end
  if cameraBoomBoxMode then return end -- (the Boombox's own view)
  local b, c = cams()
  local ws = num(worldScale)
  if not b or not ws or ws <= 0 then return end
  local W, H = screen_w(), screen_h()
  local s = num(cameraAnimationSlider) or 0
  -- the pan: the slider, as a finger's drag moves it
  if CAM.vx ~= 0 then
    local dist = c.px - b.px
    if mabs(dist) >= 1 then
      s = s + CAM.vx * W * dt / (dist * ws)
      if s < 0 then s = 0 elseif s > 1 then s = 1 end
    end
  end
  gset('cameraAnimationSlider', s)
  gset('cameraAnimationSliderTarget', s)
  gset('sweepSpeed', 0)
  if type(doItAllCamera) == 'function' then gset('cameraFunction', doItAllCamera) end
  gset('cameraTargetObject', nil)
  gset('allowResetToBirdCamera', false)
  gset('showTapIcon', false)
  -- the zoom: between the whole level and the camera's own
  local z = num(currentZoomedScale) or ws
  local z2 = z
  if CAM.vz ~= 0 and not g_zooming_disabled and not g_force_min_zoom then
    local cap = s < 0.5 and b.sx or c.sx
    local _, lo = view_limits(s)
    lo = lo or num(minWorldScale) or 0
    if lo > cap then lo = cap end
    z2 = mmin(z, mmax(b.sx, c.sx)) * (1 + CAM.vz * dt)
    if CAM.vz > 0 and z2 > cap then z2 = mmax(mmin(z, cap), cap) end
    if CAM.vz < 0 and z2 < lo then z2 = mmin(z, lo) end
    if z2 > cap then z2 = cap end
    gset('currentZoomedScale', z2)
    gset('maxZoomLevel', false)
    gset('oldZoomLevel', zoomLevel)
  end
  place_view(s, CAM.vz ~= 0 and 'zoom')
  CAM.y_sling_at = -1000
  CAM.tween = nil
  if shot then shot.steered = true end
  if not CAM.moving then
    CAM.moving = true
    vnote(sfmt('camera: the stick (slider %.2f, zoom %.3f in %s..%s)', s, z, tostring(minWorldScale),
               tostring(mmax(b.sx, c.sx))))
  end
end

-- After a shot the game follows the bird (cameraTargetObject), stops where
-- it first hits, and goes back to the slingshot once nothing has moved for
-- half a second (allowResetToBirdCamera; not after the last bird). Something
-- that keeps moving (a wheel, a swinging block) keeps the camera at the
-- target: 8 s after the launch, with the next bird waiting and the camera
-- not steered since, the camera goes back anyway.
local STILL = 0.012 -- physics units an update: under this the bird is lying still

-- the shot's bird is in the air (it moved in the last fifth of a second)
local function bird_flying(sh, fb)
  return sh and sh.bird == fb and not (sh.still and frame_no - sh.still >= 12)
end

local function at_slingshot()
  local s = num(cameraAnimationSlider)
  return s ~= nil and s <= 0.03 and cameraTargetObject == nil
end

-- the game's default zoom for where the camera is (a double tap's)
local function reset_zoom()
  local b, c = cams()
  if not b then return end
  local s = num(cameraAnimationSliderTarget) or num(cameraAnimationSlider) or 0
  gset('currentZoomedScale', (s < 0.5 and b or c).sx)
  gset('maxZoomLevel', true)
end

-- Y: the game's own view at the slingshot, at the game's own zoom -- the
-- same move every time, wherever the view is and whatever is flying
-- (cam_tween). (The first build had Forever's two-step Y; round 1 followed
-- a bird in the air first, and ended a little below the game's view: the
-- player found both inconsistent.)
local function default_camera()
  CAM.vx, CAM.vz, CAM.moving = 0, 0, false
  if shot then shot.done = true end
  cam_tween(0, 0.45, 'Y -- the slingshot')
end

shot_camera = function(cmd, aiming)
  local fb = flyingBird
  if type(fb) == 'table' and (not shot or shot.bird ~= fb) then shot = {bird = fb, at = frame_no} end
  local sh = shot
  -- the bird lying still or moving
  if sh and type(fb) == 'table' and sh.bird == fb and num(fb.x) and num(fb.y) then
    if sh.lx and (fb.x - sh.lx) ^ 2 + (fb.y - sh.ly) ^ 2 > STILL * STILL then
      sh.still = nil
    elseif sh.lx and not sh.still then
      sh.still = frame_no
    end
    sh.lx, sh.ly = fb.x, fb.y
  end
  if cmd == CMD.CAMERA_DEFAULT then
    default_camera()
    return
  end
  if not sh or sh.done then return end
  if CAM.moving or CAM.touch or cmd == CMD.SLING or cmd == CMD.CASTLE then sh.steered = true end
  if aiming == 1 then sh.done = true return end
  if sh.steered then return end
  if at_slingshot() and frame_no - sh.at > 60 then
    sh.done = true -- (the game brought it back)
    return
  end
  if frame_no - sh.at < 480 or birdReady ~= true or (type(fb) == 'table' and bird_flying(sh, fb)) then return end
  sh.done = true
  call(returnToBirdCamera)
  vnote('camera: back to the slingshot 8 s after the shot (something still moving)')
end
end

-- ------------------------------------------------------ the offline parts
-- Rovio's store, its time server and its ads are gone, and the fan edition's
-- own time server may be too. Here the game is answered as it would be
-- online:
--   The shop (with [game] free_shop): CloudPayment (iap_new.lua, over the
-- native store) is ready, every product the game knows is FREE, and a
-- purchase is answered on the next update the way the store's answer
-- arrives: NativeCloudPayment.onProductPurchased(id) -- the game's own path,
-- which runs the product's grant (the Mighty Eagle, the Ragnahog calendar,
-- Ham Dunk...) and announces EID_IAP_COMPLETED to the shop; coin packs carry
-- their coins as the cloud catalogue would (getAttachedItems). Almost
-- everything else in Seasons is bought with bird coins
-- (IngameCurrencyState:purchaseWithIngameCurrency): it is charged nothing.
-- The game's ad removal is applied once (its banners and video offers need
-- the network).
--   The date: native.TimeStamp is the server's clock. Offline it is never
-- available, so the calendars (Ragnahog's doors), the Pig Days' dates and the
-- Pig Challenge's schedule never move. Without the server it answers from the
-- console's clock (whole days are exact; the numbers are 4-byte floats), and
-- the game is told the date came (dateUpdated()): its own checkCalendarLogic
-- then opens what the date opens, as it did online.
local OFF = {} -- (the offline parts' state)
local OX = {} -- the offline parts' functions
do
local pending_buys = {}

local function notify(name, extra)
  local em, ev = eventManager, events
  if type(em) ~= 'table' or type(ev) ~= 'table' or ev[name] == nil then return end
  local e = {id = ev[name]}
  if extra then
    for k, v in pairs(extra) do e[k] = v end
  end
  call(em.notify, em, e)
end

local function iap_item(id)
  local t = g_iap_item_info
  local it = type(t) == 'table' and t[id] or nil
  if type(it) ~= 'table' then it = call(getProductWithIapId, id) end
  if type(it) == 'table' then return it end
  return nil
end

OX.free_shop = function()
  local CP = CloudPayment
  local N = rawget(real_G, 'NativeCloudPayment')
  if type(CP) == 'table' and not rawget(CP, '__abse_free') then
    rawset(CP, '__abse_free', true)
    CP.isInitialized = function() return true end
    CP.isPurchaseInProgress = function() return false end
    CP.hasAutomaticRestore = function() return false end
    CP.isProductAvailableForPurchase = function() return true end
    CP.getPrice = function() return 'FREE' end
    CP.getAttachedItems = function(id)
      local it = iap_item(id)
      if type(id) == 'string' and sfind(id, '^coinpack') and it and num(it.amount) then
        return {{id = 'coins', count = it.amount}}
      end
      return {}
    end
    CP.buyProduct = function(id) pending_buys[#pending_buys + 1] = id end
    CP.restorePurchases = function()
      if type(N) == 'table' and type(N.onRestoreComplete) == 'function' then
        pcall(N.onRestoreComplete, true)
      else
        notify('EID_IAP_ITEMS_RESTORED')
        notify('EID_HIDE_LOADING_PAGE')
      end
    end
    if type(N) == 'table' then N.getAvailableProducts = function() return {} end end
    local IS = IngameCurrencyState
    if type(IS) == 'table' and type(IS.purchaseWithIngameCurrency) == 'function' and
       not rawget(IS, '__abse_free') then
      rawset(IS, '__abse_free', true)
      local orig = IS.purchaseWithIngameCurrency
      IS.purchaseWithIngameCurrency = function(self, key, suffix)
        return orig(self, key, suffix, 0) -- (0 passes the balance check and costs nothing)
      end
    end
    local sw = settingsWrapper
    if type(removeAds) == 'function' and not (type(sw) == 'table' and call(sw.isAdsRemoved, sw)) then
      call(removeAds)
    end
    note('shop: offline store answered here -- everything FREE, coins not charged')
  end
  if #pending_buys > 0 and type(N) == 'table' then
    local list = pending_buys
    pending_buys = {}
    for _, id in ipairs(list) do
      local ok, err = pcall(N.onProductPurchased, id)
      note(sfmt('shop: %s given%s', lname(id), ok and '' or (' -- error ' .. lname(err))))
    end
  end
end

-- Power-ups free to buy (with [game] free_shop): their coin prices in the
-- game's price table (g_iap_item_info: purchaseType powerup, powerup_upgrade
-- -- the upgrade's price is its price x the XP to go -- and extrabirds) made 0,
-- so the shop and the in-level Buy popups show and charge nothing. The counts
-- stay the game's (bought, used up). Looked at again every 10 s (the cloud's
-- configuration may make the table anew).
OX.free_powerups = function()
  local T = g_iap_item_info
  if type(T) ~= 'table' or (OFF.pu_table == T and frame_no - OFF.pu_at < 600) then return end
  OFF.pu_table, OFF.pu_at = T, frame_no
  local n = 0
  for _, it in pairs(T) do
    local pt = type(it) == 'table' and it.purchaseType
    local p = pt and it.price
    if (pt == 'powerup' or pt == 'powerup_upgrade' or pt == 'extrabirds') and type(p) == 'table' and num(p.coins) and
       p.coins ~= 0 then
      p.coins = 0
      n = n + 1
    end
  end
  if n > 0 then note(sfmt('power-ups: %d coin prices made 0', n)) end
end

-- The game's nags (with [game] free_shop): the power-bird offer on the pause
-- page ("Don't give up!", PausePage.showPage puts a PowerbirdReminderPopup in
-- its customAdFrame with two birds or fewer left: its buttons hid the pause
-- page's from the focus), the power-up reminder at a level's start
-- (PowerupReminder.shouldShowPopup) and at a failed level's end (gamelogic
-- shows it while powerupReminderShown is nil: kept false, the level ends as
-- it would after it), the Sling Scope offers (at a level's start, and on
-- closing the coin shop: an empty, hidden frame instead) and the rating
-- prompt (Apprater.check). Patched again if the game loads them anew.
OX.no_nags = function()
  local U = ui
  local fns = OFF.nag_fns or {}
  OFF.nag_fns = fns
  local function set(t, key, what, fn)
    if type(t) ~= 'table' then return end
    local mine = fns[what]
    if mine and rawget(t, key) == mine then return end
    if type(t[key]) ~= 'function' then return end
    mine = fn(t[key])
    fns[what] = mine
    rawset(t, key, mine)
    note('offers: ' .. what .. ' off')
  end
  local function never() return function() return false end end
  -- (a class loaded with loadLuaFileToObject(..., ui) is in ui, else a global)
  local function class(n)
    local c = type(U) == 'table' and rawget(U, n)
    if type(c) ~= 'table' then c = (GAME and rawget(GAME, n)) or rawget(real_G, n) end
    return type(c) == 'table' and c or nil
  end
  set(class('PowerupReminder'), 'shouldShowPopup', 'the power-up reminder', never)
  local SS = class('SlingScopeOfferPopup')
  set(SS, 'shouldShowPopup', 'the Sling Scope offer', never)
  set(SS, 'new', 'the coin shop Sling Scope offer', function()
    return function()
      local f = U.Frame:new({name = 'abse_no_offer'})
      f.visible = false
      return f
    end
  end)
  set(class('Apprater'), 'check', 'the rating prompt', never)
  -- the shop's coin prices at 0 (OX.free_powerups) read "FREE", as its
  -- real-money items do (CombinedShopGroupItem.layoutPrice: the coin and the
  -- number, else the store's price centred alone)
  set(class('CombinedShopGroupItem'), 'layoutPrice', 'the shop: FREE for 0 coins', function(orig)
    return function(self, ...)
      local a, b = orig(self, ...)
      local btn = type(self) == 'table' and call(self.getChild, self, 'buyButton')
      local price = type(btn) == 'table' and call(btn.getChild, btn, 'price')
      local coin = type(btn) == 'table' and call(btn.getChild, btn, 'coin')
      if type(price) == 'table' and type(coin) == 'table' and coin.visible ~= false and
         (price.text == 0 or price.text == '0') then
        coin.visible = false
        price.text = 'FREE'
        price.x, price.y, price.hanchor = 0, 0, 'HCENTER'
        local F = fonts
        if type(F) == 'table' and type(F.getFont) == 'function' and type(price.setFont) == 'function' then
          pcall(price.setFont, price, F.getFont('fontButton'))
        end
      end
      return a, b
    end
  end)
  set(class('PausePage'), 'showPage', 'the pause page power-bird offer', function(orig)
    return function(self, ...)
      local a, b = orig(self, ...)
      local f = type(self) == 'table' and type(self.getChild) == 'function' and self:getChild('customAdFrame')
      if type(f) == 'table' and type(f.removeAllChildren) == 'function' then pcall(f.removeAllChildren, f) end
      return a, b
    end
  end)
end

-- days since 1970-01-01 of a date (exact small integers: the Lua numbers are
-- 4-byte floats, and os.time's seconds since 1970 are not exact)
local function days_of(y, m, d)
  y = m <= 2 and y - 1 or y
  local era = math.floor(y / 400)
  local yoe = y - era * 400
  local mp = (m + 9) % 12
  local doy = math.floor((153 * mp + 2) / 5) + d - 1
  local doe = yoe * 365 + math.floor(yoe / 4) - math.floor(yoe / 100) + doy
  return era * 146097 + doe - 719468
end

local function today()
  if type(os_date) ~= 'function' then return nil end
  local ok, t = pcall(os_date, '*t')
  if ok and type(t) == 'table' and num(t.year) and t.year >= 2017 then return t end
  return nil
end

OX.clock_fix = function()
  local nt = native
  local T = type(nt) == 'table' and nt.TimeStamp
  if OFF.clock_done or type(T) ~= 'table' or rawget(T, '__abse') or not today() then return end
  rawset(T, '__abse', true)
  local server = T.isTimeStampAvailable
  local function online()
    local ok, r = pcall(server)
    return ok and r == true
  end
  local function wrap(name, f)
    local o = T[name]
    T[name] = function(...)
      if type(o) == 'function' and online() then return o(...) end
      return f(...)
    end
  end
  local function secs_today(t) return t.hour * 3600 + t.min * 60 + t.sec end
  local function cmp(y, m, d) -- today against y-m-d: -1, 0, 1
    local t = today()
    local a, b = days_of(t.year, t.month, t.day), days_of(y, m, d)
    return a < b and -1 or a > b and 1 or 0
  end
  local function date_after(t, s)
    local n = days_of(t.year, t.month, t.day) + math.floor((secs_today(t) + s) / 86400)
    -- back from days to a date (civil_from_days)
    local z = n + 719468
    local era = math.floor(z / 146097)
    local doe = z - era * 146097
    local yoe = math.floor((doe - math.floor(doe / 1460) + math.floor(doe / 36524) - math.floor(doe / 146096)) / 365)
    local y = yoe + era * 400
    local doy = doe - (365 * yoe + math.floor(yoe / 4) - math.floor(yoe / 100))
    local mp = math.floor((5 * doy + 2) / 153)
    local d = doy - math.floor((153 * mp + 2) / 5) + 1
    local m = mp < 10 and mp + 3 or mp - 9
    if m <= 2 then y = y + 1 end
    return sfmt('%d_%d_%d', y, m, d)
  end
  wrap('isTimeStampAvailable', function() return true end)
  wrap('getCurrentYear', function() return today().year end)
  wrap('getCurrentMonth', function() return today().month end)
  wrap('getCurrentDay', function() return today().day end)
  wrap('getCurrentSecondsToNext', function() return 86400 - secs_today(today()) end)
  wrap('getSecondsToDate', function(y, m, d)
    local t = today()
    return (days_of(y, m, d) - days_of(t.year, t.month, t.day)) * 86400 - secs_today(t)
  end)
  wrap('checkIfDatePassed', function(y, m, d) return cmp(y, m, d) >= 0 and 1 or 0 end)
  wrap('checkIfDateCurrent', function(y, m, d) return cmp(y, m, d) == 0 and 1 or 0 end)
  wrap('getDateAfterSeconds', function(s) return date_after(today(), num(s) or 0) end)
  wrap('getDateAfterSecondsFromDate', function(d, m, y, s)
    return date_after({year = y, month = m, day = d, hour = 0, min = 0, sec = 0}, num(s) or 0)
  end)
  wrap('getCurrentDate', function()
    local t = today()
    return sfmt('%d-%02d-%02d', t.year, t.month, t.day)
  end)
  wrap('getEpoch', function() return type(os_time) == 'function' and os_time() or 0 end)
  local t = today()
  if not online() then
    call(dateUpdated)
    note(sfmt('date: %d-%02d-%02d from the console\'s clock (no time server)', t.year, t.month, t.day))
  end
  OFF.clock_done = true
end

-- drawRubberband (the slingshot's band: one sprite, SLINGSHOT_PIXEL,
-- stretched between two points) looks its sprite's sheet up and uses the
-- answer unchecked (lib+0x8f250 -> 0x3825d8: a NULL read at 0x18 -- the
-- crash the player hit leaving the quest log). The sheet is in the level's
-- load group ('ingame'), loaded as a level starts and released as it is left;
-- a level's drawing that runs with no level loaded (a scene change from the
-- quest log made in a level) drew the band without it. The band is not drawn
-- then (dynamic.isLoadgroupLoaded, as the game's own FlashAnimation checks);
-- the first time, the log says how it was reached.
OX.band_guard = function()
  for _, t in ipairs({GAME, real_G}) do
    local orig = t and rawget(t, 'drawRubberband')
    if type(orig) == 'function' and not rawget(t, '__abse_band') then
      rawset(t, '__abse_band', true)
      rawset(t, 'drawRubberband', function(...)
        local d = dynamic
        if type(d) == 'table' and type(d.isLoadgroupLoaded) == 'function' and not d.isLoadgroupLoaded('ingame') then
          if not OFF.band_said then
            OFF.band_said = true
            local r = root_page()
            note(sfmt('the slingshot band skipped: no level loaded (root %s, level mode %s, transition %s) %s',
                      lname(r and r.name), tostring(currentGameMode == updateGame),
                      tostring(type(levelTransition) == 'table' and levelTransition.state),
                      lname(debug and debug.traceback and debug.traceback() or '')))
          end
          return
        end
        return orig(...)
      end)
    end
  end
end

-- Quests' "watch a video" (with [game] free_shop): no ads here. The quest
-- logs (QuestLogFrame, QuestLog) take WATCH_VIDEO_AND_GIVE_HINT only while
-- questVideoReady (kept true), then ask RovioAds.show('RewardVideo.QuestVideo')
-- and give the hint on EID_QUEST_VIDEO_SUCCESS: that placement plays nothing
-- and the success comes on the next update (OX.video_done).
OX.free_videos = function()
  if questVideoReady ~= true then gset('questVideoReady', true) end
  local RA = rawget(real_G, 'RovioAds')
  if type(RA) ~= 'table' then return end
  local cur = rawget(RA, 'show')
  if type(cur) ~= 'function' or cur == OFF.ads_show then return end
  OFF.ads_show = function(place, ...)
    if place == 'RewardVideo.QuestVideo' then
      OFF.video_due = true
      return true
    end
    return cur(place, ...)
  end
  rawset(RA, 'show', OFF.ads_show)
  note('quests: the hint videos are watched at once (no ad)')
end
OX.video_done = function()
  if not OFF.video_due then return end
  OFF.video_due = nil
  local em, ev = eventManager, events
  if type(em) == 'table' and type(ev) == 'table' and ev.EID_QUEST_VIDEO_SUCCESS then
    em:notify({id = ev.EID_QUEST_VIDEO_SUCCESS})
  end
end

-- The episode strip's far cards not updated (LS.mark_far, SC.far): the
-- game's EpisodeButton.update returns at once for them; near or on the
-- screen they update as ever (they are only drawn there: ScrollFrame culls).
OX.cull_cards = function()
  local c = type(ui) == 'table' and rawget(ui, 'EpisodeButton')
  if type(c) ~= 'table' then c = (GAME and rawget(GAME, 'EpisodeButton')) or rawget(real_G, 'EpisodeButton') end
  if type(c) ~= 'table' then return end
  local cur = rawget(c, 'update')
  if type(cur) ~= 'function' or cur == OFF.cull_fn then return end
  local far = SC.far
  OFF.cull_fn = function(self, ...)
    if far[self] then return end
    return cur(self, ...)
  end
  rawset(c, 'update', OFF.cull_fn)
  note('the episode strip: its cards far off the screen are not updated')
end

-- Every Bird Wear hat collected ([game] all_bird_wear): the journals' own
-- switch for it (BirdJournal and HatJournalFrame's unlockAllStamps, a key
-- toggles it on a developer's build), so every hat shows and can be put on;
-- the save keeps only what was earned (off again, the collection is as it
-- was; a hat put on stays on).
OX.all_hats = function()
  for _, n in ipairs({'BirdJournal', 'HatJournalFrame'}) do
    local c = type(ui) == 'table' and rawget(ui, n)
    if type(c) ~= 'table' then c = (GAME and rawget(GAME, n)) or rawget(real_G, n) end
    if type(c) == 'table' and rawget(c, 'unlockAllStamps') ~= true then
      rawset(c, 'unlockAllStamps', true)
      note('bird wear: every hat in the journal (' .. n .. ')')
    end
  end
end

-- The guest log-in, by itself (the Log In button is gone: this edition's
-- Spirit Account service is down): the game logs a returning guest in again
-- at start-up (natively: lastLoginStatus 'guest' -> loginWithCustomId(true));
-- a player never logged in is logged in here, once, the same silent way, a
-- few seconds into the main menu. The name the guest gets is the Switch
-- user's (abse_guest.c). A failure (no network) says nothing, as the game's
-- own silent log-in does.
OX.auto_login = function()
  if OFF.login_done then return end
  local sw = settingsWrapper
  local st = type(sw) == 'table' and call(sw.getLoginStatus, sw)
  if type(st) ~= 'string' then return end
  local last = type(settings) == 'table' and settings.lastLoginStatus or nil
  if st ~= 'loggedOut' or last == 'guest' or last == 'facebook' then
    OFF.login_done = true -- (logged in, or the game's own log-in on its way)
    return
  end
  local f = GAME and rawget(GAME, 'loginWithCustomId')
  if type(f) ~= 'function' then return end
  OFF.login_done = true
  local ok, err = pcall(f, true)
  note('guest log-in by itself, as the Switch user' .. (ok and '' or (' -- error ' .. lname(err))))
end

-- The episode page's extra cards (episode_selection_extra.lua's
-- g_extra_pages: the Angry Birds 2 advert, a link to a store page): emptied
-- before the strip is made (EpisodeScrollFrame makes its cards on each
-- entry, and counts these in its indexes then).
OX.extras_off = function()
  local ep = g_extra_pages
  if type(ep) ~= 'table' then return end
  -- (not while the strip is up: it counts them in its indexes)
  local r = root_page()
  if r and child(r, 'combinedMenuFrame') then return end
  local n = 0
  for _, k in ipairs({'pre', 'post'}) do
    local t = ep[k]
    if type(t) == 'table' then
      for i = #t, 1, -1 do
        t[i] = nil
        n = n + 1
      end
    end
  end
  if n > 0 then note(sfmt('the episode page\'s advert cards are off (%d)', n)) end
end

-- The main menu's buttons that lead nowhere on a console, hidden (not
-- removed: the menu updates them): Toons TV (Rovio's video site), Log In (this
-- edition's Spirit Account service, down; the guest log-in is made by itself,
-- OX.auto_login), and the side panel of links (externalButton and its
-- externalSlider: YouTube, Twitter... web pages).
OX.DEAD = {'channelButton', 'facebookButton', 'externalButton', 'externalSlider'}
OX.dead_buttons = function(root)
  for _, n in ipairs(OX.DEAD) do
    local b = child(root, n)
    if type(b) == 'table' and b.visible ~= false then b.visible = false end
  end
end
end

-- ------------------------------------------------------ the hint finger
-- gamelogic's drawExtraTutorial draws a big finger (TUTORIAL_FINGER_BIG) over
-- the level while a flying bird's power is unused, for birds whose tutorial
-- still says showHelp -- a phone's hint to tap. With A as the power it only
-- covers the level: drawn no more. (The tutorial screens that introduce a
-- bird stay.)
local hint_off
local function hint_finger_off()
  if hint_off or not GAME then return end
  for _, t in ipairs({GAME, real_G}) do
    if type(rawget(t, 'drawExtraTutorial')) == 'function' then
      rawset(t, 'drawExtraTutorial', function() end)
      hint_off = true
    end
  end
  if hint_off then note('the hint finger over a flying bird is off') end
end

-- ------------------------------------------------------ the focused button, as drawn
-- A picture button held down by a finger is drawn smaller (its scaleX is
-- originalScaleX x 0.9 -- 0.95 an episode's -- about its pivot, the frame's
-- x, y): the port's ring around it follows. id:scale:pu:pv, thousandths; pu,
-- pv = the pivot in the button's box (at rest).
local function focus_state(id)
  local f = id and id > 0 and frame_of[id] or nil
  if type(f) ~= 'table' then return '-' end
  local scale = 1
  local ox, sx = num(f.originalScaleX), num(f.scaleX)
  if ox and sx and ox ~= 0 then
    local v = sx / ox
    if v > 0.5 and v < 1.5 then scale = v end
  end
  local x0, y0, w, h = box(f)
  local pu, pv = 0.5, 0.5
  if x0 and w > 0 and h > 0 then
    pu = ((num(f.x) or 0) - x0) / w
    pv = ((num(f.y) or 0) - y0) / h
  end
  return sfmt('%d:%d:%d:%d', id, scale * 1000 + 0.5, pu * 1000 + 0.5, pv * 1000 + 0.5)
end

-- ---------------------------------------------- the main menu's sliders
-- Left of the Play button's row the gear (optionsButton, TOGGLE_OPTIONS)
-- slides out the options (optionsSlider), right the links button
-- (externalButton, TOGGLE_EXTERNAL) slides out externalSlider. Each is a
-- MainMenuSlider with state OPEN / OPENING / CLOSING / CLOSED. B closes the
-- open one the way the game does: a touch on its button (which toggles the
-- slider and turns the button's indicator back). With both out, the one
-- opened last is the one B closes.
local class_name
do
local slider_opened = setmetatable({}, {__mode = 'k'})
open_slider = function()
  local root = root_page()
  if not root then return nil end
  local best, bt
  for _, k in ipairs({{'optionsSlider', 'optionsButton'}, {'externalSlider', 'externalButton'}}) do
    local sl = child(root, k[1])
    if type(sl) == 'table' then
      if sl.state == 'OPEN' or sl.state == 'OPENING' then
        if not slider_opened[sl] then slider_opened[sl] = frame_no end
        local b = child(root, k[2])
        if type(b) == 'table' and (not bt or slider_opened[sl] > bt) then
          best, bt = {b, k[1]}, slider_opened[sl]
        end
      else
        slider_opened[sl] = nil
      end
    end
  end
  if best then return root, best[1], best[2] end
  return nil
end

-- the page is the main menu (SeasonsMainMenu, made from MainMenu: Android's
-- back there quits the game)
is_main_menu = function()
  local root = root_page()
  if not root then return false end
  if root.name == 'mainMenu' then return true end
  local MM = MainMenu
  if type(MM) ~= 'table' then return false end
  local m = getmetatable(root)
  for _ = 1, 4 do
    if m == nil then return false end
    if m == MM then return true end
    m = getmetatable(m)
  end
  return false
end

-- ------------------------------------------------------- class names
-- (for the log: the class of a frame, by the game's globals)
do
local class_names
class_name = function(f)
  if not class_names then
    class_names = setmetatable({}, {__mode = 'k'})
    local function scan(t, prefix, depth)
      for k, v in pairs(t) do
        if type(k) == 'string' and type(v) == 'table' and class_names[v] == nil then
          if type(rawget(v, 'new')) == 'function' or type(rawget(v, 'init')) == 'function' then
            class_names[v] = prefix .. k
          end
          if depth < 1 and (k == 'ui' or k == 'menu' or k == 'menus' or k == 'shop') then scan(v, k .. '.', depth + 1) end
        end
      end
    end
    if GAME then pcall(scan, GAME, '', 0) end
    pcall(scan, real_G, '', 0)
  end
  local m = getmetatable(f)
  for _ = 1, 6 do
    if m == nil then return '?' end
    local n = class_names[m]
    if n then return n end
    m = getmetatable(m)
  end
  return '?'
end
end
end

-- ------------------------------------------------------------- the log
-- What the screen is, once per screen: its page and overlay, its scrolling
-- page, its items (id=name;x.y, +locked, +off the screen). And each turn of
-- a page, with what turned it.
local say_screen, say_clip, say_pages, seek_game
local touch_until = -100
do
local said_sig
local pg_last, pg_tgt

say_screen = function(sig)
  if sig == said_sig then return end
  said_sig = sig
  local root = root_page()
  local head = sfmt('screen %s: %s', sig, lname(root and class_name(root) or '-'))
  if pager then
    head = head .. sfmt(' pager %s page %s of %s', lname(class_name(pager)), tostring(num(pager.current_anchor)),
                        tostring(type(pager.anchors) == 'table' and #pager.anchors or '-'))
  end
  head = head .. sfmt(' -- %d items:', #desc)
  local line = head
  for i = 1, #desc do
    if #line + #desc[i] > 500 then
      note(line)
      line = '  ...'
    end
    line = line .. ' ' .. desc[i]
  end
  note(line)
end

-- a second into a scrolling screen: its pager's clip, and the items on the
-- screen that count as off it (for the log)
local clip_said
say_clip = function(sig)
  if clip_said == sig then return end
  clip_said = sig
  local cl, outs = nil, {}
  for id, e in pairs(seen) do
    if e.clip and not cl then cl = e.clip end
    if e.vis == 0 and e.x >= 0 and e.x <= screen_w() and e.y >= 0 and e.y <= screen_h() then
      outs[#outs + 1] = sfmt('%d(%.0f.%.0f %.0fx%.0f)', id, e.x, e.y, e.w or 0, e.h or 0)
    end
  end
  if cl then
    note(sfmt('clip %.0f.%.0f-%.0f.%.0f; on the screen but off its page: %s', cl[1], cl[2], cl[3], cl[4],
              #outs > 0 and concat(outs, ' ') or 'none'))
  end
end

say_pages = function()
  local p = pager
  if type(p) ~= 'table' then
    pg_last = nil
    return
  end
  local t = num(p.target_anchor) or num(p.current_anchor)
  if p ~= pg_last then
    pg_last, pg_tgt = p, t
    return
  end
  if t ~= pg_tgt then
    local by = turn_why
    if not by then by = (p.dragging == true or frame_no <= touch_until) and 'a finger' or 'the game' end
    note(sfmt('page %s to %s, by %s', tostring(pg_tgt), tostring(t), by))
    pg_tgt = t
    turn_why = nil
  end
end

-- the game's environment, found (again every 5 s: a new state after a reload)
seek_game = function()
  if GAME and frame_no % 300 ~= 0 then return end
  local g, lvl = find_game()
  if g and g ~= GAME then
    GAME = g
    note(sfmt('game environment found (call level %d)', lvl))
  elseif not g and not GAME and (frame_no < 4 or frame_no % 600 == 0) then
    -- what the stack holds, for the log
    local seen_ = {}
    for l = 1, 16 do
      local ok, e = pcall(getfenv, l)
      if not ok and sfind(tostring(e), 'invalid level', 1, true) then break end
      seen_[#seen_ + 1] = sfmt('%d=%s%s', l, not ok and 'tail' or e == real_G and 'G' or ssub(tostring(e), 8),
                               ok and type(e) == 'table' and type(rawget(e, 'screenWidth')) == 'number' and '+sw' or '')
    end
    note('no game environment yet; stack envs ' .. concat(seen_, ';'))
  end
end
end

-- ------------------------------------------------- the level's own menu
-- '-' opens the HUD's power-ups (the slider, ui.PowerupSlider) and lets the
-- focus move between them, the Mighty Eagle and the power birds (Teleport,
-- Shockwave, Bombs Away) as in any menu; A uses one, as a finger's tap does.
-- It closes with '-' or B, and by itself once something was used: a power-up
-- started (the power-up manager's transition, its count of used ones), the
-- Mighty Eagle's bait or a power bird put on the slingshot.
hud_menu = {on = false}

local hud_menu_close, hud_menu_open, hud_menu_watch
do
local function powerups_used()
  local pm = powerupManager
  local u = type(pm) == 'table' and pm.m_powerupsUsed
  local n = 0
  if type(u) == 'table' then
    for _ in pairs(u) do n = n + 1 end
  end
  return n
end

local function slider_of(H)
  local s = child(H, 'powerup_button')
  if type(s) == 'table' and type(s.toggle) == 'function' then return s end
  return nil
end

hud_menu_close = function(H, why)
  if not hud_menu.on then return end
  hud_menu.on = false
  local s = H and slider_of(H)
  if s and hud_menu.opened and (s.state == 'OPEN' or s.state == 'OPENING') then call(s.toggle, s) end
  vnote('the level\'s menu closes (' .. why .. ')')
end

hud_menu_open = function(H)
  local s = slider_of(H)
  hud_menu.on = true
  hud_menu.opened = false
  hud_menu.bird, hud_menu.bait, hud_menu.used = currentBirdName, g_mightyBaitHooked, powerups_used()
  hud_menu.at = frame_no
  if s and s.visible ~= false and s.enabled ~= false and (s.state == 'CLOSED' or s.state == 'CLOSING') then
    call(s.toggle, s)
    hud_menu.opened = true
  end
  vnote('the level\'s menu opens (power-ups, Mighty Eagle)')
end

hud_menu_watch = function(H)
  if not hud_menu.on then return end
  local pm = powerupManager
  if type(pm) == 'table' and call(pm.isTransitioning, pm) then return hud_menu_close(H, 'a power-up started') end
  if powerups_used() ~= hud_menu.used then return hud_menu_close(H, 'a power-up used') end
  if g_mightyBaitHooked ~= hud_menu.bait then return hud_menu_close(H, 'the Mighty Eagle') end
  if frame_no - hud_menu.at > 2 and currentBirdName ~= hud_menu.bird and currentBirdName ~= nil then
    return hud_menu_close(H, 'another bird on the slingshot')
  end
  if selectedBird ~= nil then return hud_menu_close(H, 'a bird taken') end
  local s = slider_of(H)
  if s and hud_menu.opened and frame_no - hud_menu.at > 30 and (s.state == 'CLOSED' or s.state == 'DISAPPEARED') then
    return hud_menu_close(H, 'the power-ups folded')
  end
end
end

-- ---------------------------------------------------------------- frame
-- A level: where the bird and the slingshot are, what can be done; the
-- camera, pause, restart and power-up requests. Returns the report's level
-- fields (S), or nil when no level is on.
local S = {}
local function level_frame(cmd, px, py, z)
  local H, pause_page = hud()
  if not H then
    hud_menu.on = false
    CAM.vx, CAM.vz, CAM.moving = 0, 0, false
    return nil
  end
  local sw, sh = screen_w(), screen_h()
  S.mode, S.ready, S.bx, S.by, S.lx, S.ly, S.pull, S.aiming, S.special = MODE_MENU, 0, -1, -1, -1, -1, 0, 0, 0
  S.tx, S.ty, S.fl = -1, -1, 0
  -- the level's button on its episode's page (the focus comes back to it)
  S.lkey = type(levelName) == 'string' and level_keys[levelName] or 0
  local pb = child(H, 'pauseButton')
  local paused = pause_page.visible == true
  if paused then hud_menu_close(H, 'paused') else pcall(hud_menu_watch, H) end
  if cmd == CMD.POWERUPS then
    if hud_menu.on then hud_menu_close(H, '-') else pcall(hud_menu_open, H) end
  end
  if paused then
    S.mode = MODE_PAUSED
    S.fl = FLAG.PAUSE_PAGE
  elseif hud_menu.on then
    S.mode = MODE_MENU
    S.fl = FLAG.HUD_MENU
  elseif g_tutorialActive ~= nil or popup_up() or (type(pb) == 'table' and pb.visible == false) or
         call(isGamePaused) then
    -- a tutorial, a popup over the level, another pause: its buttons
    S.mode = MODE_MENU
  elseif levelCompleted == true or call(isLevelEnding) or (num(levelCompleteTimer) or 0) > 0 or
         (function()
           -- every pig gone, birds left: the HUD shows its skip button
           -- (SKIP_TO_LEVEL_END): nothing more to shoot -- the ring goes to it
           local sk = child(H, 'skip_button')
           return type(sk) == 'table' and sk.visible == true and sk.active ~= false
         end)() then
    S.mode = MODE_ENDED
    -- (until the skip button shows, a moment after the last pig, no ring:
    -- the HUD's own buttons were all there was, and it went to the power-up
    -- one, bottom left, for that moment; round 7)
    local sk = child(H, 'skip_button')
    S.end_wait = not (type(sk) == 'table' and sk.visible == true and sk.active ~= false)
  else
    local world = type(objects) == 'table' and objects.world
    local bird = type(world) == 'table' and currentBirdName ~= nil and world[currentBirdName]
    local L = levelStartPosition
    if type(L) == 'table' and num(L.x) and num(L.y) then
      local x, y = p2s(L.x, L.y)
      local ex = p2s(L.x + (num(shootMaxLength) or 5.4), L.y)
      if x and ex then
        S.lx, S.ly = x / sw, y / sh
        S.pull = mabs(ex - x) / sw
      end
    end
    S.aiming = selectedBird ~= nil and 1 or 0
    if type(bird) == 'table' and num(bird.x) then
      local x, y = p2s(bird.x, bird.y)
      if x then S.bx, S.by = x / sw, y / sh end
    end
    local fb = flyingBird
    if type(fb) == 'table' then
      if birdSpecialtyAvailable == true and fb.specialtyTriggered ~= true then S.special = 1 end
      -- the Teleport bird goes where the finger lifts
      -- (startTeleportSpecialty / triggerTeleportSpecialty at the cursor): 2,
      -- and the flying bird's place for the port's cursor to start from
      local d = type(getObjectDefinition) == 'function' and call(getObjectDefinition, fb.name)
      if type(d) == 'table' and d.onTouchStart == 'startTeleportSpecialty' and fb.specialtyTriggered ~= true and
         fb.collided ~= true then
        S.special = 2
      end
    end
    local fbx, fby
    if S.special == 2 and num(fb.x) then
      local x, y = p2s(fb.x, fb.y)
      if x then fbx, fby = x / sw, y / sh end
    end
    if type(bird) == 'table' and S.bx >= 0 and S.special == 0 and birdReady == true and not g_disable_slingshot then
      S.mode, S.ready = MODE_AIM, 1
    elseif type(fb) == 'table' then
      S.mode = MODE_FLIGHT
    else
      S.mode = MODE_WAIT
    end
    if S.mode ~= MODE_FLIGHT and S.aiming == 1 then S.mode = MODE_AIM end
    if S.mode == MODE_FLIGHT and fbx then S.bx, S.by = fbx, fby end
    -- the right stick and the zoom buttons
    CAM.x, CAM.y, CAM.z = px or 0, py or 0, z or 0
    pcall(stick_camera)
    pcall(shot_camera, cmd, S.aiming)
    if cmd == CMD.SLING then
      cam_tween(0, 0.45, 'the slingshot')
    elseif cmd == CMD.CASTLE then
      cam_tween(1, 0.6, 'the target')
    end
    pcall(cam_tween_step)
  end
  if S.mode ~= MODE_AIM and S.mode ~= MODE_FLIGHT and S.mode ~= MODE_WAIT then
    CAM.vx, CAM.vz, CAM.moving = 0, 0, false
  end
  if cmd == CMD.PAUSE then
    if paused then
      call(H.returnToGame, H)
    elseif S.mode ~= MODE_ENDED then
      hud_menu_close(H, 'paused')
      call(cancelBirdDrag)
      call(goToMenu, true)
    end
  elseif cmd == CMD.RESTART then
    -- the restart button as a finger presses it (the pause page's, else the
    -- HUD's), else what that button does
    local x, y = tap_button(H, 'restart_level')
    if x then
      S.tx, S.ty = x, y
    elseif type(eventManager) == 'table' and type(events) == 'table' and events.EID_LEVEL_RESTART_CLICKED then
      call(handleKillerBirdsAchievement)
      gset('skipInput', true)
      gset('levelRestartedFrom', 'pause menu')
      call(eventManager.queueEvent, eventManager, {id = events.EID_LEVEL_RESTART_CLICKED})
    end
  end
  return S
end

-- The credits (Credits: the page drifts up by itself, scroll += 0.125
-- screens a second, plus extra_velocity, which eases back to nothing at 4
-- screens a second each second; it wraps round): the left stick's up / down
-- (or the D-pad's) scroll it -- slow at first, quicker the longer it is held
-- (about 0.6 to 3 screens a second over two seconds), harder pushed quicker;
-- let go, the page's own easing brings it to rest.
local menu_frame
do
local cred = {dir = 0, held = 0, v = 0}
local function credits_page()
  local root = root_page()
  if root and num(root.extra_velocity) and num(root.total_height) and num(root.scroll) then
    return root
  end
  return nil
end
local function credits_scroll(root, sy)
  local dt = frame_dt()
  local dir = sy > 0.15 and 1 or sy < -0.15 and -1 or 0
  if dir == 0 then
    cred.dir, cred.held, cred.v = 0, 0, 0
    return
  end
  if dir ~= cred.dir then cred.dir, cred.held, cred.v = dir, 0, 0 end
  cred.held = cred.held + dt
  local target = mmin(0.6 + cred.held * 1.25, 3.0) * mmin(1, mabs(sy) * 1.25)
  cred.v = cred.v + (target - cred.v) * (1 - mexp(-15 * dt))
  root.extra_velocity = dir * cred.v * screen_h()
end

-- The first time a scrolling screen shows in this run, its first focus when
-- it is the game's own pick (an episode's newest open level, the episode
-- the carousel shows) is brought to the page's middle -- as near as the ends
-- of the page allow -- once the focus is on it.
local shown_sigs, centre_sig = {}, nil
local centre_id   -- the item being centred
local centre_why  -- why it is not yet (for the log, if it never is)
local centre_still -- {id, x, y, n, at}: where the item lies on its page, since when
local function centre_on(id)
  local e = seen[id]
  if not e or type(e.p) ~= 'table' then
    centre_why = 'not in a scrolling page'
    return false
  end
  local p = e.p
  local an, sc = p.anchors, p.scroll
  if type(an) ~= 'table' or #an < 2 or type(sc) ~= 'table' or p.dragging == true then
    centre_why = sfmt('stops %s, dragging %s', tostring(type(an) == 'table' and #an), tostring(p.dragging))
    return false
  end
  local c = e.clip
  local mx = c and (c[1] + c[3]) * 0.5 or screen_w() * 0.5
  local my = c and (c[2] + c[4]) * 0.5 or screen_h() * 0.5
  local cx, cy = num(sc.x) or 0, num(sc.y) or 0
  -- Not until the item has kept its place on the page (where it lies with
  -- the scroll taken out) for a few updates, its stops all there.
  local px, py = e.x + cx, e.y + cy
  local cs = centre_still
  if not cs or cs.id ~= id or cs.n ~= #an or mabs(px - cs.x) > 2 or mabs(py - cs.y) > 2 then
    centre_why = sfmt('moving: %.0f.%.0f on its page (was %s), %d stops', px, py,
                      cs and sfmt('%.0f.%.0f', cs.x, cs.y) or '-', #an)
    centre_still = {id = id, x = px, y = py, n = #an, at = frame_no}
    return false
  end
  if frame_no - cs.at < 6 then return false end
  local best, bd
  for k = 1, #an do
    local a = an[k]
    if type(a) == 'table' then
      local ix = e.x + (cx - (num(a.x) or 0))
      local iy = e.y + (cy - (num(a.y) or 0))
      local d = mabs(ix - mx) + mabs(iy - my)
      if not bd or d < bd then best, bd = k, d end
    end
  end
  if not best then
    centre_why = 'no stop'
    return false
  end
  local at = num(p.target_anchor) or num(p.current_anchor)
  if best ~= at or turning(p) then
    if best ~= p.target_anchor then
      turn_why = sfmt('the first focus to the middle (id %d)', id)
      p.target_anchor = best
      p.velX = nil
    end
    if (num(p.velocity) or 0) < REVEAL_VELOCITY then p.velocity = REVEAL_VELOCITY end
    revealing = {p = p, k = best}
  end
  return true
end

local sig_since, sig_at
menu_frame = function(flags, focus, reveal_id, py)
  SC.focus_f = focus and focus > 0 and frame_of[focus] or nil
  -- (a button pressed, a finger: things open and move for a moment)
  if bit(flags, IN.INPUT) or (bit(flags, IN.TOUCH) and frame_no - LS.bt > 30) then LS.trigger() end
  local nb, list, sig = buttons()
  if sig ~= sig_since then
    sig_since, sig_at = sig, frame_no
    if pager and not shown_sigs[sig] then
      shown_sigs[sig] = true
      centre_sig, centre_id, centre_why, centre_still = sig, nil, 'no focus yet', nil
    end
  end
  -- (the item being centred stays so through updates where it is missing or
  -- not the pick for a moment; only the focus on another button ends it)
  -- the episode strip: the focused pack to the middle (the spring; a
  -- season's tab sends the focus to its pack first, LS.year_pick)
  local fe = focus and focus > 0 and seen[focus]
  if fe and is_carousel(fe.p) then
    if CAR.id ~= focus or (not CAR.moving and CAR.p ~= fe.p) then pcall(car_target, focus) end
    if centre_sig == sig then centre_sig = nil end
  end
  pcall(car_step)
  if centre_sig == sig and focus and focus > 0 and frame_no - sig_at < 180 then
    local e = seen[focus]
    if focus == centre_id or (e and e.prio == PICK) then
      centre_id = focus
      if e then
        local ok, done = pcall(centre_on, focus)
        if not ok then
          centre_why = 'error ' .. lname(done)
        elseif done then
          centre_sig = nil
          vnote(sfmt('the first focus (id %d) to the middle: stop %s', focus, tostring(pager and pager.target_anchor)))
        end
      else
        centre_why = sfmt('id %d not seen', focus)
      end
    elseif e then
      centre_sig = nil -- the focus came back somewhere else: leave the page be
      if centre_id then vnote(sfmt('centring: the focus went from id %d to id %d', centre_id, focus)) end
    end
  elseif centre_sig == sig and frame_no - sig_at >= 180 then
    centre_sig = nil -- (too long: turned to as any other)
    vnote(sfmt('centring: not done in 3 s (id %s: %s)', tostring(centre_id), tostring(centre_why)))
  end
  if verbose and pager and frame_no - sig_at == 60 then pcall(say_clip, sig) end
  local fl = 0
  -- (the turn to the first focus waits for its centring, which goes there
  -- itself)
  if reveal_id and reveal_id > 0 and not (centre_sig == sig and reveal_id == focus) then pcall(reveal, reveal_id) end
  if verbose then
    pcall(say_pages)
    pcall(say_screen, sig)
  end
  if revealing and (revealing.p ~= pager or not turning(pager)) then
    revealing = nil -- arrived, or turned elsewhere since (a finger, L / R)
  end
  if CAR.moving and CAR.p == pager then
    -- (the strip is centring the focus: a push onto a pack on the strip goes
    -- on at once, one onto a pack still off it waits for the strip -- a held
    -- push never runs the ring out past the packs)
    fl = fl + FLAG.TURNING
  elseif turning(pager) then
    fl = fl + FLAG.TURNING
    -- toward the focus (the port's pushes go on) or not (a finger, L / R:
    -- the focus waits for the page)
    local r = revealing
    if r and r.p == pager and (num(pager.target_anchor) == r.k or pager.target_anchor == nil) then
      fl = fl + FLAG.REVEALING
    end
  end
  if pager then fl = fl + FLAG.PAGED end
  local cr = credits_page()
  if cr then
    fl = fl + FLAG.CREDITS
    pcall(credits_scroll, cr, num(py) or 0)
  end
  if main_menu then
    fl = fl + FLAG.MAIN_MENU
    if side_btn then fl = fl + FLAG.SIDE_OPEN end
    local root = root_page()
    if root then pcall(OX.dead_buttons, root) end
  end
  if tap_anywhere then fl = fl + FLAG.TAP_ANYWHERE end
  local fst = '-'
  if bit(flags, IN.FSTATE) then
    local ok, v = pcall(focus_state, focus)
    if ok and v then fst = v end
  end
  return nb, list, sig, fl, fst
end
end

-- L/R, ZL/ZR on the episode page ask here for the season beside the focused
-- pack's (LS.year_pick: -1 left, -2 right); the answer names that season's
-- tab, which the port taps (as a finger does: the game highlights it and
-- scrolls the strip), and its pack -- found the way the game's tab finds it
-- (EpisodeSelectionFrame.onPointerEvent, TAB_CLICKED: the first of
-- allEpisodeKeys whose season is the tab's meta -- the season's most recent
-- pack) and named to the port by its id, with a number new each press
-- (pick seq:id): it puts the focus there, once. (Rounds 4-6 waited to see
-- the season change and marked the pack with a priority: a second press came
-- before the mark moved, and the focus went back to the last season's pack.)
LS.pick_seq, LS.pick_id, LS.pick_tab = 0, 0, 0
-- the season of the focused pack, else the season tab showing
function LS.season_now(focus)
  local f = focus and focus > 0 and frame_of[focus]
  if type(f) == 'table' and type(f.episode) == 'string' then
    local e = call(getAnyEpisode, f.episode)
    if type(e) == 'table' and e.season ~= nil then return e.season end
  end
  return type(active_tab) == 'table' and active_tab.meta or nil
end
-- step: -1 the season left of the focused pack's (L / ZL: newer), -2 the one
-- right of it (R / ZR: older) -- from the pack the focus is on, not the tab
-- the game shows (the stick moves the focus along the strip, the game's tab
-- stays: round 7's L from a 2013 pack went to the tab beside 2016's)
function LS.year_pick(step, focus)
  local cur = LS.season_now(focus)
  local tabs = {}
  for i = 1, nitems do
    local it = items[i]
    if it.f.returnValue == 'TAB_CLICKED' and it.f.meta ~= nil then tabs[#tabs + 1] = it end
  end
  table.sort(tabs, function(a, b) return a.x < b.x end)
  local at
  for i, it in ipairs(tabs) do
    if it.f.meta == cur then at = i end
  end
  if not at then return end
  local to = tabs[at + (step == -1 and -1 or 1)]
  if not to then return end -- (the first or last season already)
  local year = to.f.meta
  local keys = allEpisodeKeys
  if year == nil or type(keys) ~= 'table' then return end
  local key
  for _, k in ipairs(keys) do
    local e = call(getAnyEpisode, k)
    if type(e) == 'table' and e.season ~= nil and e.season == year then
      key = k
      break
    end
  end
  if not key then return end
  for i = 1, nitems do
    local it = items[i]
    if it.f.episode == key then
      LS.pick_seq, LS.pick_id, LS.pick_tab = LS.pick_seq + 1, it.id, to.id
      -- (the strip's spring to it at once: the game's own scroll goes there too)
      CAR.moving = false
      vnote(sfmt('season %s: its pack %s (id %d)', tostring(year), lname(key), it.id))
      return
    end
  end
end

local function take_reqs()
  local r = '-'
  if #reqs > 0 then
    r = concat(reqs, ','):gsub('[^%w_:,%.%-;=+]', '')
    if r == '' then r = '-' end
    reqs = {}
  end
  return r
end

function A.frame(cmd, px, py, z, flags, focus, reveal_id, year_tab)
  frame_no = frame_no + 1
  seek_game()
  flags = flags or 0
  verbose = bit(flags, IN.LOG)
  if bit(flags, IN.TOUCH) then touch_until = frame_no + 30 end
  CAM.touch = bit(flags, IN.TOUCH)
  touch_now = CAM.touch
  if not hint_off then pcall(hint_finger_off) end
  if GAME and frame_no % 60 == 2 then pcall(OX.extras_off) end
  if GAME and frame_no % 30 == 3 then
    if main_menu and frame_no % 120 == 3 then pcall(OX.auto_login) end
    if bit(flags, IN.ALL_HATS) then pcall(OX.all_hats) end
    pcall(OX.cull_cards)
    pcall(OX.band_guard)
  end
  if GAME and not OFF.scored then
    OFF.scored = true
    local ps = rawget(real_G, 'NativePlatformScore')
    if type(ps) == 'table' then
      note(sfmt('device score: performance %s, memory %s', tostring(call(ps.getPerformanceScore)),
                tostring(call(ps.getMemoryScore))))
    end
  end
  if GAME and not OFF.clock_done and frame_no % 30 == 1 then
    local ok, err = pcall(OX.clock_fix)
    if not ok then
      OFF.clock_done = true
      note('date: ' .. lname(err))
    end
  end
  if GAME and bit(flags, IN.FREE_SHOP) then
    local ok, err = pcall(OX.free_shop)
    if not ok and frame_no % 600 == 1 then note('shop: ' .. lname(err)) end
    if frame_no % 30 == 5 then
      pcall(OX.free_powerups)
      pcall(OX.no_nags)
      pcall(OX.free_videos)
    end
    pcall(OX.video_done)
    -- (the failed level's power-up reminder: as though already shown)
    if powerupReminderShown == nil then gset('powerupReminderShown', false) end
  end
  local sw, sh = screen_w(), screen_h()
  local game = type(menuManager) == 'table' and 1 or 0
  local L = level_frame(cmd, px, py, z)
  local mode = L and L.mode or MODE_MENU
  local fl = L and L.fl or 0

  local nb, list, sig, fst = 0, '', 'none', '-'
  if bit(flags, IN.ITEMS) and mode ~= MODE_AIM and mode ~= MODE_FLIGHT and mode ~= MODE_WAIT and
     not (mode == MODE_ENDED and L and L.end_wait) then
    local mfl
    nb, list, sig, mfl, fst = menu_frame(flags, focus, reveal_id, py)
    fl = fl + mfl
    if year_tab and year_tab < 0 then pcall(LS.year_pick, year_tab, focus) end
  end
  local pick = LS.pick_seq > 0 and sfmt('%d:%d:%d', LS.pick_seq, LS.pick_id, LS.pick_tab) or '-'
  local tx, ty = L and L.tx or -1, L and L.ty or -1
  if cmd == CMD.CLOSE_SIDE then
    local ok, root, b, which = pcall(open_slider)
    if ok and root then
      local x, y, w, h, bx, by = box(b)
      if x then
        local ox, oy = num(root.x) or 0, num(root.y) or 0
        tx, ty = (ox + bx) / screen_w(), (oy + by) / screen_h()
        vnote('B closes the ' .. which)
      end
    end
  end

  if cmd == CMD.PAGE_NEXT or cmd == CMD.PAGE_PREV then
    if not pager then buttons(true) end
    if pager then
      turn_why = 'the controller (L/R, or a push past the last button)'
      pager.velX = nil
      if cmd == CMD.PAGE_NEXT then pcall(pager.next, pager) else pcall(pager.previous, pager) end
    end
  end

  -- (the report, and its items apart: the same string while nothing moves,
  -- which the port then does not read again)
  if L then
    return sfmt('%d %d %.1f %.1f %d %.4f %.4f %.4f %.4f %.4f %d %d %.4f %.4f %s %s %s %s %.3f %d %d %d',
                game, mode, sw, sh, L.ready, L.bx, L.by, L.lx, L.ly, L.pull, L.aiming, L.special, tx, ty, sig,
                take_reqs(), fst, pick, num(time) or -1, L.lkey or 0, fl, nb), list
  end
  return sfmt('%d %d %.1f %.1f 0 -1 -1 -1 -1 0 0 0 %.4f %.4f %s %s %s %s %.3f 0 %d %d', game, mode, sw, sh, tx, ty,
              sig, take_reqs(), fst, pick, num(time) or -1, fl, nb), list
end

-- ------------------------------------------------------------ the dump
-- The UI tree as the scan sees it, for debug.log (the test script's "lua").
local function dump_frame(f, ox, oy, depth, out, base)
  if depth > 12 or type(f) ~= 'table' or #out > 400 then return end
  local fx, fy = num(f.x) or 0, num(f.y) or 0
  local x, y, w, h = box(f)
  local bs = x and sfmt('box %.0f,%.0f %.0fx%.0f', ox + x, oy + y, w, h) or 'no box'
  out[#out + 1] = sfmt('%s%s "%s" at %.0f,%.0f %s%s%s%s%s img=%s rv=%s', string.rep(' ', depth), class_name(f),
                       tostring(f.name), ox + fx, oy + fy, bs, live(f) and '' or ' HIDDEN',
                       handles(f, base) and ' TOUCH' or '', type(f.scroll) == 'table' and ' SCROLL' or '',
                       type(f.hitTest) == 'function' and ' HIT' or '', tostring(f.image), tostring(f.returnValue))
  if not live(f) then return end
  local cx, cy = ox + fx, oy + fy
  if type(f.scroll) == 'table' then
    cx = cx - (num(f.scroll.x) or 0)
    cy = cy - (num(f.scroll.y) or 0)
  end
  local ch = f.children
  if type(ch) == 'table' then
    for i = #ch, 1, -1 do dump_frame(ch[i], cx, cy, depth + 1, out, base) end
  end
end

function A.dump()
  local out = {}
  local base = base_handler()
  out[1] = sfmt('screen %.0fx%.0f, frame %d, cursor %s,%s', screen_w(), screen_h(), frame_no,
                tostring(type(cursor) == 'table' and cursor.x), tostring(type(cursor) == 'table' and cursor.y))
  for _, e in ipairs(menus_in_order()) do
    out[#out + 1] = 'menu ' .. e.name .. ':'
    pcall(dump_frame, e.f, 0, 0, 1, out, base)
  end
  local nb, list, sig = buttons(true)
  out[#out + 1] = sfmt('scan: sig %s, %d items: %s', sig, nb, list)
  if pager then
    local p = pager
    out[#out + 1] = sfmt('pager %s: scroll %s,%s current_anchor %s target_anchor %s velocity %s velX %s dragging %s '
                         .. 'anchors %s turning %s', class_name(p), tostring(p.scroll.x), tostring(p.scroll.y),
                         tostring(p.current_anchor), tostring(p.target_anchor), tostring(p.velocity), tostring(p.velX),
                         tostring(p.dragging), type(p.anchors) == 'table' and #p.anchors or '-', tostring(turning(p)))
  end
  local H = hud()
  if H then
    out[#out + 1] = sfmt('level: %s bird %s ready %s selected %s flying %s special %s slider %s zoom %s/%s max %s '
                         .. 'camfn %s target %s', tostring(levelName), tostring(currentBirdName), tostring(birdReady),
                         tostring(selectedBird ~= nil), tostring(flyingBird ~= nil), tostring(birdSpecialtyAvailable),
                         tostring(cameraAnimationSlider), tostring(currentZoomedScale), tostring(worldScale),
                         tostring(maxZoomLevel), tostring(cameraFunction == doItAllCamera and 'doItAll' or
                         cameraFunction == levelStartCamera and 'levelStart' or cameraFunction), tostring(cameraTargetObject ~= nil))
    local o, dm = objects, deviceModel
    local b = type(o) == 'table' and type(o.birdCameraData) == 'table' and o.birdCameraData[dm] or nil
    local c = type(o) == 'table' and type(o.castleCameraData) == 'table' and o.castleCameraData[dm] or nil
    local as = animationScreen
    out[#out + 1] = sfmt('camera: groundLimit %s bottomLimit %s topLimit %s minWorldScale %s bird %s,%s x%s castle %s,%s x%s '
                         .. 'view %s,%s screenH %s', tostring(groundLimit), tostring(type(objects) == 'table' and objects.bottomLimit),
                         tostring(topLimit), tostring(minWorldScale), tostring(b and b.px), tostring(b and b.py),
                         tostring(b and b.sx), tostring(c and c.px), tostring(c and c.py), tostring(c and c.sx),
                         tostring(type(as) == 'table' and as.x), tostring(type(as) == 'table' and as.y), tostring(screenHeight))
  end
  return concat(out, '\n')
end
