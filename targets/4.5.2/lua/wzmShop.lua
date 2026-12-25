-- targets/4.5.2/lua/wzmShop.lua - 4.5.2 BO6 In-Match Survival Buy Menu.
-- Embedded externally at build time via recompiler/gen_lab_lua.py -> wzm_surv_lua.h.
-- Displays BO6 weapons, lethal/tactical equipment, and killstreaks with prices,
-- emitting surv:buy:<item> and set:menu_open=1/0 through the 4.5.2 result-line channel.

local SH = rawget(_G, 'WZMShop452')
if type(SH) ~= 'table' or SH.v ~= 1 then
  SH = { v = 1, open = false, tab = 1, pending = {} }
  rawset(_G, 'WZMShop452', SH)
end

local ACC = 15057240 -- #e5c158
local DRK = 658962   -- #0a0e12
local PNL = 1450280  -- #162128
local BTN = 2241082  -- #22323a
local WHT = 16777215
local GRN = 4906624
local RED = 16281969
local GRY = 10134964

SH.TABS = {
  { id = 'weapons',    title = 'WEAPONS', items = {
    { id = 'ar_m4',      name = 'M4 / XM4 ASSAULT RIFLE',   price = 500,  desc = 'VERSATILE 5.56 AR + MAX AMMO' },
    { id = 'smg_mp5',    name = 'C9 / LACHMANN SUB SMG',    price = 400,  desc = 'HIGH-MOBILITY 9MM SMG' },
    { id = 'ar_holger',  name = 'HOLGER 556 / KRIG AR',     price = 750,  desc = 'HIGH-DAMAGE RIFLE + FULL MAGS' },
    { id = 'br_basb',    name = 'BAS-B / MODEL L RIFLE',    price = 900,  desc = 'HEAVY BATTLE RIFLE' },
  }},
  { id = 'equipment',  title = 'EQUIPMENT', items = {
    { id = 'eq_frag',    name = 'FRAG GRENADE (LETHAL)',    price = 200,  desc = 'COOKABLE FRAGMENTATION GRENADE' },
    { id = 'eq_semtex',  name = 'SEMTEX (LETHAL)',          price = 250,  desc = 'TIMED STICKY EXPLOSIVE' },
    { id = 'eq_flash',   name = 'FLASHBANG (TACTICAL)',     price = 150,  desc = 'BLINDS & DISORIENTS BOTS' },
    { id = 'eq_stim',    name = 'STIM SHOT + AMMO REFILL',  price = 300,  desc = 'FULL HEALTH & REFILL ALL MAGS' },
  }},
  { id = 'killstreaks', title = 'KILLSTREAKS', items = {
    { id = 'ks_uav',       name = 'UAV RECON',              price = 600,  desc = 'REVEALS ALL HOSTILES ON RADAR' },
    { id = 'ks_airstrike', name = 'PRECISION AIRSTRIKE',    price = 1000, desc = 'HEAVY STRIKE ON ACTIVE WAVE BOTS' },
    { id = 'ks_sentry',    name = 'SENTRY TURRET',          price = 1200, desc = 'AUTOMATED SUPPRESSION + ARMOR' },
    { id = 'ks_chopper',   name = 'CHOPPER GUNNER',         price = 2500, desc = 'DEVASTATING AERIAL BARRAGE' },
  }},
}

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

local function emit(line)
  SH.pending[#SH.pending + 1] = line
end

function SH.setOpen(on)
  local want = on and true or false
  if SH.open == want then return end
  SH.open = want
  emit('set:menu_open=' .. (want and '1' or '0'))
  emit('log:bo6_shop ' .. (want and 'OPENED' or 'CLOSED'))
end

local function mkRect(parent, id, x, y, w, h, rgb, alpha)
  local u = rawget(_G, '_1080p') or 1
  local e = LUI.UIImage.new()
  e.id = id
  e:SetAnchorsAndPosition(0, 1, 0, 1, x * u, (x + w) * u, y * u, (y + h) * u)
  e:SetRGBFromInt(rgb or DRK)
  e:SetAlpha(alpha or 0.9)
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
  if e.SetAlignment and LUI.Alignment then pcall(e.SetAlignment, e, align or LUI.Alignment.Left) end
  if e.SetRGBFromInt then pcall(e.SetRGBFromInt, e, rgb or WHT) end
  if e.setText then pcall(e.setText, e, txt or '') end
  parent:addElement(e)
  return e
end

local function mkBtn(parent, id, x, y, w, h, onClick)
  local u = rawget(_G, '_1080p') or 1
  local b = LUI.UIButton.new()
  b.id = id
  b:SetAnchorsAndPosition(0, 1, 0, 1, x * u, (x + w) * u, y * u, (y + h) * u)
  if b.SetHandleMouse then pcall(b.SetHandleMouse, b, true) end
  if b.SetHandleTouchInput then pcall(b.SetHandleTouchInput, b, true) end
  local function fire(_, ev)
    if ev and ev.name == 'touchend' and ev.inside == false then return end
    onClick()
    return true
  end
  if b.registerEventHandler then
    pcall(b.registerEventHandler, b, 'button_action', fire)
    pcall(b.registerEventHandler, b, 'touch_button_action', fire)
  end
  if b.addEventHandler then
    pcall(b.addEventHandler, b, 'leftmouseup', fire)
    pcall(b.addEventHandler, b, 'touchend', fire)
  end
  parent:addElement(b)
  return b
end

local function ensurePanel(root)
  if SH._root == root and SH._panel and SH._panel.getParent and pcall(function() return SH._panel:getParent() end) then
    return SH._panel
  end
  if not LUI or not LUI.UIElement or not LUI.UIImage or not LUI.UIText or not LUI.UIButton then return nil end

  local p = LUI.UIElement.new()
  p.id = 'WZMShopPanel452'
  p:SetAnchorsAndPosition(0, 0, 0, 0, 0, 0, 0, 0)
  if p.setPriority then pcall(p.setPriority, p, 950) end

  local px, py, pw, ph = 360, 150, 1200, 760
  mkRect(p, 'WZMShopDim', 0, 0, 1920, 1080, DRK, 0.52)
  mkRect(p, 'WZMShopBg',  px, py, pw, ph, DRK, 0.94)
  mkRect(p, 'WZMShopTop', px, py, pw, 6, ACC, 1.0)

  mkText(p, 'WZMShopTitle', 'BO6 SURVIVAL BUY STATION', px + 28, py + 22, 680, 42, 34, ACC)
  SH._hdrCash = mkText(p, 'WZMShopCash', 'CASH: $500', px + pw - 420, py + 26, 300, 38, 30, GRN, LUI.Alignment and LUI.Alignment.Right)

  -- Close button
  mkRect(p, 'WZMShopCloseBg', px + pw - 96, py + 20, 70, 42, RED, 0.85)
  mkText(p, 'WZMShopCloseTxt', 'X', px + pw - 96, py + 25, 70, 34, 28, WHT, LUI.Alignment and LUI.Alignment.Center)
  mkBtn(p, 'WZMShopCloseBtn', px + pw - 96, py + 20, 70, 42, function() SH.setOpen(false) end)

  -- 3 Category Tabs
  SH._tabBgs = {}
  SH._tabTxts = {}
  local tw = math.floor((pw - 72) / 3)
  for ti = 1, 3 do
    local tx = px + 28 + (ti - 1) * (tw + 8)
    local ty = py + 84
    SH._tabBgs[ti] = mkRect(p, 'WZMShopTabBg' .. ti, tx, ty, tw, 48, PNL, 0.95)
    SH._tabTxts[ti] = mkText(p, 'WZMShopTabTxt' .. ti, SH.TABS[ti].title, tx, ty + 10, tw, 30, 24, WHT, LUI.Alignment and LUI.Alignment.Center)
    local idx = ti
    mkBtn(p, 'WZMShopTabBtn' .. ti, tx, ty, tw, 48, function() SH.tab = idx end)
  end

  -- 4 Item Rows
  SH._rows = {}
  for ri = 1, 4 do
    local ry = py + 158 + (ri - 1) * 124
    local rx, rw, rh = px + 28, pw - 56, 108
    local bg = mkRect(p, 'WZMShopRowBg' .. ri, rx, ry, rw, rh, BTN, 0.92)
    local accent = mkRect(p, 'WZMShopRowAcc' .. ri, rx, ry, 6, rh, ACC, 1.0)
    local nameT = mkText(p, 'WZMShopRowNm' .. ri, '', rx + 26, ry + 16, rw - 280, 36, 28, WHT)
    local descT = mkText(p, 'WZMShopRowDs' .. ri, '', rx + 26, ry + 58, rw - 280, 28, 20, GRY)
    local priceT = mkText(p, 'WZMShopRowPr' .. ri, '', rx + rw - 240, ry + 32, 210, 40, 30, GRN, LUI.Alignment and LUI.Alignment.Right)
    local idx = ri
    mkBtn(p, 'WZMShopRowBtn' .. ri, rx, ry, rw, rh, function()
      local tab = SH.TABS[SH.tab]
      local it = tab and tab.items[idx]
      if it then emit('surv:buy:' .. it.id) end
    end)
    SH._rows[ri] = { bg = bg, acc = accent, name = nameT, desc = descT, price = priceT }
  end

  -- Footer status message
  mkRect(p, 'WZMShopFootBg', px + 28, py + ph - 76, pw - 56, 52, PNL, 0.95)
  SH._statusTxt = mkText(p, 'WZMShopStatus', 'SELECT AN ITEM TO PURCHASE  |  PRESS [B] TO CLOSE', px + 44, py + ph - 64, pw - 88, 32, 22, ACC)

  root:addElement(p)
  SH._root = root
  SH._panel = p
  return p
end

function SH.tick(st)
  if type(st) ~= 'table' or not st.active then
    if SH.open then SH.setOpen(false) end
    if SH._panel then pcall(SH._panel.SetAlpha, SH._panel, 0) end
    local res = table.concat(SH.pending, '\n')
    SH.pending = {}
    return res
  end

  if st.shopToggle and tonumber(st.shopToggle) ~= 0 then
    SH.setOpen(not SH.open)
  end
  if st.shopTab and tonumber(st.shopTab) >= 1 and tonumber(st.shopTab) <= 3 then
    SH.tab = tonumber(st.shopTab)
  end
  if st.shopBuyIdx and tonumber(st.shopBuyIdx) >= 1 and tonumber(st.shopBuyIdx) <= 4 and SH.open then
    local tab = SH.TABS[SH.tab]
    local it = tab and tab.items[tonumber(st.shopBuyIdx)]
    if it then emit('surv:buy:' .. it.id) end
  end

  -- Attach a "BO6 SURVIVAL SHOP" button when the in-match pause menu is on top
  pcall(function()
    local fm = LUI and LUI.FlowManager
    local stack = fm and ((fm.GetMenuStack and fm.GetMenuStack()) or fm._menuStack)
    local top = type(stack) == 'table' and stack[#stack] or nil
    local m = top and (top.menu or top) or nil
    if m and not m._wzm452ShopBtn and not SH.open then
      m._wzm452ShopBtn = true
      mkRect(m, 'WZMShopPauseBg', 1480, 940, 380, 66, ACC, 0.94)
      mkText(m, 'WZMShopPauseTxt', 'BO6 SURVIVAL SHOP [B]', 1480, 956, 380, 34, 24, DRK, LUI.Alignment and LUI.Alignment.Center)
      mkBtn(m, 'WZMShopPauseBtn', 1480, 940, 380, 66, function() SH.setOpen(true) end)
    end
  end)

  local root = LUI and LUI.primaryRoot
  if root then
    local panel = ensurePanel(root)
    if panel then
      pcall(panel.SetAlpha, panel, SH.open and 1 or 0)
      if panel.SetHandleMouseTree then pcall(panel.SetHandleMouseTree, panel, SH.open) end
      if panel.SetHandleTouchTree then pcall(panel.SetHandleTouchTree, panel, SH.open) end
      if SH.open then
        local cash = tonumber(st.cash) or 0
        pcall(SH._hdrCash.setText, SH._hdrCash, 'WAVE ' .. tostring(st.wave or 1) .. '  |  ' .. fmtCash(cash))
        for ti = 1, 3 do
          local active = (SH.tab == ti)
          pcall(SH._tabBgs[ti].SetRGBFromInt, SH._tabBgs[ti], active and ACC or PNL)
          pcall(SH._tabTxts[ti].SetRGBFromInt, SH._tabTxts[ti], active and DRK or WHT)
        end
        local tab = SH.TABS[SH.tab]
        for ri = 1, 4 do
          local it = tab.items[ri]
          local row = SH._rows[ri]
          if it and row then
            local afford = (cash >= it.price)
            pcall(row.name.setText, row.name, '[' .. tostring(ri) .. '] ' .. it.name)
            pcall(row.desc.setText, row.desc, it.desc)
            pcall(row.price.setText, row.price, fmtCash(it.price))
            pcall(row.price.SetRGBFromInt, row.price, afford and GRN or RED)
            pcall(row.acc.SetRGBFromInt, row.acc, afford and ACC or RED)
          end
        end
        local msg = tostring(st.lastMsg or '')
        pcall(SH._statusTxt.setText, SH._statusTxt, msg ~= '' and msg or 'CLICK AN ITEM OR PRESS 1-4 TO BUY  |  TAB: CATEGORY  |  [B] CLOSE')
      end
    end
  end

  local res = table.concat(SH.pending, '\n')
  SH.pending = {}
  return res
end

return 'log:wzmShop.lua loaded'
