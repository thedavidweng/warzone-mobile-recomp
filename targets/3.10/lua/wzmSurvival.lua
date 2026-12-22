-- wzmSurvival.lua - SURVIVAL mode for the offline PC port ([survival]): waves of enemy bots, cash, a shop (wzmShop.lua).
-- Global WZMSurvival. Loaded into every new Lua state by runtime/lab_offline.c (embedded via tools/gen_lab_lua.py, like
-- wzmGraphics.lua) and ticked from ProjectWZMGfx.tick (wzmGraphics.lua, marked [survival]) about 5 times a second.
--
-- How it works (survival/FINDINGS.md): bots can't be added or removed in a running match, so a Survival match is a Team
-- Deathmatch (no time / score limit) of the player's team (0 bots; LAN players allowed) against all enemy bots chosen at
-- the start. The native side (lab_offline.c, "surv:" commands) "parks" the bots a wave does not use (held out of the map,
-- no damage to / from them) and releases up to `cap` of them; it counts kills (an enemy bot that dies within 5 s of a hit
-- by a human) and human deaths, scales the damage per wave and runs the shop's gives on the server frame.
--   wave n: kill quota QUOTA(n), at most CAP(n) bots fighting at once, bot damage to players and player damage to bots
--   scaled; then INTERMISSION seconds of rest (all bots parked, no damage) with the shop; game over when the team has
--   used up its lives (LIVES deaths), then the match is left after a short GAME OVER screen.
-- Shop contract: active() state() cash() spend(n) refund(n) canGive(kind,id) give(kind,id) catalog() onEvent(fn).
local S=rawget(_G,'WZMSurvival')
if type(S)~='table' then S={} rawset(_G,'WZMSurvival',S) end
S.v=3
-- tuning ---------------------------------------------------------------------------------------------------------------
S.START_CASH=S.START_CASH or 500
S.LIVES=S.LIVES or 3                 -- team lives (deaths of any player on the team)
S.FIRST_REST=S.FIRST_REST or 15      -- seconds before wave 1
S.INTERMISSION=S.INTERMISSION or 30  -- seconds between waves
S.GAMEOVER_LEAVE=S.GAMEOVER_LEAVE or 15  -- seconds on the GAME OVER screen before the match is left (0 = stay)
function S.QUOTA(n) return math.min(60,4+3*n) end
function S.CAP(n,bots) return math.max(1,math.min(bots>0 and bots or 6,1+n)) end
function S.KILL_CASH(n) return 100+10*(n-1) end
function S.WAVE_BONUS(n) return 250*n end
function S.MUL_TO_PLAYER(n) return math.min(250,50+10*n) end              -- percent of the bots' damage to players
function S.MUL_TO_BOTS(n) return math.floor(10000/(100+12*(n-1))) end     -- percent of the players' damage to bots
-- catalog candidates: checked on the server at match start ("resolve"); only those that exist on this map are offered
S.CANDIDATES={
 {kind='weapon',id='jup_cp24_pi_glima21_mp',name='GS45 PISTOL',price=250,minWave=1},
 {kind='weapon',id='jup_jp14_pi_rsierra12_mp',name='RENETTI',price=400,minWave=1},
 {kind='weapon',id='jup_jp07_sm_uzulup_mp',name='WSP SWARM',price=750,minWave=1},
 {kind='weapon',id='jup_jp04_sm_umike_mp',name='STRIKER SMG',price=900,minWave=2},
 {kind='weapon',id='jup_cp01_sh_aromeo410_mp',name='RIVETER SHOTGUN',price=900,minWave=2},
 {kind='weapon',id='jup_jp02_ar_bromeo805_mp',name='BAS-B AR',price=1200,minWave=3},
 {kind='weapon',id='jup_cp08_br_xmike5_mp',name='MCW BATTLE RIFLE',price=1250,minWave=3},
 {kind='weapon',id='jup_jp19_ar_acharlie_mp',name='HOLGER 556',price=1400,minWave=4},
 {kind='weapon',id='jup_jp17_sn_hsierra_mp',name='KATT-AMR SNIPER',price=1500,minWave=4},
 {kind='weapon',id='jup_jp01_lm_mgolf36_mp',name='HOLGER LMG',price=1600,minWave=5},
 {kind='weapon',id='iw9_la_gromeo_mp',name='RGL-80 LAUNCHER',price=2000,minWave=5},
 {kind='weapon',id='iw9_la_rpapa7_mp',name='RPG-7',price=2500,minWave=6},
 {kind='equipment',id='frag_grenade_mp',name='FRAG GRENADE',price=200,minWave=1},
 {kind='equipment',id='semtex_mp',name='SEMTEX',price=250,minWave=1},
 {kind='equipment',id='molotov_mp',name='MOLOTOV',price=250,minWave=2},
 {kind='equipment',id='thermite_mp',name='THERMITE',price=300,minWave=2},
 {kind='equipment',id='claymore_mp',name='CLAYMORE',price=350,minWave=3},
 {kind='equipment',id='c4_mp',name='C4',price=400,minWave=3},
 {kind='equipment',id='concussion_grenade_mp',name='STUN GRENADE',price=150,minWave=1},
 {kind='equipment',id='flash_grenade_mp',name='FLASH GRENADE',price=150,minWave=1},
}
-- equipment item -> the equipment ref the HUD data shows (DataSources.inGame.player.primaryEquipment / secondaryEquipment)
S.EQUIP_REF={frag_grenade_mp='equip_frag',semtex_mp='equip_semtex',molotov_mp='equip_molotov',thermite_mp='equip_thermite',
 claymore_mp='equip_claymore',c4_mp='equip_c4',concussion_grenade_mp='equip_concussion',flash_grenade_mp='equip_flash'}
S.FIXED={
 {kind='ammo',id='refill',name='AMMO REFILL',price=150,minWave=1},
 {kind='health',id='full',name='FULL HEALTH',price=200,minWave=1},
}
S.UNSUPPORTED={armor=true,killstreak=true,perk=true,equipment=true}
-- weapons (v3): the shop offers the guns some client carries on this map (native "loaded" list, granted with the carried
-- descriptor = same attachments); names / prices from CANDIDATES when the id matches, else by weapon class
S.CLASS_INFO=S.CLASS_INFO or {[1]={'ASSAULT RIFLE',1200,2},[2]={'SNIPER RIFLE',1500,3},[3]={'LMG',1600,4},[4]={'SMG',800,1},
 [5]={'SHOTGUN',900,1},[6]={'PISTOL',300,1},[8]={'LAUNCHER',2000,4}}   -- no way found to grant these (FINDINGS.md)
-- equipment: the weapon ammo calls do not change a lethal's / tactical's charges (numCharges stays, 2026-12-02 test);
-- the code path stays (canGive / charge check / refund) for when a way is found
-- weapon: granting one with both slots full (every MP loadout) crashed the server (2026-12-02 test); equipment only
-- refills the lethal / tactical the player carries (lab_offline.c sv_give)
-- dev: WZMSurvival.DEV_WEAPONS=true (console, before the match) offers weapons through the untested drop-and-swap path
S.DEV_WEAPONS=S.DEV_WEAPONS or false
-- v3: weapons dropped by a purchase vanish after DROP_TTL seconds (0 = the engine's count limit only); every spawn gets
-- one random pistol from PISTOLS and no loadout guns (PISTOL_SPAWN)
if S.DROP_TTL==nil then S.DROP_TTL=45 end
if S.PISTOL_SPAWN==nil then S.PISTOL_SPAWN=true end
-- buy stations: the shop opens only within STATION_RADIUS (game units, 1 unit = 1 inch) of a station, with the shop key
-- (keyboard B / d-pad down). STATIONS[map] = list of {x,y,z}; a map without an entry gets one station where the player
-- first spawned in the match (fallback). There is no physical model: the HUD shows the distance and direction.
S.STATION_RADIUS=S.STATION_RADIUS or 160
-- one station at each team's spawn area (the engine puts the host on either team at random); positions read in the game
-- (player / bot spawn points, so on open ground)
S.STATIONS=S.STATIONS or {
 mp_mgl_slaughterhouse={{-1462,-400,7},{1100,200,8}},   -- Meat (2026-12-02: spawns -1462 -514 / -1471 -281 and 1056..1136 104..328)
 mp_mgl_rust={{176,-168,-232},{1650,1400,-225}},          -- Rust (spawns 176 -168 and 1496..1743 1120..1704)
 mp_mgl_hardhat={{2112,-1440,303},{30,1050,376}},         -- Hardhat (spawns 1792..2152 -1600..-1344 and -184..112 944..1152)
}
S.PISTOLS=S.PISTOLS or {'iw9_pi_golf17_mp','iw9_pi_golf18_mp','iw9_pi_swhiskey_mp','iw9_pi_papa220_mp','iw9_pi_decho_mp'}
local function unsup(k) if k=='weapon' and S.DEV_WEAPONS then return false end return S.UNSUPPORTED[k] end
-- state ----------------------------------------------------------------------------------------------------------------
local st=S._st or {}
S._st=st
st.listeners=st.listeners or {}
local function emit(ev,data) for _,fn in ipairs(st.listeners) do pcall(fn,ev,data) end end
local function out(l) st.out=st.out or {} st.out[#st.out+1]=l end
local function log(l) out('log:survival: '..l) end
local function now() local ok,t=pcall(os.time) return ok and t or (st.clock or 0) end   -- seconds
local function inGame() local ig=false pcall(function() ig=CONDITIONS.InGame() and true or false end) return ig end
local function ds(f) local ok,v=pcall(f) if ok then return v end end
-- DataSources.inGame.player.<f>:GetValue(0) without raising an error when a field is missing (before the spawn)
local function pget(f)
 local d=rawget(_G,'DataSources') if type(d)~='table' then return nil end
 local ig=rawget(d,'inGame') or ds(function() return d.inGame end) if not ig then return nil end
 local p=ds(function() return ig.player end) if not p then return nil end
 local m=ds(function() return p[f] end) if not m then return nil end
 return ds(function() return m:GetValue(0) end)
end
local function fmtCash(n) local s=tostring(math.floor(n)) local r=s:reverse():gsub('(%d%d%d)','%1,'):reverse() if r:sub(1,1)==',' then r=r:sub(2) end return '$'..r end
local function resetMatch()
 st.wave=0 st.phase='intermission' st.restUntil=nil st.spawned=false st.cash=S.START_CASH st.kills0=0 st.lastK=nil
 st.killsLeft=S.QUOTA(1) st.deaths=0 st.lives=S.LIVES st.seq=st.seq or (now()%100000)*100 st.pending={} st.verified={} st.resolveTodo={} for _,it in ipairs(S.CANDIDATES) do if it.kind=='weapon' or not unsup(it.kind) then st.resolveTodo[#st.resolveTodo+1]=it.id end end
 st.stations=nil st.firstPos=nil st.lastLeave=nil
 st.wid={} st.loadedStr=nil st.loadedSet=nil
 st.overAt=nil st.banner=nil st.bannerUntil=0 st.sentCap=nil st.sentPhase=nil st.sentMul=nil st.totalKills=0 st.doneRes={} st.lastD=nil st.extraLives=0 st.notServer=nil st.inAt=nil
end
-- API ------------------------------------------------------------------------------------------------------------------
function S.active() return st.on==true end
function S.state()
 return {wave=st.wave or 0,phase=st.phase or 'over',cash=st.cash or 0,killsLeft=math.max(0,st.killsLeft or 0),lives=math.max(0,st.lives or 0),
  intermissionLeft=(st.phase=='intermission' and math.max(0,math.ceil((st.restUntil or (now()+S.FIRST_REST))-now())) or 0),kills=st.totalKills or 0}
end
function S.cash() return st.cash or 0 end
-- dev: a raw native command ("dropttl=45", "pistolspawn=1", "give=<seq> dropheld x" ...)
function S.native(cmd) out('surv:'..tostring(cmd)) return cmd end
-- dev, in a match from the console: WZMSurvival.devWeapons(true) turns the untested weapon path on (native and catalog)
function S.devWeapons(on)
 S.DEV_WEAPONS=on and true or false out('surv:devweapons='..(on and 1 or 0))
 if on and st.on then for _,it in ipairs(S.CANDIDATES) do if it.kind=='weapon' and not (st.verified or {})[it.id] then st.resolveTodo[#st.resolveTodo+1]=it.id end end end
 return S.DEV_WEAPONS
end
function S.spend(n) n=tonumber(n) or 0 if not st.on or n<0 or (st.cash or 0)<n then return false end st.cash=st.cash-n st.lastSpend={n=n,t=now()} emit('cash',st.cash) return true end
function S.refund(n) n=tonumber(n) or 0 if n>0 and st.on then st.cash=(st.cash or 0)+n emit('cash',st.cash) end return true end
function S.onEvent(fn) if type(fn)=='function' then st.listeners[#st.listeners+1]=fn end end
local function findItem(kind,id)
 for _,l in ipairs({S.CANDIDATES,S.FIXED}) do for _,it in ipairs(l) do if it.kind==kind and (id==nil or it.id==id) then return it end end end
end
-- a weapon is offered only when its assets are loaded on this map: some client carries it (native "loaded" list);
-- granting one that is not loaded drops the server (2026-12-02 tests: GS45, iw9 pistols on Meat)
local function isLoaded(id)
 local w=st.wid and st.wid[id] if not w then return false end
 local sv=st.lastSv local l=type(sv)=='table' and sv.loaded or ''
 if st.loadedStr~=l then st.loadedStr=l st.loadedSet={} for n in tostring(l):gmatch('(%d+):%d+') do st.loadedSet[tonumber(n)]=true end end
 return st.loadedSet and st.loadedSet[w] or false
end
S.isLoaded=isLoaded
local function loadedList()
 local sv=st.lastSv local l=type(sv)=='table' and sv.loaded or '' local r={}
 for n,k in tostring(l):gmatch('(%d+):(%d+)') do r[#r+1]={wid=tonumber(n),cls=tonumber(k)} end
 return r
end
function S.catalog()
 local r={}
 st.catInfo={}
 if not unsup('weapon') then
  local byWid={} for _,it in ipairs(S.CANDIDATES) do local w=st.wid and st.wid[it.id] if it.kind=='weapon' and w then byWid[w]=it end end
  local items={}
  for _,e in ipairs(loadedList()) do
   local c=byWid[e.wid] local ci=S.CLASS_INFO[e.cls] or {'WEAPON',1000,2}
   local it={kind='weapon',id='w'..e.wid,name=c and c.name or (ci[1]..' '..e.wid),price=c and c.price or ci[2],minWave=c and c.minWave or ci[3],cls=e.cls}
   items[#items+1]=it st.catInfo[it.id]=it
  end
  table.sort(items,function(a,b) if a.price~=b.price then return a.price<b.price end return a.id<b.id end)
  for _,it in ipairs(items) do r[#r+1]={kind=it.kind,id=it.id,name=it.name,price=it.price,minWave=it.minWave} end
 end
 for _,it in ipairs(S.CANDIDATES) do if it.kind~='weapon' and st.verified and st.verified[it.id] and not unsup(it.kind) then r[#r+1]={kind=it.kind,id=it.id,name=it.name,price=it.price,minWave=it.minWave} end end
 for _,it in ipairs(S.FIXED) do r[#r+1]={kind=it.kind,id=it.id,name=it.name,price=it.price,minWave=it.minWave} end
 return r
end
local equipCharges   -- below (the carried lethal / tactical)
function S.canGive(kind,id)
 if not st.on then return false,'inactive' end
 if st.phase=='over' then return false,'game over' end
 if unsup(kind) then return false,'unsupported' end
 if kind=='weapon' then
  local w=tonumber(tostring(id):match('^w(%d+)$')) local ok=false
  if w then for _,e in ipairs(loadedList()) do if e.wid==w then ok=true end end end
  if not ok then return false,'not on this map' end
 elseif kind=='equipment' then if not (st.verified and st.verified[id]) then return false,'unknown item' end
 elseif kind~='ammo' and kind~='health' then return false,'unsupported' end
 local hp=tonumber(pget('health')) or 0
 if hp<=0 then return false,'not alive' end
 if kind=='health' then local mx=tonumber(pget('maxHealth')) or 100 if hp>=mx then return false,'health is full' end end
 if kind=='equipment' then
  local n,mx=equipCharges(id)
  if n==nil then return false,'not in your loadout' end
  if mx>0 and n>=mx then return false,'already full' end
 end
 return true
end
-- the carried lethal / tactical with this item's ref: charges, max (nil = not carried)
equipCharges=function(id)
 local ref=S.EQUIP_REF[id] if not ref then return nil end
 for _,slot in ipairs({'primaryEquipment','secondaryEquipment'}) do
  local t=ds(function() return DataSources.inGame.player[slot] end)
  if t then
   local r=ds(function() return t.ref:GetValue(0) end)
   if r==ref then return tonumber(ds(function() return t.numCharges:GetValue(0) end)) or 0,tonumber(ds(function() return t.maxCharges:GetValue(0) end)) or 0 end
  end
 end
end
S.equipCharges=equipCharges
-- give() checks what it can at once and queues the rest for the server frame: true = queued. If the server then refuses
-- (e.g. no free weapon slot), the item's catalog price is refunded and a 'give' event with ok=false is sent.
function S.give(kind,id)
 local ok,why=S.canGive(kind,id)
 if not ok then return false,why end
 local arg=id
 if kind=='health' then arg=tostring(tonumber(pget('maxHealth')) or 100) end
 if kind=='ammo' then arg='all' end
 local nk=kind
 if kind=='weapon' then nk='weaponid' arg=tostring(id):match('^w(%d+)$') end
 st.seq=(st.seq or 0)+1
 local it=(kind=='weapon' and st.catInfo and st.catInfo[id]) or findItem(kind,(kind=='weapon' or kind=='equipment') and id or nil)
 st.pending[st.seq]={kind=kind,id=id,price=it and it.price or 0,t=now(),before=(kind=='equipment') and (equipCharges(id)) or nil}
 out('surv:give='..st.seq..' '..nk..' '..arg)
 return true
end
-- native results: "seq:ok|err:message"
S.GIVE_TIMEOUT=S.GIVE_TIMEOUT or 6   -- seconds: a queued give without a native answer is refunded
local function results(sv)
 -- no answer in time (queue reset, not the server, match left ...): refund and tell the shop
 for seq,p in pairs(st.pending) do
  if p.t and now()-p.t>=(p.kind=='resolve' and 20 or S.GIVE_TIMEOUT) then
   st.pending[seq]=nil st.doneRes[seq]=true
   if p.kind=='resolve' then p.tries=(p.tries or 0)+1 if p.tries<3 then st.resolveTodo[#st.resolveTodo+1]=p.id end
   else
    log('give '..p.kind..' '..tostring(p.id)..': no answer, refunded')
    if p.price>0 then S.refund(p.price) end
    emit('give',{kind=p.kind,id=p.id,ok=false,msg='no answer'})
   end
  end
 end
 for i=#(st.checks or {}),1,-1 do local c=st.checks[i] local n=equipCharges(c.p.id)
  if n and n>c.p.before then table.remove(st.checks,i) log('equipment '..c.p.id..' charges '..c.p.before..' -> '..n) emit('give',{kind=c.p.kind,id=c.p.id,ok=true,msg='charges '..n})
  elseif now()>=c.untilT then table.remove(st.checks,i) log('equipment '..c.p.id..': charges did not go up, refunded') if c.p.price>0 then S.refund(c.p.price) end emit('give',{kind=c.p.kind,id=c.p.id,ok=false,msg='no charge added'}) end
 end
 if type(sv)~='table' or type(sv.res)~='table' then return end
 for _,r in ipairs(sv.res) do
  local seq,ok,msg=tostring(r):match('^(%d+):(%a+):(.*)$') seq=tonumber(seq)
  if seq and not st.doneRes[seq] then st.doneRes[seq]=true
   local p=st.pending[seq]
   if p then st.pending[seq]=nil
    if p.kind=='resolve' then if ok=='ok' then st.verified[p.id]=true st.wid=st.wid or {} st.wid[p.id]=tonumber(tostring(msg):match('id (%d+)')) elseif msg=='not alive' or msg=='queue full' then st.resolveTodo[#st.resolveTodo+1]=p.id end
    else
     log('give '..p.kind..' '..tostring(p.id)..': '..ok..' '..msg)
     if ok=='ok' and p.kind=='equipment' and p.before then
      -- the charges must go up (checked for 3 s), else refund
      st.checks=st.checks or {} st.checks[#st.checks+1]={p=p,untilT=now()+3}
     else
      if ok~='ok' and p.price>0 then S.refund(p.price) end
      emit('give',{kind=p.kind,id=p.id,ok=(ok=='ok'),msg=msg})
     end
    end
   end
  end
 end
end
-- buy stations ---------------------------------------------------------------------------------------------------------
local function svPos(sv) local p=type(sv)=='table' and sv.pos if type(p)=='table' and tonumber(p[1]) then return p end end
local function stations(sv)
 if st.stations then return st.stations end
 local m=type(sv)=='table' and tostring(sv.map or '') or ''
 local l=S.STATIONS[m]
 if type(l)=='table' and #l>0 then st.stations=l st.stationSrc=m log('buy stations: '..#l..' for '..m) return l end
 if st.firstPos then st.stations={st.firstPos} st.stationSrc='first spawn' log('buy station: no entry for '..m..', placed at the first spawn '..math.floor(st.firstPos[1])..' '..math.floor(st.firstPos[2])) return st.stations end
end
-- nearest station: distance (units), dx, dy
local function nearest(sv)
 local p=svPos(sv) local l=stations(sv) if not p or not l then return nil end
 local best,bx,by
 for _,q in ipairs(l) do local dx,dy,dz=q[1]-p[1],q[2]-p[2],(q[3] or p[3])-p[3] local d=math.sqrt(dx*dx+dy*dy+dz*dz*0.25)
  if not best or d<best then best,bx,by=d,dx,dy end end
 return best,bx,by,p
end
function S.stationDistance() return nearest(st.lastSv) end
-- the shop may open: alive, game not over, at a buy station
function S.shopAllowed()
 if not st.on or st.phase=='over' then return false end
 if (tonumber(pget('health')) or 0)<=0 then return false end
 local d=nearest(st.lastSv) return d~=nil and d<=S.STATION_RADIUS
end
local function stationLine(sv)
 local d,dx,dy,p=nearest(sv) if not d then return '' end
 if d<=S.STATION_RADIUS then return 'BUY STATION  -  PRESS B / D-PAD DOWN' end
 local yaw=tonumber(p[5]) or 0
 local rel=math.deg(math.atan2(dy,dx))-yaw
 while rel>180 do rel=rel-360 end while rel<-180 do rel=rel+360 end
 local dir=(math.abs(rel)<=30 and 'AHEAD') or (rel>30 and rel<150 and '<  LEFT') or (rel<-30 and rel>-150 and 'RIGHT  >') or 'BEHIND'
 return string.format('BUY STATION  %d m  %s',math.floor(d*0.0254+0.5),dir)
end
-- HUD ------------------------------------------------------------------------------------------------------------------
local ACC,WHT=15000660,16777215
local function mkText(parent,x,y,w,h,size,align)
 local e=LUI.UIText.new();e:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,x*_1080p,(x+w)*_1080p,y*_1080p,(y+h)*_1080p)
 e:SetFont(FONTS.GetFont(FONTS.PrimaryBold.File));e:SetFontSize(size*_1080p);e:SetAlignment(align or LUI.Alignment.Center)
 parent:addElement(e);return e
end
local function hud(root,menuUp)
 if not root then return end
 if st.hudRoot~=root or not st.hud then
  if st.hud then local h=st.hud st.hud=nil pcall(function() h:RemoveFromParent() end) end
  local o=LUI.UIElement.new();o.id='WZMSurvivalHud';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
  pcall(function() o:SetHandleMouse(false) end)
  local bg=LUI.UIImage.new();bg:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,-470*_1080p,470*_1080p,-536*_1080p,-490*_1080p);bg:SetRGBFromInt(0);bg:SetAlpha(0.55);o:addElement(bg)
  st.hudLine=mkText(o,-460,-530,920,34,28)
  st.hudBanner=mkText(o,-800,-300,1600,70,60);st.hudBanner:SetRGBFromInt(ACC)
  st.hudSub=mkText(o,-800,-225,1600,40,30)
  st.hudStBg=LUI.UIImage.new();st.hudStBg:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,-300*_1080p,300*_1080p,-486*_1080p,-452*_1080p);st.hudStBg:SetRGBFromInt(0);st.hudStBg:SetAlpha(0.45);o:addElement(st.hudStBg)
  st.hudStation=mkText(o,-300,-482,600,28,24);st.hudStation:SetRGBFromInt(ACC)
  root:addElement(o);st.hud=o;st.hudRoot=root;st.hudCache={}
 end
 local c=st.hudCache
 local s=S.state()
 local line
 if s.phase=='wave' then line=string.format('WAVE %d   |   ENEMIES LEFT %d   |   %s   |   LIVES %d',s.wave,s.killsLeft,fmtCash(s.cash),s.lives)
 elseif s.phase=='intermission' then line=string.format('%s %d   |   %s   |   LIVES %d',s.wave==0 and 'FIRST WAVE IN' or 'NEXT WAVE IN',s.intermissionLeft,fmtCash(s.cash),s.lives)
 else line=string.format('GAME OVER   |   WAVE %d   |   %d KILLS',s.wave,s.kills) end
 if c.line~=line then c.line=line st.hudLine:setText(line) end
 local b,sub='',''
 if st.banner and now()<st.bannerUntil then b=st.banner sub=st.bannerSub or '' end
 if s.phase=='over' then b='GAME OVER' sub=string.format('YOU SURVIVED %d WAVE%s  -  %d KILLS',math.max(0,s.wave-1),s.wave-1==1 and '' or 'S',s.kills) end
 if c.b~=b then c.b=b st.hudBanner:setText(b) end
 if c.sub~=sub then c.sub=sub st.hudSub:setText(sub) end
 local sl=(s.phase~='over' and (tonumber(pget('health')) or 0)>0) and stationLine(st.lastSv) or ''
 if c.sl~=sl then c.sl=sl st.hudStation:setText(sl) st.hudStBg:SetAlpha(sl=='' and 0 or 0.45) end
 local a=menuUp and 0 or 1
 if c.a~=a then c.a=a st.hud:SetAlpha(a) end
end
local function banner(t,sub,secs) st.banner=t st.bannerSub=sub st.bannerUntil=now()+(secs or 4) end
-- wave logic -----------------------------------------------------------------------------------------------------------
local function startWave(sv)
 st.wave=(st.wave or 0)+1 st.phase='wave' st.kills0=tonumber(sv.k) or 0 st.killsLeft=S.QUOTA(st.wave)
 banner('WAVE '..st.wave,S.QUOTA(st.wave)..' ENEMIES',4) log('wave '..st.wave..' start, quota '..S.QUOTA(st.wave))
 emit('wave_start',st.wave)
end
local function endWave()
 local bonus=S.WAVE_BONUS(st.wave) st.cash=st.cash+bonus st.phase='intermission' st.restUntil=now()+S.INTERMISSION
 banner('WAVE '..st.wave..' SURVIVED','+'..fmtCash(bonus)..' BONUS',5) log('wave '..st.wave..' cleared, bonus '..bonus)
 emit('wave_end',st.wave) emit('cash',st.cash)
 local sh=rawget(_G,'WZMShop') if type(sh)=='table' and sh.autoOpen and sh.open then pcall(sh.open) end
end
local function gameOver()
 st.phase='over' st.overAt=now() log('game over at wave '..st.wave..', '..(st.totalKills or 0)..' kills')
 emit('game_over',st.wave)
end
local function matchTick(sv,menuUp)
 local t0=now() local dt=st.lastT and math.max(0,math.min(5,t0-st.lastT)) or 0 st.lastT=t0
 local hp=tonumber(pget('health')) or 0
 if st.spawned and not st.inAt then st.inAt=now() end
 if st.inAt and now()-st.inAt>=10 and (tonumber(sv.ht) or 0)==0 and (tonumber(sv.bots) or 0)==0 then
  st.notServer=true log('no server data (LAN guest?): survival runs on the host only, switched off here') return
 end
 if not st.spawned and hp>0 and not menuUp then st.spawned=true st.restUntil=now()+S.FIRST_REST st.d0=tonumber(sv.d) or 0 log('player in, first wave in '..S.FIRST_REST..' s') end
 -- (natively alive for 2 s: before the real spawn the position is the pre-spawn camera's)
 -- (the native flag of the previous match can still be set in the first seconds after on=1)
 if tonumber(sv.al)==1 and st.onAt and now()-st.onAt>=4 then st.alSince=st.alSince or now() else st.alSince=nil end
 if not st.firstPos and st.alSince and now()-st.alSince>=2 then local p=svPos(sv) if p and (p[1]~=0 or p[2]~=0) then st.firstPos={p[1],p[2],p[3]} end end
 local k=tonumber(sv.k) or 0
 if st.lastK==nil then st.lastK=k end
 if k>st.lastK then
  local d=k-st.lastK
  st.totalKills=(st.totalKills or 0)+d
  if st.phase=='wave' then st.cash=st.cash+d*S.KILL_CASH(st.wave) emit('cash',st.cash) end
 end
 st.lastK=k
 local dnow=tonumber(sv.d) or 0
 if st.lastD==nil then st.lastD=dnow end
 if dnow>st.lastD then if st.phase=='wave' then st.deaths=(st.deaths or 0)+(dnow-st.lastD) end st.lastD=dnow end
 st.lives=S.LIVES+(st.extraLives or 0)-(st.deaths or 0)
 if st.phase~='over' and st.lives<=0 then gameOver() end
 if st.phase=='wave' then
  st.killsLeft=S.QUOTA(st.wave)-(k-st.kills0)
  if st.killsLeft<=0 then endWave() end
 elseif st.phase=='intermission' then
  -- a game menu on top (the loadout picker at the start, pause): the countdown waits
  if menuUp and st.restUntil then st.restUntil=st.restUntil+dt end
  if st.restUntil and now()>=st.restUntil then startWave(sv) end
 elseif st.phase=='over' then
  if S.GAMEOVER_LEAVE>0 and now()-(st.overAt or now())>=S.GAMEOVER_LEAVE and not st.left then
   st.left=true log('leaving the match (game over)')
   pcall(function() for key,fn in pairs(Engine) do if tostring(key):find('b81a5136c5503e4',1,true) then fn('disconnect',0) end end end)
  end
 end
 -- what the native side should do
 local phase=st.phase=='wave' and 0 or 1
 local cap=0
 if phase==0 then cap=math.max(0,math.min(S.CAP(st.wave,tonumber(sv.bots) or 0),st.killsLeft)) end
 local mul=S.MUL_TO_PLAYER(math.max(1,st.wave))..','..S.MUL_TO_BOTS(math.max(1,st.wave))
 if st.sentPhase~=phase or (st.resendAt or 0)<=now() then st.sentPhase=phase out('surv:phase='..phase) end
 if st.sentCap~=cap or (st.resendAt or 0)<=now() then st.sentCap=cap out('surv:cap='..cap) end
 if st.sentMul~=mul or (st.resendAt or 0)<=now() then st.sentMul=mul out('surv:mul='..mul) st.resendAt=now()+5 end
 -- check which catalog items exist on this map, once, after the player is in
 -- (a few per tick: the native queue holds 8)
 if st.spawned and hp>0 and not menuUp and #st.resolveTodo>0 then
  for j=1,math.min(4,#st.resolveTodo) do local id=table.remove(st.resolveTodo,1) st.seq=(st.seq or 0)+1 st.pending[st.seq]={kind='resolve',id=id,price=0,t=now()} out('surv:give='..st.seq..' resolve '..id) end
 end
end
-- the tick (from ProjectWZMGfx.tick): cfg = the native table (cfg.surv), top = the menu on top (nil in the bare HUD)
local function flush() local r=st.out or {} st.out={} return r end
function S.tick(cfg,top,name)
 st.out=st.out or {}
 st.clock=(st.clock or 0)+0.2
 local sv=type(cfg)=='table' and cfg.surv or nil
 local ig=inGame()
 if not ig then
  if st.on then st.on=false out('surv:on=0') log('match left') if st.hud then local h=st.hud st.hud=nil pcall(function() h:RemoveFromParent() end) end end
  -- front end: arm the native side when SURVIVAL on a multiplayer map is selected (the match's Lua state can't see the menu)
  local lab=rawget(_G,'ProjectWZMLocalCustomization')
  if type(lab)=='table' and lab.mpMode~=nil then
   local mp=false for _,m in ipairs(rawget(_G,'ProjectWZMMPMaps') or {}) do if m.ref==lab.selectedMap then mp=true end end
   local want=(lab.mpMode=='survival' and mp) and 1 or 0
   -- a LAN guest's PC is not the server: never arm there (wzmGraphics G.lan.joined)
   local G=rawget(_G,'ProjectWZMGfx') if want==1 and type(G)=='table' and type(G.lan)=='table' and G.lan.joined then want=0 end
   if type(sv)=='table' and tonumber(sv.armed)~=want and (st.armSentAt==nil or now()-st.armSentAt>2) then st.armSentAt=now() out('surv:armed='..want) end
  end
  -- players in the lobby (host + LAN guests): the native side takes clients 0..n-1 as players, the rest as bots
  -- (only while no match is being started: once it is, the lobby count includes the bots)
  local ms=rawget(_G,'ProjectWZMMatchStart') local idle=type(ms)~='table' or ms.phase==nil or ms.phase=='idle'
  -- offline (not hosting a LAN game): the host alone
  local G2=rawget(_G,'ProjectWZMGfx') local lanHost=type(G2)=='table' and type(G2.lan)=='table' and G2.lan.hosting
  local nh=1 if lanHost then pcall(function() nh=tonumber(Lobby.GetCurrentNumLobbyMembers(0)) or 1 end) end
  if nh<1 then nh=1 end
  if idle and (st.humansSent~=nh or st.humansAt==nil or now()-st.humansAt>5) then st.humansSent=nh st.humansAt=now() out('surv:humans='..nh) end
  -- the match's Lua state is gone, so nobody sent on=0: the front end does (review 2; native also resets per Lua state)
  if type(sv)=='table' and tonumber(sv.on)==1 and (st.offSentAt==nil or now()-st.offSentAt>2) then st.offSentAt=now() out('surv:on=0') end
  return flush()
 end
 if type(sv)~='table' or tonumber(sv.armed)~=1 then return flush() end
 if st.notServer then return flush() end
 if not st.on then
  local gt=ds(function() return Lobby.GetCurrentGameType() end)
  if gt~='war' then return flush() end
  st.on=true resetMatch() st.onAt=now() out('surv:on=1') out('surv:devweapons='..(S.DEV_WEAPONS and 1 or 0)) log('survival match started')
  out('surv:dropttl='..(tonumber(S.DROP_TTL) or 0)) out('surv:pistols='..table.concat(S.PISTOLS,',')) out('surv:pistolspawn='..(S.PISTOL_SPAWN and 1 or 0))
  return flush()   -- the native counters are cleared now: read them from the next tick on
 end
 results(sv)
 st.lastSv=sv
 -- no loadouts in Survival: the game's loadout menu is left at once (the spawn gets one random pistol natively)
 if name~='MobileIngameLoadoutSelection' then st.equipTries=0 end
 if name=='MobileIngameLoadoutSelection' and (st.lastLeave==nil or now()-st.lastLeave>=1) then
  st.lastLeave=now()
  -- the game spawns a player only after a loadout was chosen ("You must select a loadout to spawn", Rust 2026-12-02):
  -- the first loadout card is equipped (its guns are taken natively at the spawn, a random pistol is given), else the
  -- menu is only left
  local how='left'
  pcall(function()
   local t=LUI.FlowManager.GetStackTop(LUI.FlowManager.GetFlowManager(LUI.primaryRoot))
   if not (t and t.name=='MobileIngameLoadoutSelection') then return end
   local function find(e,id,d) if not e or d>14 then return nil end if tostring(e.id)==id then return e end local c=e:getFirstChild() while c do local r=find(c,id,d+1) if r then return r end c=c:getNextSibling() end end
   local b=find(t.menu,'MobileInGameLoadoutNameButton0',0)
   st.equipTries=(st.equipTries or 0)+1
   if b and st.equipTries<=4 then b:processEvent({name='button_action',controller=0,target=b}) how='first loadout equipped'
   elseif st.equipTries>=10 then LUI.FlowManager.RequestLeaveMenu(t.menu) how='left (no loadout card found)'
   else how='waiting for the loadout cards' end
  end)
  log('loadout menu '..how..' (survival: no loadouts)')
 end
 -- D-PAD DOWN / keyboard B (native counter, runtime/main.c) opens / closes the shop; the game's own menus win
 local dq=type(cfg)=='table' and tonumber(cfg.dpad_down_seq) or nil
 if dq then
  if st.dpadSeq and dq~=st.dpadSeq and name==nil and st.phase~='over' then
   local sh=rawget(_G,'WZMShop')
   if type(sh)=='table' and sh.toggle then
    if (sh.isOpen and sh.isOpen()) or S.shopAllowed() then pcall(sh.toggle) log('shop key')
    else banner('NO BUY STATION HERE','FIND THE BUY STATION ON YOUR HUD',2) end
   end
  end
  st.dpadSeq=dq
 end
 -- mouse clicks while the shop is open (the runtime blocks them as touches and reports them here)
 local cq=type(cfg)=='table' and tonumber(cfg.click_seq) or nil
 if cq then
  if st.clickSeq and cq~=st.clickSeq then local sh=rawget(_G,'WZMShop') if type(sh)=='table' and sh.click then pcall(sh.click,cfg.click_x,cfg.click_y,cfg.click_ar) end end
  st.clickSeq=cq
 end
 local ok,err=pcall(matchTick,sv,name~=nil)
 -- the shop closes away from a station or on death
 do local sh=rawget(_G,'WZMShop') if type(sh)=='table' and sh.isOpen and sh.close and sh.isOpen() and not S.shopAllowed() then pcall(sh.close) log('shop closed (left the buy station / died)') end end
 if not ok and st.lastErr~=tostring(err) then st.lastErr=tostring(err) log('error '..tostring(err)) end
 if st.notServer then st.on=false if st.hud then local h=st.hud st.hud=nil pcall(function() h:RemoveFromParent() end) end return flush() end
 local root=LUI.primaryRoot
 local shopOpen=false local sh=rawget(_G,'WZMShop')
 if type(sh)=='table' and sh.isOpen then local o,v=pcall(sh.isOpen) shopOpen=o and v end
 local ok2,err2=pcall(hud,root,name~=nil or shopOpen)
 if not ok2 and st.lastHudErr~=tostring(err2) then st.lastHudErr=tostring(err2) log('hud error '..tostring(err2)) end
 st.root=root
 return flush()
end
return 'wzmSurvival.lua v'..S.v..' loaded'
