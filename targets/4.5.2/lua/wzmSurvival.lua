-- targets/4.5.2/lua/wzmSurvival.lua - 4.5.2 Survival Wave Mode HUD & Console HUD controller.
-- Embedded externally at build time via recompiler/gen_lab_lua.py -> wzm_surv_lua.h.
-- Communicates with native C via newline-delimited result lines (set:, surv:, lan:, log:).

local S = rawget(_G, 'WZMSurvival452')
if type(S) ~= 'table' or S.v ~= 1 then
  S = { v = 1 }
  rawset(_G, 'WZMSurvival452', S)
end

local ACC = 15057240 -- #e5c158 gold
local DRK = 790039   -- #0c0e17 dark slate
local PNL = 1317412  -- #141a24 panel
local WHT = 16777215
local GRN = 4906624  -- #4ade80
local RED = 16281969 -- #f87171
local GRY = 10134964 -- #9aa5b4

local function fmtCash(n)
  local s = tostring(math.floor(tonumber(n) or 0))
  local r = s:reverse():gsub('(%d%d%d)', '%1,'):reverse()
  if r:sub(1, 1) == ',' then r = r:sub(2) end
  return '$' .. r
end

local function uiFont()
  local F = rawget(_G, 'FONTS')
  if type(F) == 'table' then
    local f = (F.PrimaryBold and F.PrimaryBold.File) or (F.MainBold and F.MainBold.File) or (F.MainRegular and F.MainRegular.File)
    if f and type(F.GetFont) == 'function' then
      local ok, res = pcall(F.GetFont, f)
      if ok and res then return res end
    end
  end
  return nil
end

local function mkRect(parent, id, x, y, w, h, rgb, alpha)
  local u = rawget(_G, '_1080p') or 1
  local e = LUI.UIImage.new()
  e.id = id
  e:SetAnchorsAndPosition(0, 1, 0, 1, x * u, (x + w) * u, y * u, (y + h) * u)
  e:SetRGBFromInt(rgb or DRK)
  e:SetAlpha(alpha or 0.85)
  parent:addElement(e)
  return e
end

local function mkText(parent, id, txt, x, y, w, h, sz, rgb, align)
  local u = rawget(_G, '_1080p') or 1
  local e = LUI.UIText.new()
  e.id = id
  e:SetAnchorsAndPosition(0, 1, 0, 1, x * u, (x + w) * u, y * u, (y + h) * u)
  local f = uiFont()
  if f and e.SetFont then pcall(e.SetFont, e, f) end
  if e.SetFontSize then pcall(e.SetFontSize, e, sz * u) end
  if e.SetAlignment and LUI.Alignment then
    pcall(e.SetAlignment, e, align or LUI.Alignment.Left)
  end
  if e.SetRGBFromInt then pcall(e.SetRGBFromInt, e, rgb or WHT) end
  if e.setText then pcall(e.setText, e, txt or '') end
  parent:addElement(e)
  return e
end

-- Console HUD mode (hud_style = "console" vs "mobile"):
-- Hides mobile virtual joystick & touch action buttons in-match while keeping minimap,
-- weapon/ammo bar, health/armor, killfeed, KBM prompts, and pause menu visible.
local TOUCH_PATTERNS = {
  'joystick', 'virtualstick', 'dpad', 'touchbutton', 'firebutton', 'adsbutton',
  'jumpbutton', 'crouchbutton', 'pronebutton', 'reloadbutton', 'sprintbutton',
  'meleebutton', 'tacticalbutton', 'lethalbutton', 'grenadebutton', 'swapweaponbutton',
  'microphonebutton', 'pausebutton', 'autofire', 'touchcontrol', 'mobilebutton',
  'mobiletouch', 'shootbutton', 'aimbutton', 'actionbutton', 'inspectbutton',
  'pingbutton', 'platebutton', 'armorbutton', 'parachutebutton', 'freefallbutton',
  'vehiclebutton', 'mantlebutton', 'slidebutton', 'divebutton', 'tacstance',
  'mountbutton', 'executionsbutton', 'emotebutton', 'spraybutton', 'gesturebutton',
  'wheelbutton', 'backpackbutton', 'dropbutton', 'bagbutton', 'revivebutton',
  'selfrevivebutton', 'field_upgrade_button', 'fieldupgradebutton', 'killstreakbutton',
  'openinventorybutton', 'brparachutewidget', 'switchcamerabutton',
}

local KEEP_PATTERNS = {
  'minimap', 'compass', 'ammo', 'weaponname', 'weaponinfo', 'health', 'armor',
  'killfeed', 'obituary', 'scoreboard', 'crosshair', 'hitmarker', 'prompt',
  'wzmsurv', 'wzmshop', 'pausemenu', 'matchstatus', 'score', 'timer', 'banner',
  'damage', 'objective', 'squad', 'teamhealth', 'lowhealth', 'splash',
}

local function matchesAny(s, list)
  for i = 1, #list do
    if s:find(list[i], 1, true) then return true end
  end
  return false
end

-- 'own' (the port's widgets), 'touch' or false. Widget ids repeat and matching is slow (a full scan took 500 ms), so results are kept per id.
local idKind = {}
local function kindOf(rawId)
  local kind = idKind[rawId]
  if kind ~= nil then return kind end
  local id = tostring(rawId):lower()
  if id:find('wzmsurv', 1, true) or id:find('wzmshop', 1, true) then
    kind = 'own'
  elseif matchesAny(id, KEEP_PATTERNS) then
    kind = false
  elseif matchesAny(id, TOUCH_PATTERNS) then
    kind = 'touch'
  else   -- MobileTouch / VirtualGamepad child containers
    kind = (id:find('touch', 1, true) or id:find('virtual', 1, true)) and not id:find('hud', 1, true) and 'touch' or false
  end
  idKind[rawId] = kind
  return kind
end

local function childById(e, id)
  local c = e and e.getFirstChild and e:getFirstChild()
  while c and tostring(c.id) ~= id do c = c:getNextSibling() end
  return c
end

function S.applyHudStyle(style, out)
  local wantConsole = (style ~= 'mobile')
  local root = LUI and LUI.primaryRoot
  if not root then return end

  -- Also wrap LUI.HudManager.CreateHud on first sight if CONDITIONS.IsTouchEnabled exists
  local HM = LUI.HudManager
  local C = rawget(_G, 'CONDITIONS')
  if HM and HM.CreateHud and not rawget(HM, '_wzm452HudWrap') then
    local orig = HM.CreateHud
    rawset(HM, '_wzm452HudWrap', orig)
    HM.CreateHud = function(...)
      if S._wantConsole and C and type(C.IsTouchEnabled) == 'function' then
        local t = C.IsTouchEnabled
        C.IsTouchEnabled = function() return false end
        local res = { pcall(orig, ...) }
        C.IsTouchEnabled = t
        if res[1] then return unpack(res, 2) end
      end
      return orig(...)
    end
  end
  S._wantConsole = wantConsole

  -- Walk the active HUD widget tree to hide/restore mobile touch widgets
  local hudRoot = root
  if HM and type(HM.GetInstance) == 'function' then
    local ok, inst = pcall(HM.GetInstance)
    if ok and inst then
      hudRoot = inst.activeHud or inst.activeHUD or inst.hud or root
    end
  end

  local touched = 0
  local function walk(e, depth, maxDepth)
    if not e or depth > maxDepth then return end
    local kind = kindOf(e.id or '')
    if kind == 'own' then return end
    if kind == 'touch' then
      if wantConsole then
        if e._wzm452OrigAlpha == nil then
          local okA, a = pcall(function() return e:GetAlpha() end)
          -- BR creates some wrappers at alpha 0 and fades them in later: restoring 0 would keep them invisible
          e._wzm452OrigAlpha = (okA and type(a) == 'number' and a > 0) and a or 1
        end
        pcall(e.SetAlpha, e, 0)
        if e.SetHandleTouchInput then pcall(e.SetHandleTouchInput, e, false) end
        e._wzm452Hidden = true
        touched = touched + 1
        return
      elseif e._wzm452Hidden then
        pcall(e.SetAlpha, e, e._wzm452OrigAlpha or 1)
        if e.SetHandleTouchInput then pcall(e.SetHandleTouchInput, e, true) end
        e._wzm452Hidden = false
        touched = touched + 1
      end
    end
    local c = e.getFirstChild and e:getFirstChild() or nil
    while c do
      walk(c, depth + 1, maxDepth)
      c = c.getNextSibling and c:getNextSibling() or nil
    end
  end

  if S._lastHudStyle ~= style or (wantConsole and (S._hudScanN or 0) < 12) then
    pcall(walk, hudRoot, 0, 14)
    S._hudScanN = (S._hudScanN or 0) + 1
    if S._lastHudStyle ~= style then
      S._lastHudStyle = style
      S._hudScanN = 1
      if out then out[#out + 1] = 'log:hud_style=' .. tostring(style) .. ' (touch widgets updated=' .. tostring(touched) .. ')' end
    end
  elseif wantConsole then
    -- Battle royale adds its touch buttons later (plane, drop, ground), as direct children of static.fullscreen. Each one is matched once.
    local fs = childById(childById(hudRoot, 'static'), 'fullscreen')
    local c = fs and fs:getFirstChild()
    while c do
      if c._wzm452Hidden then
        pcall(c.SetAlpha, c, 0)
      elseif not c._wzm452Checked then
        c._wzm452Checked = true
        pcall(walk, c, 0, 0)
      end
      c = c:getNextSibling()
    end
  end
end

local function ensureHud(root)
  if S._root == root and S._hud and S._hud.getParent and pcall(function() return S._hud:getParent() end) then
    return S._hud
  end
  if not LUI or not LUI.UIElement or not LUI.UIImage or not LUI.UIText then return nil end
  local h = LUI.UIElement.new()
  h.id = 'WZMSurvHud452'
  h:SetAnchorsAndPosition(0, 0, 0, 0, 0, 0, 0, 0)
  if h.setPriority then pcall(h.setPriority, h, 900) end

  -- Top-right Survival Wave & Cash panel (1920x1080 virtual units)
  local px, py, pw, ph = 1510, 26, 384, 146
  mkRect(h, 'WZMSurvBg', px, py, pw, ph, DRK, 0.84)
  mkRect(h, 'WZMSurvBar', px, py, pw, 4, ACC, 1.0)
  S._tWave   = mkText(h, 'WZMSurvWave',   'SURVIVAL // WAVE 1',  px + 16, py + 12, pw - 32, 34, 28, ACC)
  S._tEnemy  = mkText(h, 'WZMSurvEnemy',  'ENEMIES LEFT: 5',     px + 16, py + 50, pw - 32, 28, 22, WHT)
  S._tCash   = mkText(h, 'WZMSurvCash',   'CASH: $500',          px + 16, py + 80, pw - 32, 30, 24, GRN)
  S._tHint   = mkText(h, 'WZMSurvHint',   'LIVES: 3  |  [B] BO6 SHOP', px + 16, py + 114, pw - 32, 24, 18, GRY)

  -- Center-top Wave Transition Banner
  local bx, by, bw, bh = 560, 118, 800, 66
  S._banBg  = mkRect(h, 'WZMSurvBanBg',  bx, by, bw, bh, PNL, 0.0)
  S._banBar = mkRect(h, 'WZMSurvBanBar', bx, by, bw, 4, ACC, 0.0)
  S._banTxt = mkText(h, 'WZMSurvBanTxt', '', bx + 16, by + 16, bw - 32, 36, 30, ACC, LUI.Alignment and LUI.Alignment.Center)

  root:addElement(h)
  S._root = root
  S._hud = h
  return h
end

function S.tick(st)
  local out = {}
  if type(st) ~= 'table' then return '' end

  -- Always enforce console/mobile HUD preference in-match
  S.applyHudStyle(st.hudStyle or 'console', out)

  if not st.active then
    if S._hud then pcall(S._hud.SetAlpha, S._hud, 0) end
    return table.concat(out, '\n')
  end

  local root = LUI and LUI.primaryRoot
  if not root then return table.concat(out, '\n') end
  local hud = ensureHud(root)
  if hud then
    pcall(hud.SetAlpha, hud, 1)
    local wave = tonumber(st.wave) or 1
    local left = tonumber(st.enemiesLeft) or 0
    local cash = tonumber(st.cash) or 0
    local lives = tonumber(st.lives) or 3
    local phase = tostring(st.phase or 'wave')
    local irest = tonumber(st.intermissionLeft) or 0

    if phase == 'intermission' then
      pcall(S._tWave.setText, S._tWave, 'INTERMISSION // NEXT WAVE ' .. tostring(wave + 1))
      pcall(S._tEnemy.setText, S._tEnemy, 'NEXT WAVE IN: ' .. tostring(irest) .. 's')
    elseif phase == 'gameover' then
      pcall(S._tWave.setText, S._tWave, 'SURVIVAL // GAME OVER')
      pcall(S._tEnemy.setText, S._tEnemy, 'REACHED WAVE ' .. tostring(wave))
    else
      pcall(S._tWave.setText, S._tWave, 'SURVIVAL // WAVE ' .. tostring(wave))
      pcall(S._tEnemy.setText, S._tEnemy, 'ENEMIES REMAINING: ' .. tostring(left))
    end
    pcall(S._tCash.setText, S._tCash, 'CASH: ' .. fmtCash(cash))
    pcall(S._tHint.setText, S._tHint, 'LIVES: ' .. tostring(lives) .. '  |  [B] BO6 SHOP')

    local banner = tostring(st.banner or '')
    if banner ~= '' then
      pcall(S._banBg.SetAlpha, S._banBg, 0.88)
      pcall(S._banBar.SetAlpha, S._banBar, 1.0)
      pcall(S._banTxt.SetAlpha, S._banTxt, 1.0)
      pcall(S._banTxt.setText, S._banTxt, banner)
    else
      pcall(S._banBg.SetAlpha, S._banBg, 0)
      pcall(S._banBar.SetAlpha, S._banBar, 0)
      pcall(S._banTxt.SetAlpha, S._banTxt, 0)
    end
  end

  if not S._loggedInit then
    S._loggedInit = true
    out[#out + 1] = 'log:wzmSurvival.lua active (wave=' .. tostring(st.wave or 1) .. ' cash=' .. tostring(st.cash or 0) .. ')'
  end

  -- Tick BO6 Shop if loaded
  local Shop = rawget(_G, 'WZMShop452')
  if type(Shop) == 'table' and type(Shop.tick) == 'function' then
    local ok, sout = pcall(Shop.tick, st)
    if ok and type(sout) == 'string' and sout ~= '' then
      out[#out + 1] = sout
    end
  end

  return table.concat(out, '\n')
end

return 'log:wzmSurvival.lua loaded'
