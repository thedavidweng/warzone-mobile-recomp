-- SURVIVAL SHOP (PC): the buy menu of the Survival mode (MW2019 Survival style: three stations WEAPONS / EQUIPMENT /
-- KILLSTREAKS, cash and wave in the header), drawn in our PC page style (black panels, yellow accent, the 1080p centred
-- coordinates of wzmGraphics.lua). One self-contained file; the only global it creates is WZMShop.
--
-- Contract with the waves side (recomp_lab/wzmSurvival.lua, global WZMSurvival):
--   WZMSurvival.active() state() cash() spend(n) give(kind,id) catalog() onEvent(fn) [refund(n), canGive(kind,id) optional]
-- What this file offers:
--   WZMShop.tick(root)   call from the in-match tick with the in-match root widget (builds lazily, follows a new root)
--   WZMShop.open() / WZMShop.close() / WZMShop.isOpen() / WZMShop.toggle()
--   WZMShop.devMock=true  a built-in fake WZMSurvival (cash, sample catalog) when the real one is missing (development)
--
-- Input in a match (see survival/REPORT-shop.md for the details and what still needs a check in the game):
--   * the Lua side sees no keyboard keys. Keyboard B is the virtual pad's D-PAD DOWN ([keybinds] dpad_down = B), so
--     "B" and the controller's D-PAD DOWN are one binding: the shop listens for that button in the game's LUI input
--     events (gamepad_button 'down' / keydown 'B'), as far as the engine delivers them to the HUD.
--   * a SURVIVAL SHOP button is added to the in-match pause menu (Esc / Start) - works with the mouse.
--   * while the shop is open: menu_open=1 (the mouse is let go, clicks are touches, so no aim / fire - the same as the
--     game's own in-match menus, e.g. the loadout picker) and pad_nav=1 (the controller's presses come to this page:
--     d-pad / stick move, A buy, B close, LB / RB category). Both go out through wzmGraphics.lua's output lines.
local VERSION=1
local S=rawget(_G,'WZMShop')
if type(S)~='table' or S.v~=VERSION then
 local old=type(S)=='table' and S or {}
 S={v=VERSION}
 rawset(_G,'WZMShop',S)
 -- settings (may be set by the waves side after this file has run)
 local function def(k,v) if old[k]~=nil then S[k]=old[k] else S[k]=v end end
 def('toggleKey','B')            -- keyboard key (only through the game's LUI key events; B is also D-PAD DOWN, see above)
 def('padToggle','down')         -- controller button (LUI gamepad_button name) that opens / closes the shop
 def('devMock',false)            -- WZMSurvival missing: use the built-in mock
 def('autoOpen',false)           -- open the shop by itself when an intermission starts
 def('promptText','BUY STATION  -  PRESS B')
 def('pauseButton',true)         -- add SURVIVAL SHOP to the in-match pause menu
 def('pauseMenuMatch',{'pause'}) -- lower-case parts of the pause menu's name (wzmGraphics logs "menu=<name>")
 def('hookGfx',true)             -- use wzmGraphics.lua (ProjectWZMGfx) for menu_open / pad_nav / log lines
 def('icons',true)               -- item pictures from the game (WEAPON / EQUIPMENT / STREAK / PERK images)

 ---------------------------------------------------------------------------------------------- default price list
 -- Fallback / documentation only: the live list is WZMSurvival.catalog(). Used by the mock, and when the real API has
 -- no catalog() (then give() decides what works). Prices after MW2019 Survival; ids are the waves side's.
 S.DEFAULT_CATALOG={
  {kind='ammo',      id='refill',              name='AMMO REFILL',      price=500,  minWave=1},
  {kind='weapon',    id='iw9_pi_golf17_mp',    name='X12 PISTOL',       price=250,  minWave=1},
  {kind='weapon',    id='iw9_sm_mpapa5_mp',    name='MP5 SMG',          price=1000, minWave=1},
  {kind='weapon',    id='iw9_sm_alpha57_mp',   name='FSS HURRICANE',    price=1250, minWave=2},
  {kind='weapon',    id='iw9_ar_mike4_mp',     name='M4 RIFLE',         price=1500, minWave=2},
  {kind='weapon',    id='iw9_ar_golf3_mp',     name='G3 RIFLE',         price=2000, minWave=4},
  {kind='armor',     id='plate',               name='ARMOR PLATE',      price=250,  minWave=1},
  {kind='armor',     id='full',                name='FULL ARMOR',       price=1000, minWave=1},
  {kind='health',    id='full',                name='HEALTH',           price=500,  minWave=1},
  {kind='equipment', id='equip_frag',          name='FRAG GRENADE',     price=300,  minWave=1},
  {kind='equipment', id='equip_semtex',        name='SEMTEX',           price=300,  minWave=1},
  {kind='equipment', id='equip_flash',         name='FLASH GRENADE',    price=200,  minWave=1},
  {kind='equipment', id='equip_claymore',      name='CLAYMORE',         price=750,  minWave=3},
  {kind='killstreak',id='radar_drone_overwatch',name='UAV',             price=1000, minWave=2},
  {kind='killstreak',id='precision_airstrike', name='PRECISION AIRSTRIKE',price=2500,minWave=4},
  {kind='killstreak',id='auto_drone',          name='SENTRY GUN',       price=3500, minWave=6},
  {kind='killstreak',id='chopper_gunner',      name='CHOPPER GUNNER',   price=6000, minWave=10},
  {kind='perk',      id='specialty_fastreload',name='SLEIGHT OF HAND',  price=1500, minWave=3},
 }

 ---------------------------------------------------------------------------------------------- state
 -- everything lives in this Lua state only (it is new after every match)
 local st={n=0,open=false,tab=1,idx=1,top=0,log={},unsupported={}}
 S._st=st
 local ACC,DRK,PNL,GRY,WHT,RED,EDGE=15000660,723466,1579290,10066329,16777215,14431557,2631720
 local COLS,ROWS,CW,CH,GAP=4,3,440,170,16
 local X0,Y0=-930,-330
 local TABS={
  {key='weapons',name='WEAPONS',kinds={weapon=1,ammo=1}},
  {key='equipment',name='EQUIPMENT',kinds={armor=2,equipment=1,health=3}},
  {key='streaks',name='KILLSTREAKS',kinds={killstreak=1,perk=2}},
 }
 local KINDLABEL={weapon='WEAPON',ammo='AMMO',armor='ARMOR',equipment='EQUIPMENT',health='HEALTH',killstreak='KILLSTREAK',perk='PERK'}

 local function log(s) st.log[#st.log+1]='log:survival shop: '..tostring(s) end
 local function get(f,...) local ok,v=pcall(f,...) if ok then return v end end
 local function gfx() local G=rawget(_G,'ProjectWZMGfx') return type(G)=='table' and G or nil end
 local function inMatch() local r=false pcall(function() r=CONDITIONS.InGame() and true or false end) return r end
 local function uiReady()
  local L=rawget(_G,'LUI')
  return type(L)=='table' and L.UIElement and L.UIImage and L.UIText and L.UIButton and L.Alignment
     and type(rawget(_G,'FONTS'))=='table' and rawget(_G,'_1080p') and true or false
 end
 local function topMenu()
  local t pcall(function() t=LUI.FlowManager.GetStackTop(LUI.FlowManager.GetFlowManager(LUI.primaryRoot)) end)
  return t
 end
 local function money(n)
  local s=tostring(math.floor(tonumber(n) or 0)) local neg=s:sub(1,1)=='-' if neg then s=s:sub(2) end
  local r=s:reverse():gsub('(%d%d%d)','%1,'):reverse() if r:sub(1,1)==',' then r=r:sub(2) end
  return (neg and '-$' or '$')..r
 end

 ---------------------------------------------------------------------------------------------- mock (devMock)
 local function mock()
  if st.mock then return st.mock end
  local m={_cash=2500,_wave=2,_phase='intermission',_left=30,_ev={},given={}}
  function m.active() return true end
  function m.state() return {wave=m._wave,phase=m._phase,cash=m._cash,killsLeft=m._phase=='wave' and 12 or 0,lives=2,intermissionLeft=m._left} end
  function m.cash() return m._cash end
  function m.spend(n) n=tonumber(n) or 0 if n<0 or m._cash<n then return false end m._cash=m._cash-n for _,f in ipairs(m._ev) do pcall(f,'cash',m._cash) end return true end
  function m.refund(n) m._cash=m._cash+(tonumber(n) or 0) return true end
  function m.give(kind,id) if kind=='perk' then return false,'unsupported' end m.given[#m.given+1]=kind..':'..tostring(id) return true end
  function m.catalog() local t={} for i,v in ipairs(S.DEFAULT_CATALOG) do t[i]=v end return t end
  function m.onEvent(f) m._ev[#m._ev+1]=f end
  function m.step() if m._phase=='intermission' and m._left>0 then m._left=m._left-0.2 end end
  st.mock=m return m
 end
 -- the survival API: the real one, else the mock when devMock is on
 local function api()
  local W=rawget(_G,'WZMSurvival')
  if type(W)=='table' then return W,false end
  if S.devMock then return mock(),true end
  return nil
 end
 local function readState(W)
  local s=type(W.state)=='function' and get(W.state) or nil
  if type(s)~='table' then s={} end
  local c=tonumber(s.cash) if c==nil and type(W.cash)=='function' then c=tonumber(get(W.cash)) end
  local r={wave=tonumber(s.wave) or 0,phase=tostring(s.phase or 'wave'),cash=c or 0,killsLeft=tonumber(s.killsLeft),
          lives=tonumber(s.lives),left=tonumber(s.intermissionLeft)}
  -- items unlock by wave; in an intermission the player shops for the coming wave (wzmSurvival.lua: wave 0 before
  -- wave 1, and the basic items have minWave 1)
  r.unlock=r.phase=='intermission' and r.wave+1 or r.wave
  return r
 end

 ---------------------------------------------------------------------------------------------- catalog
 local function tabOfKind(kind) for i,t in ipairs(TABS) do if t.kinds[kind] then return i end end end
 -- the live catalog, split by tab; categories without a supported item are left out
 local function loadCatalog(W)
  local raw=type(W.catalog)=='function' and get(W.catalog) or nil
  if type(W.catalog)~='function' then raw=S.DEFAULT_CATALOG end
  local per={{},{},{}} local sig={}
  for _,it in ipairs(type(raw)=='table' and raw or {}) do
   if type(it)=='table' and it.kind and it.id~=nil and not st.unsupported[it.kind] then
    local ok=true
    if type(W.supports)=='function' then ok=get(W.supports,it.kind)~=false end
    local ti=tabOfKind(it.kind)
    if ok and ti then
     local e={kind=it.kind,id=it.id,name=string.upper(tostring(it.name or it.id)),price=math.max(0,tonumber(it.price) or 0),
              minWave=tonumber(it.minWave) or 0,icon=it.icon,ord=#per[ti]}
     per[ti][#per[ti]+1]=e
     sig[#sig+1]=it.kind..':'..tostring(it.id)..':'..e.price..':'..e.minWave
    end
   end
  end
  local tabs={}
  for i,t in ipairs(TABS) do
   local l=per[i]
   if #l>0 then
    table.sort(l,function(a,b) local ka,kb=t.kinds[a.kind],t.kinds[b.kind] if ka~=kb then return ka<kb end
     if a.minWave~=b.minWave then return a.minWave<b.minWave end if a.price~=b.price then return a.price<b.price end return a.ord<b.ord end)
    local name=t.name
    if t.key=='streaks' then local ks,pk=false,false for _,e in ipairs(l) do if e.kind=='perk' then pk=true else ks=true end end
     name=(ks and pk) and 'KILLSTREAKS / PERKS' or (pk and 'PERKS' or 'KILLSTREAKS') end
    tabs[#tabs+1]={key=t.key,name=name,items=l}
   end
  end
  st.tabs=tabs st.catSig=table.concat(sig,'|') st.catAt=st.n
 end

 ---------------------------------------------------------------------------------------------- icons
 local function iconFor(it)
  if not S.icons then return nil end
  st.icon=st.icon or {}
  local key=it.kind..':'..tostring(it.id)
  local m=st.icon[key]
  if m==nil then
   m=it.icon
   if not m and it.kind=='weapon' and rawget(_G,'WEAPON') then
    m=get(function() return WEAPON.GetProgressionImage(it.id) end)
    if type(m)~='string' or m=='' or m=='ui_shared_transparent' or m=='white' then m=get(function() return WEAPON.GetImage(it.id) end) end
   elseif not m and it.kind=='equipment' and rawget(_G,'EQUIPMENT') then m=get(function() return EQUIPMENT.GetImage(it.id) end)
   elseif not m and it.kind=='killstreak' and rawget(_G,'STREAK') then
    local b=get(function() return STREAK.GetBundleByRef(it.id) end) if b then m=get(function() return STREAK.GetIcon(b) end) end
   elseif not m and it.kind=='perk' and rawget(_G,'PERK') then m=get(function() return PERK.GetIconByRef(it.id) end) end
   if type(m)~='string' or m=='' or m=='white' or m=='ui_shared_transparent' then m=false end
   st.icon[key]=m
  end
  return m or nil
 end

 ---------------------------------------------------------------------------------------------- widgets (wzmGraphics style)
 local function F() return FONTS.GetFont(FONTS.PrimaryBold.File) end
 local function pos(e,x,y,w,h) e:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,x*_1080p,(x+w)*_1080p,y*_1080p,(y+h)*_1080p) end
 local function R(p,x,y,w,h,c,a) local e=LUI.UIImage.new();pos(e,x,y,w,h);e:SetRGBFromInt(c);e:SetAlpha(a or 1);p:addElement(e);return e end
 local function T(p,v,x,y,w,h,s,left,c) local e=LUI.UIText.new();pos(e,x,y,w,h);e:SetFont(F());e:SetFontSize(s*_1080p)
  e:SetAlignment(left and LUI.Alignment.Left or LUI.Alignment.Center);e:setText(v or '');if c then e:SetRGBFromInt(c) end;p:addElement(e);return e end
 local function I(p,mat,x,y,w,h)
  local e=LUI.UIImage.new();pos(e,x,y,w,h);e:SetAlpha(0);p:addElement(e)
  if type(rawget(_G,'RegisterMaterial'))=='function' and type(mat)=='string' and mat~='' and pcall(function() e:setImage(RegisterMaterial(mat)) end) then e:SetAlpha(1) end
  return e
 end
 local function H(p,id,x,y,w,h,act) local e=LUI.UIButton.new();e.id=id;pos(e,x,y,w,h)
  -- in a match LUI gets no mouse input on the HUD root: the runtime reports the clicks (S.click), hit-tested here
  if p==st.o or p==st.building then st.hits=st.hits or {} st.hits[#st.hits+1]={x=x,y=y,w=w,h=h,act=act,id=id} end
  e:registerEventHandler('button_action',function() pcall(act);return true end)
  e:registerEventHandler('button_action_disable',function() pcall(act);return true end)
  p:addElement(e);return e end
 -- cached setters: no engine call when nothing changed (the tick stays cheap)
 local function setT(e,v) v=v or '' if e and e._shT~=v then e._shT=v;pcall(function() e:setText(v) end) end end
 local function setC(e,c) if e and e._shC~=c then e._shC=c;pcall(function() e:SetRGBFromInt(c) end) end end
 local function setA(e,a) if e and e._shA~=a then e._shA=a;pcall(function() e:SetAlpha(a) end) end end
 local function kill(e) if e then pcall(function() e:RemoveFromParent() end) end end

 ---------------------------------------------------------------------------------------------- page
 local buy,move,switchTab
 local function curTab() return st.tabs and st.tabs[st.tab] end
 local function clampFocus()
  local t=curTab() local n=t and #t.items or 0
  st.idx=math.max(1,math.min(st.idx or 1,math.max(1,n)))
  local row=math.floor((st.idx-1)/COLS)
  if row<st.top then st.top=row elseif row>st.top+ROWS-1 then st.top=row-ROWS+1 end
  local rows=math.ceil(n/COLS)
  st.top=math.max(0,math.min(st.top,math.max(0,rows-ROWS)))
 end
 local function build()
  st.rebuild=false
  kill(st.o) st.o=nil st.W=nil
  local host=st.root if not host then return end
  if not st.tabs then local W=api() if W then loadCatalog(W) end end
  st.tabs=st.tabs or {}
  st.tab=math.max(1,math.min(st.tab or 1,math.max(1,#st.tabs)))
  clampFocus()
  local o=LUI.UIElement.new();o.id='WZMSurvivalShop';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
  st.hits={} st.building=o
  local W={cards={}}
  R(o,-1200,-540,2400,1080,0,0.8)
  H(o,'WZMShopBg',-1200,-540,2400,1080,function() end)   -- takes clicks that miss the cards (nothing under the page reacts)
  -- header: title, wave / phase, cash
  T(o,'SURVIVAL SHOP',-930,-505,700,50,44,true,WHT)
  W.wave=T(o,'',260,-500,330,40,34,true,WHT)
  W.cash=T(o,'',600,-505,330,50,44,true,ACC)
  W.phase=T(o,'',260,-455,670,28,22,true,GRY)
  -- category tabs (LB / RB)
  for i,t in ipairs(st.tabs) do
   local x=-930+(i-1)*330 local sel=(i==st.tab)
   T(o,t.name,x,-420,320,36,28,true,sel and WHT or GRY)
   if sel then R(o,x,-380,140,4,ACC,1) end
   local ii=i H(o,'WZMShopTab'..i,x,-428,320,56,function() switchTab(ii) end)
  end
  if #st.tabs>0 then T(o,'LB',-990,-418,50,32,20,false,GRY) T(o,'RB',-930+#st.tabs*330-20,-418,50,32,20,false,GRY) end
  R(o,-930,-360,1860,2,EDGE,1)
  -- the item cards of this category: 4 x 3, scrolling by rows
  local t=curTab() local items=t and t.items or {}
  if #items==0 then T(o,'NOTHING FOR SALE RIGHT NOW',-930,-200,1860,40,32,false,GRY) end
  for k=1,COLS*ROWS do
   local i=st.top*COLS+k local it=items[i]
   if it then
    local c=(k-1)%COLS local r=math.floor((k-1)/COLS)
    local x=X0+c*(CW+GAP) local y=Y0+r*(CH+GAP)
    local cd={i=i,it=it}
    cd.edge=R(o,x-3,y-3,CW+6,CH+6,EDGE,1)
    R(o,x,y,CW,CH,PNL,1)
    local img=iconFor(it) if img then I(o,img,x+CW-210,y+14,196,76) end
    T(o,it.name,x+16,y+12,CW-32,32,26,true,WHT)
    T(o,KINDLABEL[it.kind] or string.upper(it.kind),x+16,y+48,CW-32,22,18,true,GRY)
    R(o,x,y+CH-52,CW,52,0,0.75)
    cd.price=T(o,money(it.price),x+16,y+CH-44,CW-32,36,30,true,ACC)
    cd.lockBg=R(o,x,y,CW,CH,0,0)
    cd.lock=T(o,'',x,y+CH/2-38,CW,40,30,false,WHT)
    local ii=i H(o,'WZMShopCard'..k,x,y,CW,CH,function()
     -- the mouse: the first click selects, a click on the selected card buys (as the in-match loadout row)
     if st.idx==ii then buy() else st.idx=ii;st.focusDirty=true end end)
    W.cards[#W.cards+1]=cd
   end
  end
  local rows=math.ceil(#items/COLS)
  if st.top>0 then H(o,'WZMShopUp',890,Y0,40,CH,function() st.top=st.top-1;st.idx=math.min(st.idx,(st.top+ROWS)*COLS);st.rebuild=true end) T(o,'^',890,Y0+CH/2-20,40,40,36,false,WHT) end
  if st.top+ROWS<rows then local yb=Y0+(ROWS-1)*(CH+GAP) H(o,'WZMShopDown',890,yb,40,CH,function() st.top=st.top+1;st.idx=math.max(st.idx,st.top*COLS+1);st.rebuild=true end) T(o,'v',890,yb+CH/2-20,40,40,36,false,WHT) end
  -- the selected item, the last purchase's message, CLOSE
  W.detail=T(o,'',-930,236,1300,34,26,true,WHT)
  W.toast=T(o,'',-930,290,1300,40,32,true,ACC)
  local cb=H(o,'WZMShopClose',650,380,280,64,function() S.close() end)
  local cf=LUI.UIImage.new();cf:SetAnchorsAndPosition(0,0,0,0,0,0,0,0);cf:SetRGBFromInt(PNL);cb:addElement(cf)
  local ct=LUI.UIText.new();ct:SetAnchorsAndPosition(0,0,0.5,0.5,0,0,-14*_1080p,14*_1080p);ct:SetFont(F());ct:SetFontSize(28*_1080p)
  ct:SetAlignment(LUI.Alignment.Center);ct:setText('CLOSE');cb:addElement(ct)
  R(o,-1200,488,2400,52,DRK,0.9)
  T(o,'A / CLICK  BUY        D-PAD  SELECT        LB / RB  CATEGORY        B / ESC  CLOSE        CONTROLLER: HOLD VIEW FOR MENU CONTROL',-900,500,1800,28,22,true,14540253)
  -- the game's LUI input events, while the page is up (keyboard / controller, if the engine sends them to the HUD)
  o:registerEventHandler('gamepad_button',function(el,ev) return S._luiButton(ev,true) end)
  o:registerEventHandler('keydown',function(el,ev) return S._luiKey(ev,true) end)
  W.root=o st.W=W st.o=o st.focusDirty=true st.lastIdx=nil
  local ok=pcall(function() host:addElement(o) end)
  if not ok then st.o=nil st.W=nil log('could not add the page to the HUD root') end
 end

 -- per tick: header, prices (affordable / locked), focus frame, toast. Only changed values touch the engine.
 local function update(s)
  local W=st.W if not W then return end
  setT(W.wave,s.phase=='intermission' and ('NEXT: WAVE '..(s.wave+1)) or ('WAVE '..s.wave))
  setT(W.cash,money(s.cash))
  local ph
  if s.phase=='intermission' then local l=math.max(0,math.floor(s.left or 0)) ph=string.format('INTERMISSION  %d:%02d',math.floor(l/60),l%60)
  elseif s.phase=='over' then ph='GAME OVER'
  else ph='WAVE IN PROGRESS'..(s.killsLeft and ('  -  '..s.killsLeft..' ENEMIES LEFT') or '') end
  if s.lives then ph=ph..'  -  LIVES '..s.lives end
  setT(W.phase,ph)
  for _,cd in ipairs(W.cards) do
   local it=cd.it
   local locked=it.minWave>s.unlock
   local poor=s.cash<it.price
   setC(cd.price,(locked or poor) and GRY or ACC)
   setA(cd.lockBg,locked and 0.65 or (poor and 0.35 or 0))
   setT(cd.lock,locked and ('WAVE '..it.minWave) or '')
   setC(cd.edge,cd.i==st.idx and WHT or EDGE)
  end
  local t=curTab() local it=t and t.items[st.idx]
  if it then
   local why=(it.minWave>s.unlock and ('UNLOCKS AT WAVE '..it.minWave)) or (s.cash<it.price and 'NOT ENOUGH CASH') or 'A / CLICK TO BUY'
   setT(W.detail,it.name..'   '..money(it.price)..'   -   '..why)
  else setT(W.detail,'') end
  if st.toast and st.n<=st.toast.untilN then setT(W.toast,st.toast.text) setC(W.toast,st.toast.c)
  else setT(W.toast,'') end
  st.focusDirty=false
 end
 local function toast(text,c) st.toast={text=text,c=c or ACC,untilN=st.n+12} end

 ---------------------------------------------------------------------------------------------- actions
 function switchTab(i)
  local n=st.tabs and #st.tabs or 0 if n==0 then return end
  i=((i-1)%n)+1
  if i~=st.tab then st.tab=i st.idx=1 st.top=0 st.rebuild=true end
 end
 function move(dx,dy)
  local t=curTab() local n=t and #t.items or 0 if n==0 then return end
  local i=st.idx
  if dx~=0 then local c=(i-1)%COLS+dx if c>=0 and c<COLS then i=i+dx end
  else i=i+dy*COLS end
  if i<1 or i>n then
   if dy>0 and math.ceil(i/COLS)<=math.ceil(n/COLS) then i=n else return end   -- down into a short last row
  end
  local oldTop=st.top st.idx=i clampFocus()
  if st.top~=oldTop then st.rebuild=true else st.focusDirty=true end
 end
 -- spend then give (refund when give fails and refund() exists); without refund(): give first, then spend, so a
 -- failed give never costs cash. canGive(kind,id) (optional) is asked before anything.
 function buy()
  local W=api() local t=curTab() local it=t and t.items[st.idx]
  if not W or not it then return end
  local s=readState(W)
  if it.minWave>s.unlock then toast('UNLOCKS AT WAVE '..it.minWave,RED) return end
  if s.cash<it.price then toast('NOT ENOUGH CASH',RED) return end
  if type(W.canGive)=='function' then local ok,can,why=pcall(W.canGive,it.kind,it.id)
   if ok and can==false then
    log('canGive '..it.kind..' '..tostring(it.id)..' = false '..tostring(why))
    if why=='unsupported' then st.unsupported[it.kind]=true loadCatalog(W) st.rebuild=true end
    toast(type(why)=='string' and why~='' and why~='unsupported' and string.upper(why) or 'NOT AVAILABLE',RED) return end end
  if type(W.spend)~='function' or type(W.give)~='function' then toast('NOT AVAILABLE',RED) return end
  local okG,got,err
  if type(W.refund)=='function' then
   local okS,spent=pcall(W.spend,it.price)
   if not okS or not spent then toast('NOT ENOUGH CASH',RED) return end
   okG,got,err=pcall(W.give,it.kind,it.id)
   if not okG or not got then pcall(W.refund,it.price) end
  else
   okG,got,err=pcall(W.give,it.kind,it.id)
   if okG and got then local okS,spent=pcall(W.spend,it.price)
    if not okS or not spent then log('give '..it.kind..' '..tostring(it.id)..' worked but spend('..it.price..') failed') end end
  end
  -- true may only mean "queued" (wzmSurvival.lua: the give runs on the server frame); a later 'give' event with
  -- ok=false (price refunded by the waves side) replaces this toast
  if okG and got then toast('PURCHASED: '..it.name,ACC) log('bought '..it.kind..' '..tostring(it.id)..' for '..it.price) return end
  if not okG then err=got end
  log('give '..it.kind..' '..tostring(it.id)..' failed: '..tostring(err))
  toast('NOT AVAILABLE',RED)
  if err=='unsupported' then st.unsupported[it.kind]=true loadCatalog(W) st.rebuild=true end
 end

 ---------------------------------------------------------------------------------------------- input
 -- one press from any source: U D < > A B L R (l r = triggers) S (start)
 local function press(k)
  if not st.open then return false end
  if k=='B' or k=='S' then S.close() return true end
  if k=='A' then buy() return true end
  if k=='L' or k=='l' then switchTab(st.tab-1) return true end
  if k=='R' or k=='r' then switchTab(st.tab+1) return true end
  if k=='U' then move(0,-1) return true end
  if k=='D' then move(0,1) return true end
  if k=='<' then move(-1,0) return true end
  if k=='>' then move(1,0) return true end
  return false
 end
 S._press=press
 local LUIBTN={up='U',down='D',left='<',right='>',primary='A',secondary='B',shoulderl='L',shoulderr='R',start='S',
               button_a='A',button_b='B',lb='L',rb='R',dpad_up='U',dpad_down='D',dpad_left='<',dpad_right='>'}
 -- LUI gamepad_button: the toggle button while closed (from the listener on the HUD root), navigation while open
 -- (only when pad_nav presses are not arriving, so nothing counts twice)
 function S._luiButton(ev,fromPage)
  if type(ev)~='table' or ev.down==false then return false end
  local b=string.lower(tostring(ev.button or ''))
  if not st.open then
   if b==string.lower(S.padToggle or '') and not fromPage then S.open() return true end
   return false
  end
  if st.padNavSeen then return false end
  local k=LUIBTN[b] if k then return press(k) end
  return false
 end
 function S._luiKey(ev,fromPage)
  if type(ev)~='table' then return false end
  local key=string.upper(tostring(ev.key or ev.keyName or ''))
  if key==string.upper(S.toggleKey or '') then if st.open then S.close() else S.open() end return true end
  if not st.open then return false end
  local K={ESCAPE='B',ESC='B',ENTER='A',RETURN='A',SPACE='A',UPARROW='U',DOWNARROW='D',LEFTARROW='<',RIGHTARROW='>',UP='U',DOWN='D',LEFT='<',RIGHT='>',Q='L',E='R'}
  local k=K[key] if k then return press(k) end
  return false
 end
 -- an invisible element on the HUD root that hears the toggle button while the shop is closed
 local function ensureListener()
  if st.keys and st.keysRoot==st.root then return end
  st.keys=nil
  local ok=pcall(function()
   local e=LUI.UIElement.new();e.id='WZMShopKeys';e:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
   e:registerEventHandler('gamepad_button',function(el,ev) if st.open then return false end return S._luiButton(ev,false) end)
   e:registerEventHandler('keydown',function(el,ev) if st.open then return false end return S._luiKey(ev,false) end)
   st.root:addElement(e) st.keys=e
  end)
  st.keysRoot=st.root
  if not ok then log('no key listener on the HUD root') end
 end

 ---------------------------------------------------------------------------------------------- wzmGraphics hooks
 -- menu_open / pad_nav / log lines go out through wzmGraphics.lua's tick result (the native side reads only that).
 --  * G.navRoot answers with the shop page as kind 'il' (the in-match kind for which G.navTick turns pad_nav on), and
 --    G.navEvent hands its presses to the shop first.
 --  * G.tick's result: while the shop is open, menu_open=0 is dropped and menu_open=1 is sent (G.menuOpen kept at 1,
 --    so G.tick itself sends menu_open=0 again once the shop is closed and no game menu is on top).
 local function hookGfx()
  if not S.hookGfx then return end
  local G=gfx() if not G then return end
  if type(G.navRoot)=='function' and G.navRoot~=st.navRootWrap then
   local prev=G.navRoot
   st.navRootWrap=function(...) if st.open and st.o then return st.o,'il' end return prev(...) end
   G.navRoot=st.navRootWrap
  end
  if type(G.navEvent)=='function' and G.navEvent~=st.navEventWrap then
   local prev=G.navEvent
   st.navEventWrap=function(k,...) if st.open and st.o then st.padNavSeen=true G.navShown=true press(k) return end return prev(k,...) end
   G.navEvent=st.navEventWrap
  end
  if type(G.tick)=='function' and G.tick~=st.tickWrap then
   local prev=G.tick
   st.tickWrap=function(...)
    local out=prev(...)
    if type(out)~='string' then out='' end
    local lines={}
    for l in (out..'\n'):gmatch('([^\n]*)\n') do
     if l~='' and not (st.open and l=='set:menu_open=0') then lines[#lines+1]=l end
    end
    if st.open then lines[#lines+1]='set:menu_open=1' G.menuOpen=1 end
    -- clicks must not become touches of the game's HUD under the page (they come back as S.click)
    local tb=st.open and 1 or 0
    if tb~=st.tbSent or (tb==1 and st.n%10==0) then st.tbSent=tb lines[#lines+1]='set:touch_block='..tb end
    for _,l in ipairs(st.log) do lines[#lines+1]=l end
    st.log={}
    return table.concat(lines,'\n')
   end
   G.tick=st.tickWrap
  end
 end

 ---------------------------------------------------------------------------------------------- pause menu button
 local function pauseButton(top,W)
  if not S.pauseButton or not top or not top.menu then return end
  local name=string.lower(tostring(top.name or ''))
  local hit=false for _,p in ipairs(S.pauseMenuMatch or {}) do if name:find(p,1,true) then hit=true end end
  if not hit or st.pauseFor==top.menu then return end
  st.pauseFor=top.menu
  local menu=top.menu
  pcall(function()
   local x,y,w,h=-300,400,600,70
   local b=H(menu,'WZMShopPauseButton',x,y,w,h,function()
    pcall(LUI.FlowManager.RequestLeaveMenu,menu) st.openNext=true end)
   local f=LUI.UIImage.new();f:SetAnchorsAndPosition(0,0,0,0,0,0,0,0);f:SetRGBFromInt(ACC);b:addElement(f)
   local t=LUI.UIText.new();t:SetAnchorsAndPosition(0,0,0.5,0.5,0,0,-14*_1080p,14*_1080p);t:SetFont(F());t:SetFontSize(28*_1080p)
   t:SetAlignment(LUI.Alignment.Center);t:setText('SURVIVAL SHOP');t:SetRGBFromInt(DRK);b:addElement(t)
  end)
  log('SURVIVAL SHOP button added to '..tostring(top.name))
 end

 ---------------------------------------------------------------------------------------------- intermission prompt
 local function prompt(show,s)
  if show and not st.prompt and st.root then
   pcall(function()
    local e=LUI.UIElement.new();e.id='WZMShopPrompt';e:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
    -- lower third: wzmSurvival.lua's own HUD line (top) and wave banners (y -300..-185) stay clear
    R(e,-300,300,600,64,0,0.7) R(e,-300,300,600,4,ACC,1)
    e.t=T(e,'',-300,312,600,40,30,false,WHT)
    st.root:addElement(e) st.prompt=e
   end)
  end
  if st.prompt then
   setA(st.prompt,show and 1 or 0)
   if show then local l=math.max(0,math.floor(s.left or 0)) setT(st.prompt.t,string.format('%s     %d:%02d',S.promptText or '',math.floor(l/60),l%60)) end
  end
 end

 ---------------------------------------------------------------------------------------------- events
 local function subscribe(W)
  if st.subTo==W or type(W.onEvent)~='function' then return end
  st.subTo=W
  pcall(W.onEvent,function(a,...)
   local n=type(a)=='table' and (a.name or a.event) or a
   if n=='game_over' then S.close() st.over=true
   elseif n=='wave_end' then st.catAt=-1000 if S.autoOpen then st.openNext=true end
   elseif n=='wave_start' then st.catAt=-1000
   elseif n=='give' then   -- result of a queued give (wzmSurvival.lua): {kind,id,ok,msg}; on failure the price was refunded
    local d=select(1,...)
    if type(d)=='table' and d.ok==false then
     local nm=tostring(d.id or '') for _,t in ipairs(st.tabs or {}) do for _,it in ipairs(t.items) do if it.kind==d.kind and it.id==d.id then nm=it.name end end end
     toast(nm..': NOT AVAILABLE - REFUNDED',RED) log('give failed later: '..tostring(d.kind)..' '..tostring(d.id)..' '..tostring(d.msg))
    end
   end
  end)
 end

 ---------------------------------------------------------------------------------------------- public
 function S.isOpen() return st.open and true or false end
 -- a mouse click reported by the runtime (x, y = 0..1 of the window, ar = width / height): the topmost shop button
 -- under it acts (later buttons are drawn on top; the full-screen background is the first one)
 function S.click(x,y,ar)
  if not st.open or not st.hits then return false end
  x=tonumber(x) y=tonumber(y) ar=tonumber(ar) or 16/9 if not x or not y then return false end
  local px,py=(x-0.5)*1080*ar,(y-0.5)*1080
  for i=#st.hits,1,-1 do local b=st.hits[i]
   if px>=b.x and px<=b.x+b.w and py>=b.y and py<=b.y+b.h then
    if b.id~='WZMShopBg' then log('click '..tostring(b.id)) end
    pcall(b.act) return true end
  end
  return false
 end
 function S.open()
  if st.open then return true end
  local W=api() if not W then return false end
  if type(W.active)=='function' and not get(W.active) then return false end
  -- buy stations (wzmSurvival.lua): every route (key, pad, pause-menu button, auto-open) opens only at a station
  if type(W.shopAllowed)=='function' and not get(W.shopAllowed) then log('open refused: not at a buy station') return false end
  st.open=true st.rebuild=true st.toast=nil st.padNavSeen=false
  loadCatalog(W)
  if st.root and uiReady() then local ok,err=pcall(build) if not ok then log('build error '..tostring(err)) end end
  log('open')
  return true
 end
 function S.close()
  if not st.open and not st.o then return end
  st.open=false kill(st.o) st.o=nil st.W=nil
  log('close')
 end
 function S.toggle() if st.open then S.close() else S.open() end end
 function S.tick(root)
  st.n=st.n+1
  if not uiReady() then return end
  pcall(hookGfx)
  local W,isMock=api()
  if not W then if st.open then S.close() end prompt(false) return end
  if isMock then W.step() end
  subscribe(W)
  if type(W.active)=='function' and not get(W.active) then if st.open then S.close() end prompt(false) return end
  root=root or rawget(LUI,'primaryRoot')
  if root~=st.root then
   -- a new HUD root (the HUD was rebuilt): our widgets went with the old one
   kill(st.o) kill(st.keys) kill(st.prompt) st.o=nil st.W=nil st.keys=nil st.prompt=nil
   st.root=root if st.open then st.rebuild=true end
  end
  if not st.root then return end
  ensureListener()
  local s=readState(W)
  local top=topMenu() local name=top and top.name
  if inMatch() then pauseButton(top,W) end
  -- a game menu on top (pause, loadout, scoreboard ...) takes over: the shop goes
  if name~=nil and st.open then S.close() end
  if s.phase=='over' then if st.open then S.close() end prompt(false) return end
  if s.phase~=st.lastPhase then
   if s.phase=='intermission' and S.autoOpen then st.openNext=true end
   st.lastPhase=s.phase
  end
  if st.openNext and name==nil then st.openNext=nil S.open() end
  local atStation=type(W.shopAllowed)~='function' or get(W.shopAllowed)
  prompt(s.phase=='intermission' and not st.open and name==nil and atStation,s)
  if st.open then
   if st.n-(st.catAt or 0)>=25 then local sig=st.catSig loadCatalog(W) if st.catSig~=sig then st.rebuild=true end end
   if not st.o or st.rebuild then local ok,err=pcall(build) if not ok then log('build error '..tostring(err)) S.close() return end end
   local ok,err=pcall(update,s) if not ok and st.updErr~=tostring(err) then st.updErr=tostring(err) log('update error '..tostring(err)) end
  end
  -- no wzmGraphics (standalone): the log lines are dropped after a while
  if not gfx() and #st.log>50 then st.log={} end
 end
end
return rawget(_G,'WZMShop')
