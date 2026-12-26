/* targets/4.5.2/hooks_452.c — Native C hooks & Lua offline bridge for Warzone Mobile 4.5.2 (build 22729281).
 * Addresses verified against Pixelgamer4k/WZM-4.5.2-offline-source (docs/05_ADDRESSES_4.5.2.md)
 * and local static analysis of libgame.so (sha256 c8f5e9df...b7d7). */
#include "rt.h"
#include "rt_dev.h"
#include "wzm_surv_lua.h"
#ifndef _WIN32
#include "linux_compat.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

/* Core 4.5.2 offsets */
#define OFF452_ARXAN_BOOT_GUARD  0x10e3710ull
#define OFF452_IS_GPU_SUPPORTED  0x127e054ull
#define OFF452_IS_MEM_SUPPORTED  0x127ee28ull
#define OFF452_SHARD_XXHASH      0x1330108ull
#define OFF452_LUI_FRAME         0x337c1c0ull
#define OFF452_LUA_SLOT          0x54bcd08ull
#define OFF452_LUA_LOAD          0x4490778ull
#define OFF452_LUA_PCALL         0x4486bc4ull
#define OFF452_LUA_TOLSTRING     0x4483720ull
#define OFF452_FENCE_PASS_CHECK  0x36ae29cull
#define OFF452_FRONTEND_PASS_A   0x3aae2a0ull
#define OFF452_FRONTEND_PASS_B   0x3aae2b0ull
#define OFF452_SESSION_MGR_TICK  0x1617e74ull
#define OFF452_FATAL_ERROR       0x12a1104ull
#define OFF452_CAM3P_PRED        0x1f6e840ull
#define OFF452_CAM3P_CALLSITE    0x2326aacull
#define OFF452_SCENE_SIZE_CALL   0x2eaf78cull
#define OFF452_MANIFEST_DECODE   0x12fa95cull
#define OFF452_CURL_SETOPT_A     0x46caa04ull
#define OFF452_CURL_SETOPT_B     0x52085b4ull
#define OFF452_BDNET_SETSTATUS   0x4222158ull
#define OFF452_BDNET_PUMP        0x42226a0ull
#define OFF452_SYS_INIT_WORKERS  0x3bdb63cull
#define OFF452_SYS_WORKER_THREAD 0x3bdb79cull
#define OFF452_SYS_CHECK_WORKERS 0x3bdbb54ull
#define OFF452_WORKER_WAKE_WAIT  0x3bef550ull
#define OFF452_WORKER_WAKE_SET   0x3bef5b8ull
#define OFF452_WORKER_WAKE_RESET 0x3bef5e8ull
#define OFF452_WORKER_SLOT_INDEX 0x25385f8ull
#define OFF452_FIXEDHEAP_RESET   0x365d340ull
#define OFF452_FIXEDHEAP_ALLOC   0x365d3ccull
#define OFF452_FIXEDHEAP_FREE    0x365e05cull
#define OFF452_SL_FROM_STRING    0x3c8ed50ull

/* Embedded offline fence-skip + unlock Lua chunks (ported from WZM-4.5.2-offline-source). */
static const char LUA_452_SKIP_FENCES[] =
"local function play_button()\n"
" local function find(e,id,d)\n"
"  if d>12 then return end\n"
"  if tostring(e.id)==id then return e end\n"
"  local c=e:getFirstChild()\n"
"  while c do local r=find(c,id,d+1); if r then return r end; c=c:getNextSibling() end\n"
" end\n"
" local b=find(LUI.primaryRoot,'xhash: #x0d6362796dd5f31d1',0)\n"
" if not b then return false end\n"
" local _,src=next((b:GetDataSource()))\n"
" local status=src._inputDataSources[1]\n"
" local W0=rawget(_G,'_WZM')\n"
" local frame=MenuNavigator.Frame\n"
" MenuNavigator.Frame=function(...)\n"
"  if status:GetValue(0)~=1 then status:SetValue(0,1); W0.held=(W0.held or 0)+1 end\n"
"  return frame(...)\n"
" end\n"
" local function on_play(self, ev)\n"
"  if ev and ev.name~='button_action' and ev.name~='touch_button_action' then\n"
"   local inside = (ev.inside == true)\n"
"   local px, py = ev.x or ev.unitsX, ev.y or ev.unitsY\n"
"   if not inside and px and py and type(b.IsPositionInside)=='function' then\n"
"    local ok,r = pcall(b.IsPositionInside, b, px, py); inside = (ok and r == true)\n"
"   end\n"
"   if not inside and px and py and type(b.getCurrentGlobalRect)=='function' then\n"
"    local ok,l,t,r,bt = pcall(b.getCurrentGlobalRect, b)\n"
"    if ok and l and t and r and bt and px>=l and px<=r and py>=t and py<=bt then inside=true end\n"
"   end\n"
"   if not inside and ev.unitsX and ev.unitsY and type(b.getCurrentGlobalRect)=='function' then\n"
"    local ok,l,t,r,bt = pcall(b.getCurrentGlobalRect, b)\n"
"    if ok and l and t and r and bt and ev.unitsX>=l and ev.unitsX<=r and ev.unitsY>=t and ev.unitsY<=bt then inside=true end\n"
"   end\n"
"   if not inside then return end\n"
"  end\n"
"  if not W0.play_req then W0.play_req = W0.next_match or 'nuketown tdm 5 2 2' end\n"
"  return true\n"
" end\n"
" local function hook_tree(e, d)\n"
"  if not e or d>8 then return end\n"
"  pcall(function()\n"
"   if type(e.registerEventHandler)=='function' then\n"
"    e:registerEventHandler('button_action', on_play)\n"
"    e:registerEventHandler('touch_button_action', on_play)\n"
"   end\n"
"   if type(e.addEventHandler)=='function' then\n"
"    e:addEventHandler('touchend', on_play)\n"
"    e:addEventHandler('leftmouseup', on_play)\n"
"    e:addEventHandler('touch_up', on_play)\n"
"   end\n"
"  end)\n"
"  local c=e:getFirstChild()\n"
"  while c do hook_tree(c, d+1); c=c:getNextSibling() end\n"
" end\n"
" hook_tree(b, 0)\n"
" pcall(function()\n"
"  if LUI.primaryRoot and type(LUI.primaryRoot.addEventHandler)=='function' then\n"
"   LUI.primaryRoot:addEventHandler('touchend', function(self, ev)\n"
"    local fm=LUI.FlowManager; local st=fm and ((fm.GetMenuStack and fm.GetMenuStack()) or fm._menuStack)\n"
"    if type(st)=='table' and #st==1 and tostring(st[1].name or st[1].id)=='xhash: #x040a9dff2cbd1b621' then\n"
"     return on_play(b, ev)\n"
"    end\n"
"   end)\n"
"  end\n"
" end)\n"
" return true\n"
"end\n"
"do local W0=rawget(_G,'_WZM')\n"
" if W0 then\n"
"  if W0.play then return '' end\n"
"  local ok,done=pcall(play_button)\n"
"  if ok and done then W0.play=true; return 'play button ready' end\n"
"  return ''\n"
" end\n"
"end\n"
"local W={n=0}; rawset(_G,'_WZM',W)\n"
"local SKIP={onlineServices=1,gamerProfile=1,patch=1,ffotd=1,onlinePlayerstats=1,mainOnlineData=1,platformServices=1,\n"
" playlists=1,exchange=1,churnReward=1,onlineServiceSubscription=1,mpOnlineData=1,fnf=1,fenceSpinner=1,ftue=1,motd=1,dailyLineup=1,uxpcloudsyncinit=1}\n"
"local pass=function() return 0 end\n"
"local nop=function() end\n"
"local C=LUI.FenceGroup\n"
"local function apply(self)\n"
" if self._wzm then return end\n"
" self._wzm=true\n"
" for _,f in ipairs(self._fences or {}) do if SKIP[f._name] then f.State=pass; f.Start=nop; f.UpdateState=nop; f.Stop=nop; f._state=0 end end\n"
" W.n=W.n+1\n"
"end\n"
"local frame,passes=C.Frame,C.Passes\n"
"C.Frame=function(self,...) apply(self) return frame(self,...) end\n"
"C.Passes=function(self,...) apply(self) return passes(self,...) end\n"
"local NULL; NULL=setmetatable({},{__index=function() return function() return NULL end end})\n"
"W.null=NULL\n"
"local NODE; NODE=setmetatable({},{__index=function(_,k)\n"
" if k=='get' then return function() return 0 end end\n"
" if k=='set' then return function() end end\n"
" if k=='GetValue' then return function() return 0 end end\n"
" if k=='GetModel' then return function(_,c) return DataSources.alwaysLoaded.cdni.pauseStatusCode:GetModel(c or 0) end end\n"
" return NODE end,__call=function() return NODE end})\n"
"W.node=NODE\n"
"local LOBBY_NIL={['xhash: #x04dae59e12a383b92']=1}\n"
"local MISSING={['xhash: #x05b161c0d5f530c0d']=1}\n"
"local function missing_helpers()\n"
" local G=rawget(_G,'GRID_AND_LIST')\n"
" if W.grid or type(G)~='table' then return end\n"
" W.grid=true\n"
" local mt=getmetatable(G) or {}\n"
" local old=mt.__index\n"
" mt.__index=function(t,k)\n"
"  if MISSING[tostring(k)] then return function() end end\n"
"  if type(old)=='function' then return old(t,k) elseif old then return old[k] end\n"
" end\n"
" setmetatable(G,mt)\n"
"end\n"
"local function fix()\n"
" missing_helpers()\n"
" local S=rawget(_G,'SOCIAL')\n"
" if type(S)=='table' then\n"
"  local sk; for k in pairs(S) do if tostring(k)=='xhash: #x0166b1673577a0458' then sk=k break end end\n"
"  local so=sk and rawget(S,sk)\n"
"  if type(so)=='function' and rawget(_G,'WZM_SOCIALFIX')~=so then\n"
"   local wrapped=function(...)\n"
"    local a,b=so(...)\n"
"    if a~=nil then\n"
"     local real=a\n"
"     a=setmetatable({},{__index=function(_,k2)\n"
"      if k2=='GetValue' then return function(_,c) local ok,v=pcall(real.GetValue,real,c); if not ok or v==nil or v==0 then return rawget(_G,'WZM_SAFE_OPS') and 1 or 0 end return v end end\n"
"      local v=real[k2]; if type(v)=='function' then return function(_,...) return v(real,...) end end; return v\n"
"     end})\n"
"    end\n"
"    return a,b\n"
"   end\n"
"   rawset(S,sk,wrapped); rawset(_G,'WZM_SOCIALFIX',wrapped)\n"
"  end\n"
"  local ik; for k in pairs(S) do if tostring(k):lower():match('#x0*([0-9a-f]+)$')=='efbef835d8e016b6' then ik=k break end end\n"
"  local io_=ik and rawget(S,ik)\n"
"  if type(io_)=='function' and rawget(_G,'WZM_SOCIALIDX')~=io_ then\n"
"   local widx=function(c,...)\n"
"    local ok,r=pcall(io_,c,...)\n"
"    if ok and type(r)=='table' and r[1]~=nil then return r end\n"
"    return {0}\n"
"   end\n"
"   rawset(S,ik,widx); rawset(_G,'WZM_SOCIALIDX',widx)\n"
"  end\n"
" end\n"
" local L=rawget(_G,'Lobby')\n"
" if type(L)=='table' then\n"
"  W.lobby=W.lobby or {}\n"
"  local keys={} for k,v in pairs(L) do if LOBBY_NIL[tostring(k)] and not W.lobby[tostring(k)] and type(v)=='function' then keys[#keys+1]=k end end\n"
"  for _,k in ipairs(keys) do local get=L[k]; W.lobby[tostring(k)]=true; rawset(L,k,function(...) local r=get(...); if r==nil then return NODE end return r end) end\n"
" end\n"
" local P=rawget(_G,'PLAYER_DATA')\n"
" if not W.pd and type(P)=='table' then\n"
"  local keys={} for k,v in pairs(P) do if type(v)=='function' then keys[#keys+1]=k end end\n"
"  for _,k in ipairs(keys) do local get=P[k]; W.pdo=W.pdo or {}; W.pdo[k]=get; rawset(P,k,function(...) local r=get(...); if r==nil then W.pdnil=true; return NODE end return r end) end\n"
"  W.pd=#keys\n"
" end\n"
" local F=rawget(_G,'FTUE')\n"
" if not W.layer and type(F)=='table' and type(F.GetFTUELayer)=='function' then F.GetFTUELayer=function() return NULL end; W.layer=true end\n"
" local C2=rawget(_G,'CONDITIONS')\n"
" if not W.cond and type(C2)=='table' then\n"
"  for k in pairs(C2) do if tostring(k)=='xhash: #x046a3bc59faa7e280' then W.condk=k end end\n"
"  if W.condk~=nil then rawset(C2,W.condk,function() return false end); W.cond=true end\n"
" end\n"
"end\n"
"fix()\n"
"local B=MenuBuilder; local build=B.BuildRegisteredType; B.BuildRegisteredType=function(...) fix() return build(...) end\n"
"return 'installed layer='..tostring(W.layer)..' cond='..tostring(W.cond)..' pd='..tostring(W.pd)\n";

static const char LUA_452_UNLOCKS[] =
"local S=rawget(_G,'WZM_UNLOCK')\n"
"if S and S.enabled then return '' end\n"
"local P=rawget(_G,'PROGRESSION'); local L=rawget(_G,'LOOT')\n"
"if type(P)~='table' or type(L)~='table' or type(L.itemTypes)~='table' then return '' end\n"
"S={enabled=true,queries=0,originals={}}; rawset(_G,'WZM_UNLOCK',S)\n"
"local key,orig\n"
"for k,v in pairs(P) do if tostring(k):find('13d8bd2b211db6cc',1,true) then key,orig=k,v end end\n"
"if type(orig)=='function' then\n"
" local T=L.itemTypes; local allow={}\n"
" for _,n in ipairs({'WEAPON','ATTACHMENT','CAMO','OPERATOR','OPERATOR_SKIN','OPERATOR_EXECUTION','OPERATOR_TAUNT',\n"
"  'RETICLE','CHARM','STICKER','GUN_SCREEN','EMBLEM','PLAYERCARD','SPRAYS','WATCH','GESTURES','EMOTE','QUIP',\n"
"  'PARACHUTE','CONTRAIL','VEHICLE_CAMO','VEHICLE_HORN','VEHICLE_TRACK','LOAD_SCREEN','LEVEL_ICON','PLEA','ROLE',\n"
"  'SPECIAL','UPGRADE','PERK','STREAK','LETHAL','TACTICAL','EQUIPMENT'}) do if T[n]~=nil then allow[T[n]]=n end end\n"
" S.originals[key]=orig\n"
" P[key]=function(c,itemType,ref,...) if S.enabled and ref~=nil and ref~='' and ref~='none' and allow[itemType] then S.queries=S.queries+1; return true end return orig(c,itemType,ref,...) end\n"
"end\n"
"S.restore=function() for k,f in pairs(S.originals) do P[k]=f end S.originals={}; S.enabled=false end\n"
"local E=rawget(_G,'WZM_UNLOCK_EXT') or {orig={},done={}}; rawset(_G,'WZM_UNLOCK_EXT',E)\n"
"for g,tb in pairs(_G) do\n"
" if type(g)=='string' and g~='PROGRESSION' and g:match('^[A-Z][A-Z_]+$') and type(tb)=='table' and not E.done[g] then\n"
"  for k,f in pairs(tb) do\n"
"   if type(f)=='function' and tostring(k):find('13d8bd2b211db6cc',1,true) then\n"
"    E.orig[#E.orig+1]={tb,k,f}; E.done[g]=true; tb[k]=function(...) return true end\n"
"   end\n"
"  end\n"
" end\n"
"end\n"
"E.restore=function() for _,x in ipairs(E.orig) do x[1][x[2]]=x[3] end E.orig={}; E.done={} end\n"
"local LV=rawget(_G,'WZM_UNLOCK_LVL'); if LV and LV.restore then LV.restore() end\n"
"LV={orig={}}; rawset(_G,'WZM_UNLOCK_LVL',LV)\n"
"for k,f in pairs(P) do\n"
" if type(f)=='function' and tostring(k):find('33568d3533d63f69',1,true) then\n"
"  LV.orig[#LV.orig+1]={k,f}; P[k]=function(c,id,...) if id~=nil then return true end return f(c,id,...) end\n"
" end\n"
"end\n"
"LV.restore=function() for _,x in ipairs(LV.orig) do P[x[1]]=x[2] end LV.orig={} end\n"
"return 'unlocks installed (ext='..#E.orig..' lvl='..#LV.orig..')'\n";

static const char LUA_452_SEED_LOADOUTS[] =
"if rawget(_G,'WZM_LOADOUTS_SEEDED') then return '' end\n"
"local W0=rawget(_G,'_WZM'); local W=rawget(_G,'WEAPON'); local C=rawget(_G,'CoD')\n"
"if not W0 or not W0.pdo or type(W)~='table' or type(C)~='table' or not C.StatsGroup then return '' end\n"
"local core\n"
"for k,f in pairs(W0.pdo) do if tostring(k):find('08b73907b55c4d71',1,true) then core=f end end\n"
"if type(core)~='function' then return '' end\n"
"pcall(function()\n"
" local r=core(0,C.StatsGroup.Ranked)\n"
" if r and r.progression and r.progression.playerLevel and r.progression.playerLevel.xp:get()==0 then\n"
"  r.progression.playerLevel.xp:set(100000); r.kills:set(1234); r.deaths:set(617); r.gamesPlayed:set(100)\n"
" end\n"
"end)\n"
"local kits={\n"
" {'WZM-1',W.M4LootID,W.DaemonPistolLootID,W.KnifeLootID},\n"
" {'WZM-2',W.M4LootID,W.MXGuardianLootID,W.PickaxeLootID},\n"
" {'WZM-3',W.M4LootID,W.DaemonPistolLootID,W.ChainsawLootID},\n"
" {'WZM-4',W.M4LootID,W.LachmannShrouadLootID,W.KnifeLootID},\n"
" {'WZM-5',W.M4LootID,W.DaemonPistolLootID,W.SpearBaseLootID},\n"
"}\n"
"local perks={30626,30605,30637}\n"
"local seeded=0\n"
"for _,g in ipairs({3,4,6}) do\n"
" local ok,root=pcall(core,0,g)\n"
" if ok and root and root.loadouts then\n"
"  for i=0,4 do local k=kits[i+1]; local ld=root.loadouts[i]\n"
"   if ld then pcall(function()\n"
"    ld.name:set(k[1])\n"
"    if k[2] then ld.weaponSetups[0].weaponLootID:set(k[2]) end\n"
"    if k[3] then ld.weaponSetups[1].weaponLootID:set(k[3]) end\n"
"    if k[4] then ld.weaponSetups[2].weaponLootID:set(k[4]) end\n"
"    for p=0,2 do local okp,pv=pcall(function() return ld.perkLootIDs[p]:get() end); if not okp or pv==0 then ld.perkLootIDs[p]:set(perks[p+1]) end end\n"
"    seeded=seeded+1\n"
"   end) end\n"
"  end\n"
" end\n"
"end\n"
"if seeded>0 then rawset(_G,'WZM_LOADOUTS_SEEDED',true); return 'seeded '..seeded..' starter loadouts' end\n"
"return ''\n";

static const char LUA_452_RESTORE_UNLOCKS[] =
"local cf=rawget(_G,'WZM_CLIENT_FENCE'); if cf and cf.key and cf.orig and Fences then Fences[cf.key]=cf.orig; cf.orig=nil end\n"
"for _,n in ipairs({'WZM_UNLOCK','WZM_UNLOCK_EXT','WZM_UNLOCK_LVL'}) do\n"
" local s=rawget(_G,n); if s and s.restore then pcall(s.restore) end\n"
"end\n"
"return 'restored unlock wrappers for match'\n";

static const char LUA_452_MENU_STATUS[] =
"local fm=LUI and LUI.FlowManager; local s={}\n"
"if fm then\n"
" local st=(fm.GetMenuStack and fm.GetMenuStack()) or fm._menuStack or (LUI.primaryRoot and LUI.primaryRoot.flowManager and LUI.primaryRoot.flowManager._menuStack)\n"
" if type(st)=='table' then for i,m in ipairs(st) do s[#s+1]=tostring(m.name or m.menuName or m.id or '?') end end\n"
"end\n"
"local W0=rawget(_G,'_WZM')\n"
"return 'menus=['..table.concat(s,',')..'] play='..tostring(W0 and W0.play)..' fences='..tostring(W0 and W0.n)\n";

static const char LUA_452_FRONTEND_OPS[] =
"local W=rawget(_G,'WZM_FRONTEND_OPS'); if not W then W={}; rawset(_G,'WZM_FRONTEND_OPS',W) end\n"
"local function xkey(t,h)\n"
" h=tostring(h):lower():gsub('^0+','')\n"
" if type(t)~='table' then return nil,nil end\n"
" for k,v in pairs(t) do if tostring(k):lower():match('#x0*([0-9a-f]+)$')==h then return v,k end end\n"
" return nil,nil\n"
"end\n"
"local function xval(x) return tostring(x or ''):lower():match('#x0*([0-9a-f]+)$') end\n"
"local logmsg=''\n"
"local MU=rawget(_G,'MainMenuMobileUtils')\n"
"if type(MU)=='table' then\n"
" local df,dk=xkey(MU,'b612c5d12c41778e')\n"
" if type(df)=='function' and df~=W.dispWrap then\n"
"  W.dispOrig=df\n"
"  W.dispWrap=function(...)\n"
"   local ok,r1,r2=pcall(W.dispOrig,...)\n"
"   if not ok then W.lastErr=tostring(r1); return nil end\n"
"   W.lastOk=(W.lastOk or 0)+1\n"
"   return r1,r2\n"
"  end\n"
"  rawset(MU,dk,W.dispWrap)\n"
"  rawset(_G,'WZM_SAFE_OPS',true)\n"
" end\n"
"end\n"
"local OP=rawget(_G,'OPERATOR')\n"
"if type(OP)=='table' then\n"
" local of,ok_=xkey(OP,'c2ae12921ae10887')\n"
" if type(of)=='function' and of~=W.opWrap then\n"
"  W.opOrig=of\n"
"  W.opWrap=function(ctrl,mds,ldIdx,...)\n"
"   local ok,res=pcall(W.opOrig,ctrl,mds,ldIdx,...)\n"
"   if ok and type(res)=='table' and res.bodyModel and res.bodyModel~='' then\n"
"    W.lastOp='ok body='..tostring(res.bodyModel)..' head='..tostring(res.headModel)..' weap='..tostring(res.primaryWeaponModel)\n"
"    return res\n"
"   end\n"
"   local fb=ok and type(res)=='table' and res or {}\n"
"   local opRef,dbg\n"
"   pcall(function()\n"
"    local getEq=xkey(OP,'986cfa242ed0c24a')\n"
"    if type(getEq)=='function' then opRef=getEq(ctrl,false) end\n"
"    if (not fb.bodyModel or fb.bodyModel=='') and opRef then\n"
"     local getSk=xkey(OP,'c8c32874b5e6a8a2')\n"
"     if type(getSk)=='function' then\n"
"      local sk=getSk(ctrl,opRef)\n"
"      if type(sk)=='table' and sk.bodyModel and sk.bodyModel~='' then\n"
"       fb.bodyModel=sk.bodyModel; fb.headModel=sk.headModel or fb.headModel\n"
"      end\n"
"     end\n"
"    end\n"
"    if not fb.bodyModel or fb.bodyModel=='' then\n"
"     local getSk2=xkey(OP,'3fdddcd9963f2abe')\n"
"     if type(getSk2)=='function' and opRef then\n"
"      local sk=getSk2(ctrl,opRef)\n"
"      if type(sk)=='table' and sk.bodyModel and sk.bodyModel~='' then\n"
"       fb.bodyModel=sk.bodyModel; fb.headModel=sk.headModel or fb.headModel\n"
"      end\n"
"     end\n"
"    end\n"
"    local WEAP=rawget(_G,'WEAPON')\n"
"    if (not fb.primaryWeaponModel or fb.primaryWeaponModel=='' or fb.primaryWeaponModel==(WEAP and WEAP.NoneValue)) and type(WEAP)=='table' then\n"
"     local lid=WEAP.M4LootID\n"
"     pcall(function()\n"
"      local W0=rawget(_G,'_WZM'); local C=rawget(_G,'CoD')\n"
"      local core=W0 and W0.pdo and xkey(W0.pdo,'08b73907b55c4d71')\n"
"      if type(core)=='function' and C and C.StatsGroup then\n"
"       local root=core(ctrl,C.StatsGroup.Ranked)\n"
"       local ld=root and root.loadouts and root.loadouts[ldIdx or 0]\n"
"       local id=ld and ld.weaponSetups and ld.weaponSetups[0] and ld.weaponSetups[0].weaponLootID:get()\n"
"       if id and id>0 then lid=id end\n"
"      end\n"
"     end)\n"
"     local fRef=xkey(WEAP,'d1f52acd9eceb7d8')\n"
"     local fTbl=xkey(WEAP,'a7b8bf03498e83ef')\n"
"     local fMod=xkey(WEAP,'f82505c42ee3a76f')\n"
"     if lid and type(fRef)=='function' and type(fTbl)=='function' and type(fMod)=='function' then\n"
"      local wr=fRef(lid); local wt=fTbl(ctrl,lid)\n"
"      if wr and wt then\n"
"       local wm=fMod(wr,wt,{includeCamos=true,includeAttachments=true,includeStickers=true,controllerIndex=ctrl})\n"
"       if type(wm)=='string' and wm~='' then fb.primaryWeaponModel=wm end\n"
"      end\n"
"     end\n"
"    end\n"
"   end)\n"
"   if not fb.primaryWeaponModel or fb.primaryWeaponModel=='' then fb.primaryWeaponModel=(WEAPON and WEAPON.NoneValue) or 'none' end\n"
"   if not fb.secondaryWeaponModel or fb.secondaryWeaponModel=='' then fb.secondaryWeaponModel=(WEAPON and WEAPON.NoneValue) or 'none' end\n"
"   W.lastOp='fb ref='..tostring(opRef)..' body='..tostring(fb.bodyModel)..' head='..tostring(fb.headModel)..' weap='..tostring(fb.primaryWeaponModel)\n"
"   return fb\n"
"  end\n"
"  rawset(OP,ok_,W.opWrap)\n"
" end\n"
"end\n"
"local S=rawget(_G,'SOCIAL')\n"
"if type(S)=='table' then\n"
" local cf,ck=xkey(S,'166b1673577a0458')\n"
" if type(cf)=='function' and cf~=W.countWrap then\n"
"  W.countOrig=cf\n"
"  W.countWrap=function(...)\n"
"   local cnt,lst=W.countOrig(...)\n"
"   if cnt~=nil then\n"
"    local real=cnt\n"
"    cnt=setmetatable({},{__index=function(_,k)\n"
"     if k=='GetValue' then return function(_,c) local ok,v=pcall(real.GetValue,real,c); if not ok or v==nil or v==0 then return rawget(_G,'WZM_SAFE_OPS') and 1 or 0 end return v end end\n"
"     local v=real[k]; if type(v)=='function' then return function(_,...) return v(real,...) end end; return v\n"
"    end})\n"
"   end\n"
"   return cnt,lst\n"
"  end\n"
"  rawset(S,ck,W.countWrap)\n"
" end\n"
" local ix,ik=xkey(S,'efbef835d8e016b6')\n"
" if type(ix)=='function' and ix~=W.indexWrap then\n"
"  W.indexOrig=ix\n"
"  W.indexWrap=function(c,...)\n"
"   local ok,r=pcall(W.indexOrig,c,...)\n"
"   if ok and type(r)=='table' and r[1]~=nil then return r end\n"
"   return {0}\n"
"  end\n"
"  rawset(S,ik,W.indexWrap)\n"
" end\n"
"end\n"
"local fm=LUI and LUI.FlowManager\n"
"local st=fm and ((fm.GetMenuStack and fm.GetMenuStack()) or fm._menuStack or (LUI.primaryRoot and LUI.primaryRoot.flowManager and LUI.primaryRoot.flowManager._menuStack))\n"
"local top=type(st)=='table' and st[#st] or nil\n"
"local menu=top and (top.menu or top) or nil\n"
"local nh=xval(top and (top.name or top.menuName or top.id))\n"
"local isMain=(nh=='40a9dff2cbd1b621')\n"
"local isGear=(nh=='eaba5c1edbc2d4cb')\n"
"if menu and (isMain or isGear) then\n"
" local ready=true\n"
" local ok,v=pcall(function() local ds=DataSources and DataSources.frontEnd and DataSources.frontEnd.frontend3D and DataSources.frontEnd.frontend3D.isSceneRenderable; return ds and ds:GetValue(0) end)\n"
" if ok and v~=nil then ready=(v==true or (type(v)=='number' and v~=0)) end\n"
" local id=tostring(menu)..':'..tostring(nh)\n"
" if ready and W.displayedFor~=id then\n"
"  local area=xkey(menu,'54c3052c4730330a')\n"
"  local disp=xkey(MU,'b612c5d12c41778e')\n"
"  if area and type(disp)=='function' then\n"
"   local showSquad,ctx,ld=true,'lobby',(LOADOUT and LOADOUT.DEFAULT_LOADOUT_INDEX) or 0\n"
"   if isGear then\n"
"    showSquad,ctx=false,'gear_up'\n"
"    local getcur=xkey(rawget(_G,'LOADOUT'),'408b3a155cd5de84')\n"
"    if type(getcur)=='function' then local okli,cur=pcall(getcur,0); if okli and type(cur)=='number' then ld=cur end end\n"
"   end\n"
"   W.displayedFor=id\n"
"   local okd,err=pcall(disp,area,0,showSquad,ctx,ld)\n"
"   logmsg='disp('..ctx..') ok='..tostring(okd)..' err='..tostring(W.lastErr or err)..' op='..tostring(W.lastOp)\n"
"  end\n"
" end\n"
"end\n"
"if logmsg=='' and W.lastErr and not W.errLogged then W.errLogged=true; logmsg='hookErr='..tostring(W.lastErr)..' op='..tostring(W.lastOp) end\n"
"if logmsg=='' and W.lastOp and not W.opLogged then W.opLogged=true; logmsg='hookOp='..tostring(W.lastOp)..' okCnt='..tostring(W.lastOk) end\n"
"return logmsg\n";

static const char LUA_452_POLL_PLAY[] =
"local W0=rawget(_G,'_WZM')\n"
"if not W0 then return 'NEED_INIT' end\n"
"if W0.play_req then local r=W0.play_req; W0.play_req=nil; return r end\n"
"local fm=LUI and LUI.FlowManager\n"
"local st=fm and ((fm.GetMenuStack and fm.GetMenuStack()) or fm._menuStack or (LUI.primaryRoot and LUI.primaryRoot.flowManager and LUI.primaryRoot.flowManager._menuStack))\n"
"if W0.play and type(st)=='table' and #st==1 and tostring(st[1].name or st[1].menuName or st[1].id)=='xhash: #x040a9dff2cbd1b621' then return 'HUB_READY' end\n"
"return ''\n";

static const char LUA_452_PAUSE_CHECK[] =
"if rawget(_G,'PreCacheGlyphs') and not rawget(_G,'WZM_PCG_WRAP') then\n"
" rawset(_G,'WZM_PCG_WRAP',true)\n"
" local orig=rawget(_G,'PreCacheGlyphs')\n"
" if type(orig)=='function' then rawset(_G,'PreCacheGlyphs',function(...) return end) end\n"
"end\n"
"local fm=LUI and LUI.FlowManager\n"
"local st=fm and ((fm.GetMenuStack and fm.GetMenuStack()) or fm._menuStack or (LUI.primaryRoot and LUI.primaryRoot.flowManager and LUI.primaryRoot.flowManager._menuStack))\n"
"if type(st)=='table' and #st>0 then return '1' end\n"
"return '0'\n";

extern void wzm452_bind_local_profile(Ctx *c);
extern void wzm452_apply_gfx_dvars(void);
extern void wzm452_poll_match_triggers(Ctx *c);
extern void wzm452_capture_lua_assets(Ctx *c);
extern void wzm452_queue_match(const char *map_name, const char *mode_name, int enemies, int allies, int diff);
extern int  wzm452_match_fn_hook(Ctx *c, uint64_t off);
extern int  wzm452_is_flow_active(void);
extern int  wzm452_is_mp_active(void);
extern int  wzm452_is_in_match(void);
extern void rt_kbm_command(const char *key, const char *val);
extern void rt_gfx_command(const char *cmd);
extern void wzm452_surv_cmd(const char *cmd);
extern void wzm452_lan_cmd(const char *cmd);
extern int  wzm452_surv_state_lua(char *buf, size_t cap);
extern int  wzm452_wanted_fov(void);
extern int  wzm452_consume_fov_dirty(void);

/* 4.5.2 Lua result-line channel: parses newline-delimited set:, surv:, lan:, log: directives */
static void dispatch_lua_lines_452(const char *res) {
    if (!res || !res[0]) return;
    char buf[4096];
    snprintf(buf, sizeof buf, "%s", res);
    for (char *p = buf; *p; ) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = 0;
        if (*p == '\r') p++;
        size_t L = strlen(p);
        while (L > 0 && (p[L - 1] == '\r' || p[L - 1] == ' ')) p[--L] = 0;
        if (L > 0) {
            if (!strncmp(p, "set:", 4))       rt_gfx_command(p + 4);
            else if (!strncmp(p, "surv:", 5)) wzm452_surv_cmd(p + 5);
            else if (!strncmp(p, "lan:", 4))  wzm452_lan_cmd(p + 4);
            else if (!strncmp(p, "log:", 4))  { fprintf(stderr, "[452-lua] %s\n", p + 4); fflush(stderr); }
            /* unknown lines are safely ignored */
        }
        if (!nl) break;
        p = nl + 1;
    }
}

static volatile int g_hub_play_ready;
static volatile int g_ui_play_clicked;
static volatile int g_ui_preset_idx;

typedef struct { const char *map; const char *mode; const char *label; } PlayPreset452;
static const PlayPreset452 g_presets_452[] = {
    { "nuketown", "tdm",        "Nuketown (TDM)" },
    { "crash",    "tdm",        "Crash (TDM)" },
    { "shipment", "tdm",        "Shipment (TDM)" },
    { "hardhat",  "tdm",        "Hardhat (TDM)" },
    { "nuketown", "domination", "Nuketown (Domination)" },
    { "crash",    "hardpoint",  "Crash (Hardpoint)" },
};

/* Handle direct mouse/touch clicks on the Main Menu PLAY and GAME MODES tiles. */
int rt_target_touch(int action, int finger, float nx, float ny) {
    if (finger != 0 || !g_hub_play_ready || wzm452_is_mp_active()) return 0;
    /* Red >> PLAY << button occupies bottom-right ~[0.75..0.985, 0.795..0.97] */
    if (nx >= 0.75f && nx <= 0.985f && ny >= 0.795f && ny <= 0.97f) {
        if (action == 1) g_ui_play_clicked = 1;
        return 1; /* swallow so native online matchmaking error dialog does not pop up */
    }
    /* GAME MODES tile directly above PLAY ~[0.75..0.985, 0.645..0.785]: cycle offline map/mode */
    if (nx >= 0.75f && nx <= 0.985f && ny >= 0.645f && ny <= 0.785f) {
        if (action == 1) {
            int n = (int)(sizeof(g_presets_452) / sizeof(g_presets_452[0]));
            int idx = (g_ui_preset_idx + 1) % n;
            g_ui_preset_idx = idx;
            fprintf(stderr, "[452-ui] GAME MODES selected: %s\n", g_presets_452[idx].label);
            fflush(stderr);
        }
        return 1;
    }
    return 0;
}

static uint64_t g_lui_frames;
static __thread int g_in_lua;
static int g_hook_log = -1;

/* Fast native streaming xxHash64 (seed 0) for CDNi CacheValidation (0x1330108). */
#define XXH64_ROL(x, r) (((x) << (r)) | ((x) >> (64 - (r))))
static uint64_t xxh64_buf(const uint8_t *p, size_t len, uint64_t seed) {
    const uint64_t P1 = 0x9E3779B185EBCA87ull, P2 = 0xC2B2AE3D27D4EB4Full,
                   P3 = 0x165667B19E3779F9ull, P4 = 0x85EBCA77C2B2AE63ull,
                   P5 = 0x27D4EB2F165667C5ull;
    const uint8_t *e = p + len;
    uint64_t h;
    if (len >= 32) {
        uint64_t v1 = seed + P1 + P2, v2 = seed + P2, v3 = seed, v4 = seed - P1;
        for (; e - p >= 32; p += 32) {
            uint64_t k;
            memcpy(&k, p, 8);      v1 = XXH64_ROL(v1 + k * P2, 31) * P1;
            memcpy(&k, p + 8, 8);  v2 = XXH64_ROL(v2 + k * P2, 31) * P1;
            memcpy(&k, p + 16, 8); v3 = XXH64_ROL(v3 + k * P2, 31) * P1;
            memcpy(&k, p + 24, 8); v4 = XXH64_ROL(v4 + k * P2, 31) * P1;
        }
        h = XXH64_ROL(v1, 1) + XXH64_ROL(v2, 7) + XXH64_ROL(v3, 12) + XXH64_ROL(v4, 18);
        uint64_t vs[4] = { v1, v2, v3, v4 };
        for (int i = 0; i < 4; i++) h = (h ^ (XXH64_ROL(vs[i] * P2, 31) * P1)) * P1 + P4;
    } else {
        h = seed + P5;
    }
    h += len;
    for (; e - p >= 8; p += 8) {
        uint64_t k; memcpy(&k, p, 8);
        h ^= XXH64_ROL(k * P2, 31) * P1;
        h = XXH64_ROL(h, 27) * P1 + P4;
    }
    if (e - p >= 4) {
        uint32_t k; memcpy(&k, p, 4);
        h ^= (uint64_t)k * P1;
        h = XXH64_ROL(h, 23) * P2 + P3;
        p += 4;
    }
    for (; p < e; p++) {
        h ^= (uint64_t)(*p) * P5;
        h = XXH64_ROL(h, 11) * P1;
    }
    h ^= h >> 33; h *= P2; h ^= h >> 29; h *= P3; h ^= h >> 32;
    return h;
}

static uint64_t hash_host_fd_xxh64(int h, uint64_t expected) {
#ifndef _WIN32
    struct stat st;
    if (h < 0 || fstat(h, &st) != 0) return 0;
    size_t sz = (size_t)st.st_size;
    if (sz == 0) return xxh64_buf((const uint8_t *)"", 0, 0);
    static int trust = -1;
    if (trust < 0) {
        const char *e = getenv("WZM_TRUST_SHARDS");
        trust = (e && !strcmp(e, "1")) ? 1 : 0;
    }
    if (trust) return expected;
    uint8_t *buf = (uint8_t *)malloc(sz);
    if (!buf) return 0;
    size_t got = 0;
    while (got < sz) {
        ssize_t r = pread(h, buf + got, sz - got, (off_t)got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    uint64_t hash = (got == sz) ? xxh64_buf(buf, sz, 0) : 0;
    free(buf);
    if (hash != expected) {
        static const uint8_t salt[8] = { 'S','A','L','T','I','N','G', 0 };
        uint64_t cur = hash;
        for (int i = 0; i < 4 && cur != expected; i++) cur = xxh64_buf(salt, 8, cur);
        if (cur == expected) hash = cur;
    }
    return hash;
#else
    (void)h; return expected;
#endif
}

static int hook_log_on(void) {
    if (g_hook_log < 0) {
        const char *e = getenv("WZM_HOOK_LOG");
        g_hook_log = (e && !strcmp(e, "1")) ? 1 : 0;
    }
    return g_hook_log;
}

static void run_lua_chunk_452_out(Ctx *c, uint64_t L, const char *src, const char *name, char *out, size_t outsz) {
    if (out && outsz) out[0] = 0;
    if (!L || IsBadWritePtr((void *)(uintptr_t)L, 0x40)) return;
    uint64_t old_top = ld64(L + 0x28);
    uint64_t limit   = ld64(L + 0x30);
    uint64_t stack0  = ld64(L + 0x38);
    if (!old_top || IsBadReadPtr((void *)(uintptr_t)old_top, 8)) return;
    int64_t top_off = (stack0 && old_top >= stack0 && old_top <= limit) ? (int64_t)(old_top - stack0) : -1;

    Ctx saved = *c;
    size_t len = strlen(src);
    char *gsrc = (char *)rt_galloc(len + 1, 8);
    char *gname = (char *)rt_galloc(strlen(name) + 1, 8);
    memcpy(gsrc, src, len + 1);
    memcpy(gname, name, strlen(name) + 1);

    /* lua_load(L, buf, len, chunkname, NULL) */
    c->x[0] = L;
    c->x[1] = (uint64_t)(uintptr_t)gsrc;
    c->x[2] = (uint64_t)len;
    c->x[3] = (uint64_t)(uintptr_t)gname;
    c->x[4] = 0;
    c->x[30] = 0;
    rt_call(c, IMG(OFF452_LUA_LOAD));
    int load_rc = (int)c->x[0];
    int pcall_rc = -1;
    if (load_rc == 0) {
        c->x[0] = L; c->x[1] = 0; c->x[2] = 1; c->x[3] = 0; c->x[30] = 0;
        rt_call(c, IMG(OFF452_LUA_PCALL));
        pcall_rc = (int)c->x[0];
    }
    c->x[0] = L; c->x[1] = (uint64_t)(int64_t)-1; c->x[2] = 0; c->x[30] = 0;
    rt_call(c, IMG(OFF452_LUA_TOLSTRING));
    uint64_t sptr = c->x[0];
    if (sptr && !IsBadReadPtr((void *)(uintptr_t)sptr, 1)) {
        const char *msg = (const char *)(uintptr_t)sptr;
        if (msg[0]) {
            if (out && outsz) snprintf(out, outsz, "%s", msg);
            else { fprintf(stderr, "[452-lua] %s (load=%d pcall=%d): %.200s\n", name, load_rc, pcall_rc, msg); fflush(stderr); }
        }
    } else if (load_rc != 0 || pcall_rc != 0) {
        fprintf(stderr, "[452-lua] %s failed (load=%d pcall=%d)\n", name, load_rc, pcall_rc);
        fflush(stderr);
    }
    uint64_t cur_stack0 = ld64(L + 0x38);
    st64(L + 0x28, (top_off >= 0 && cur_stack0) ? (cur_stack0 + (uint64_t)top_off) : old_top);
    rt_gfree(gsrc);
    rt_gfree(gname);
    *c = saved;
}
static void run_lua_chunk_452(Ctx *c, uint64_t L, const char *src, const char *name) {
    run_lua_chunk_452_out(c, L, src, name, NULL, 0);
}

static uint64_t get_lua_state_452(void) {
    uint64_t slot_addr = IMG(OFF452_LUA_SLOT);
    if (IsBadReadPtr((void *)(uintptr_t)slot_addr, 8)) return 0;
    uint64_t holder = ld64(slot_addr);
    if (!holder || IsBadReadPtr((void *)(uintptr_t)holder, 8)) return 0;
    uint64_t L = ld64(holder);
    return (L && !IsBadWritePtr((void *)(uintptr_t)L, 0x40)) ? L : 0;
}

void wzm452_before_match_lua(Ctx *c) {
    if (g_in_lua) return;
    uint64_t L = get_lua_state_452();
    if (!L) return;
    g_in_lua = 1;
    run_lua_chunk_452(c, L, LUA_452_RESTORE_UNLOCKS, "wzm452_restore_unlocks");
    g_in_lua = 0;
}

#if WZM_DEV
static void check_auto_shot_452(uint64_t frame) {
    extern volatile int rt_shot_request;
    static int parsed;
    static uint64_t shots[8];
    static int nshots;
    if (!parsed) {
        parsed = 1;
        const char *e = getenv("WZM_DIAG_SHOT");
        if (e && *e) {
            while (*e && nshots < 8) {
                char *end = NULL;
                unsigned long long v = strtoull(e, &end, 10);
                if (end == e) break;
                if (v > 0) shots[nshots++] = (uint64_t)v;
                e = (*end == ',' || *end == ':') ? end + 1 : end;
            }
        }
    }
    for (int i = 0; i < nshots; i++) {
        if (shots[i] == frame) {
            shots[i] = 0;
            rt_shot_request = 1;
            fprintf(stderr, "[452-shot] requested screenshot at LUI frame %llu\n", (unsigned long long)frame);
            fflush(stderr);
        }
    }
    if ((frame % 15) == 0) {
        FILE *sf = fopen("wzm_shot.flag", "rb");
        if (sf) {
            fclose(sf);
            remove("wzm_shot.flag");
            rt_shot_request = 1;
            fprintf(stderr, "[452-shot] wzm_shot.flag -> requested screenshot at LUI frame %llu\n", (unsigned long long)frame);
            fflush(stderr);
        }
    }
}
#endif

/* The engine main thread alone ticks CDNi, and it waits for the fastfile loader while that reads the PSO cache and
 * hands it to vkCreatePipelineCache: the CDNi line then keeps showing state=20 although its tick has finished. */
void rt_target_boot_status(void) {
    uint64_t cdni = IMG(0x5759db8ull);
    uint32_t st = ld32(cdni), nst = ld32(cdni + 4), pst = ld32(cdni + 8);
    uint8_t b0 = ld8(IMG(0x5759db0ull)), b1 = ld8(IMG(0x5759db1ull));
    uint8_t f1 = ld8(IMG(0x57599e1ull)), f4 = ld8(IMG(0x57599e4ull)), f6 = ld8(IMG(0x57599e6ull));
    uint64_t np = (st < 34) ? ld64(IMG(0x5337bf0ull) + (uint64_t)st * 8) : 0;
    const char *sname = (np >= rt_img_base && np - rt_img_base < 0x10000000ull) ? (const char *)(uintptr_t)np : "?";
    const char *sub = (const char *)(uintptr_t)(cdni + 0x20);
    const char *hist = (const char *)(uintptr_t)(cdni + 0x90);
    const char *prompt = (const char *)(uintptr_t)IMG(0x575a590ull);
    const char *errstr = (const char *)(uintptr_t)IMG(0x5998a68ull);
    fprintf(stderr, "[452-cdni] state=%u(%s) next=%u prev=%u sub=\"%.48s\" hist=\"%.48s\" prompt=\"%.64s\" err=\"%.64s\" flags(db0=%u db1=%u 9e1=%u 9e4=%u 9e6=%u)\n",
            st, sname, nst, pst, sub, hist, prompt, errstr, b0, b1, f1, f4, f6);
    fprintf(stderr, "[452-loader] psob=%s game-pso-cache=%s\n",
            rt_fd_path_open("/shadercache/pipeline_cache.psob") ? "open" : "closed", rt_pcache_game_state());
}

static void init_perf_452_once(void) {
    static volatile int done;
    if (__builtin_expect(__atomic_load_n(&done, __ATOMIC_ACQUIRE), 1)) return;
    if (__atomic_exchange_n(&done, 1, __ATOMIC_ACQ_REL) == 0) {
        static const RtWorkersConfig wcfg = {
            .worker_fn      = 0x3bdb79cull,
            .thread_spawn   = 0x3ed21c8ull,
            .desc_table     = 0xc309fe8ull,
            .desc_stride    = 0x30u,
            .desc_copy_off  = 0x18u,
            .desc_copy_len  = 0x11u,
            .dvar_got       = 0x54d4788ull,
            .sleep_cnt      = 0xc30aa94ull,
            .wake_wait_fn   = 0x3ed2350ull,
            .wake_set_fn    = 0x3ed2f18ull,
            .wake_reset_fn  = 0ull,
            .event_init_fn  = 0ull,
            .use_futex_wake = 1,
            .ctx_ids        = { 40, 41, 42, 43 },
        };
        static const RtSlHeapConfig slcfg = {
            .pool_obj    = 0xcdcc480ull,
            .alloc_fn    = 0x365d3ccull,
            .free_fn     = 0x365e05cull,
            .reset_fn    = 0x365d340ull,
            .from_str_fn = 0x3c8ed50ull,
            .unit_bytes  = 8u,
            .hdr_reserve = 0x40u,
            .text_offset = 0x14u,
        };
        rt_workers_register(&wcfg);
        rt_sl_heap_register(&slcfg);
    }
}

int rt_fn_hook_452(Ctx *c, uint64_t off) {
    init_perf_452_once();
    switch (off) {
    case OFF452_SYS_INIT_WORKERS:
        rt_workers_on_boot(c);
        return 0;
    case OFF452_SYS_CHECK_WORKERS:
        rt_workers_on_frame(c);
        return 0;
    case OFF452_SYS_WORKER_THREAD:
        rt_workers_on_entry(c);
        return 0;
    case OFF452_WORKER_WAKE_WAIT:
        return rt_workers_on_wake(c, 0);
    case OFF452_WORKER_WAKE_SET:
        return rt_workers_on_wake(c, 1);
    case OFF452_WORKER_WAKE_RESET:
        return rt_workers_on_wake(c, 2);
    case OFF452_WORKER_SLOT_INDEX: {
        int ex = rt_workers_extra_index();
        if (ex >= 0 && ex < 4) {
            static const uint64_t extra_slots[4] = { 7, 4, 3, 2 };
            c->x[0] = extra_slots[ex];
            return 1;
        }
        return 0;
    }
    case OFF452_FIXEDHEAP_ALLOC:
    case OFF452_FIXEDHEAP_FREE:
    case OFF452_FIXEDHEAP_RESET:
    case OFF452_SL_FROM_STRING:
        return rt_sl_pool_hook(c, off);
    case OFF452_ARXAN_BOOT_GUARD: {
        static int once;
        if (!once) {
            once = 1;
            fprintf(stderr, "[452] skipped Arxan startup anti-tamper guard 0x10e3710\n");
            fflush(stderr);
        }
        return 1;
    }
    case OFF452_IS_GPU_SUPPORTED:
    case OFF452_IS_MEM_SUPPORTED: {
        c->x[0] = 1;
        return 1;
    }
    case OFF452_SHARD_XXHASH: {
        extern int rt_fd_host_handle(int fd);
        int gfd = (int)c->x[0];
        uint64_t expected = c->x[1];
        int h = rt_fd_host_handle(gfd);
        if (h < 0) return 0;
        uint64_t got = hash_host_fd_xxh64(h, expected);
        static volatile long n_hashed;
        long cnt = __atomic_add_fetch(&n_hashed, 1, __ATOMIC_RELAXED);
        if (cnt == 1 || (cnt % 5000) == 0) {
            fprintf(stderr, "[452] CacheValidation fast-hashed %ld shards\n", cnt);
            fflush(stderr);
        }
        c->x[0] = got;
        return 1;
    }
    case OFF452_LUI_FRAME: {
        g_lui_frames++;
        if (g_lui_frames == 1) {
            fprintf(stderr, "[452] first LUI frame reached!\n");
            fflush(stderr);
        }
#if WZM_DEV
        check_auto_shot_452(g_lui_frames);
#endif
        wzm452_poll_match_triggers(c);
        int in_match = wzm452_is_in_match();
        if (!g_in_lua && (g_lui_frames == 1 || (g_lui_frames % (in_match ? 10 : 15)) == 0)) {
            if (g_lui_frames == 60) wzm452_capture_lua_assets(c);
            uint64_t L = get_lua_state_452();
            if (L) {
                static uint64_t s_init_L;
                static int s_setup_done, s_pause_open;
                g_in_lua = 1;
                /* Optional live Lua directive file trigger (wzm_lua_cmd.flag) for result-line verification */
                {
                    FILE *lf = fopen("wzm_lua_cmd.flag", "rb");
                    if (lf) {
                        char lsrc[2048];
                        size_t nr = fread(lsrc, 1, sizeof lsrc - 1, lf);
                        fclose(lf);
                        remove("wzm_lua_cmd.flag");
                        lsrc[nr] = 0;
                        if (nr > 0) {
                            char lout[4096] = {0};
                            run_lua_chunk_452_out(c, L, lsrc, "wzm452_cmd", lout, sizeof lout);
                            dispatch_lua_lines_452(lout);
                        }
                    }
                }
                /* Apply INI/Overlay FOV via Lua OPTIONS_DATA_GENERATED.options.FOVMobile whenever dirty */
                if (wzm452_consume_fov_dirty()) {
                    char fsrc[512], fout[256] = {0};
                    int want_fov = wzm452_wanted_fov();
                    snprintf(fsrc, sizeof fsrc,
                        "local ok,msg=pcall(function() "
                        "local O=OPTIONS_DATA_GENERATED and OPTIONS_DATA_GENERATED.options and OPTIONS_DATA_GENERATED.options.FOVMobile "
                        "if O and OPTIONS and OPTIONS.GetOptionDvarOrProfileDataSetter then "
                        " local _,raw=debug.getupvalue(OPTIONS.GetOptionDvarOrProfileDataSetter(O),1) "
                        " if type(raw)=='function' then raw(O,0,%d); return 'log:fov applied='..%d end "
                        "end "
                        "if Engine and Engine.SetProfileData then Engine.SetProfileData('TargetHorizontalFoV',%d,0); return 'log:fov profile='..%d end "
                        "return '' end) return ok and (msg or '') or ''",
                        want_fov, want_fov, want_fov, want_fov);
                    run_lua_chunk_452_out(c, L, fsrc, "wzm452_fov", fout, sizeof fout);
                    dispatch_lua_lines_452(fout);
                }
                if (in_match) {
                    static uint64_t s_match_L;
                    if (L != s_match_L) {
                        s_match_L = L;
                        run_lua_chunk_452(c, L, LUA_452_SKIP_FENCES, "wzm452_fences");
                        if (wzm_surv_lua_len > 0) {
                            char sout[1024] = {0};
                            run_lua_chunk_452_out(c, L, (const char *)wzm_surv_lua, "wzmSurvival.lua", sout, sizeof sout);
                            dispatch_lua_lines_452(sout);
                        }
                        if (wzm_shop_lua_len > 0) {
                            char sout[1024] = {0};
                            run_lua_chunk_452_out(c, L, (const char *)wzm_shop_lua, "wzmShop.lua", sout, sizeof sout);
                            dispatch_lua_lines_452(sout);
                        }
                    }
                    /* Tick embedded Survival HUD, BO6 Shop, and Console HUD touch-widget filter */
                    {
                        char st_tbl[768], tsrc[1024], tout[4096] = {0};
                        wzm452_surv_state_lua(st_tbl, sizeof st_tbl);
                        snprintf(tsrc, sizeof tsrc,
                            "local S=rawget(_G,'WZMSurvival452') "
                            "if type(S)=='table' and type(S.tick)=='function' then return S.tick(%s) end return ''",
                            st_tbl);
                        run_lua_chunk_452_out(c, L, tsrc, "wzm452_surv_tick", tout, sizeof tout);
                        dispatch_lua_lines_452(tout);
                    }
                    char po[8] = {0};
                    run_lua_chunk_452_out(c, L, LUA_452_PAUSE_CHECK, "wzm452_pause", po, sizeof po);
                    int open = (po[0] == '1');
                    /* Only release menu_open when pause menu closes if BO6 shop is not currently open */
                    if (open != s_pause_open) {
                        s_pause_open = open;
                        if (open) rt_kbm_command("menu_open", "1");
                        else {
                            char sop[8] = {0};
                            run_lua_chunk_452_out(c, L, "local H=rawget(_G,'WZMShop452') return (H and H.open) and '1' or '0'", "wzm452_shop_open", sop, sizeof sop);
                            if (sop[0] != '1') rt_kbm_command("menu_open", "0");
                        }
                    }
                    s_init_L = 0;
                    s_setup_done = 0;
                } else {
                    if (s_pause_open) { s_pause_open = 0; rt_kbm_command("menu_open", "0"); }
                    char play_req[128] = {0};
                    if (L != s_init_L || !s_setup_done) {
                        run_lua_chunk_452(c, L, LUA_452_SKIP_FENCES, "wzm452_fences");
                        run_lua_chunk_452(c, L, LUA_452_FRONTEND_OPS, "wzm452_frontend_ops");
                        wzm452_bind_local_profile(c);
                        if (!wzm452_is_mp_active()) {
                            run_lua_chunk_452(c, L, LUA_452_UNLOCKS, "wzm452_unlocks");
                            run_lua_chunk_452(c, L, LUA_452_SEED_LOADOUTS, "wzm452_loadouts");
                        }
                        s_init_L = L;
                    }
                    run_lua_chunk_452_out(c, L, LUA_452_POLL_PLAY, "wzm452_play_poll", play_req, sizeof play_req);
                    if (!strcmp(play_req, "NEED_INIT")) {
                        s_setup_done = 0;
                        s_init_L = 0;
                        play_req[0] = 0;
                    } else if (!strcmp(play_req, "HUB_READY")) {
                        g_hub_play_ready = 1;
                        s_setup_done = 1;
                        play_req[0] = 0;
                        /* Re-check 3D operator display once per menu instance (cheap early return once displayed). */
                        run_lua_chunk_452(c, L, LUA_452_FRONTEND_OPS, "wzm452_frontend_ops");
                    } else if (play_req[0] == 0) {
                        g_hub_play_ready = 0;
                        /* Keep running frontend ops check while on Gear Up / submenus or before hub finishes. */
                        run_lua_chunk_452(c, L, LUA_452_SKIP_FENCES, "wzm452_fences");
                        run_lua_chunk_452(c, L, LUA_452_FRONTEND_OPS, "wzm452_frontend_ops");
                    }
                    if (!play_req[0] && g_ui_play_clicked) {
                        g_ui_play_clicked = 0;
                        const PlayPreset452 *p = &g_presets_452[g_ui_preset_idx];
                        snprintf(play_req, sizeof play_req, "%s %s 5 2 2", p->map, p->mode);
                    }
                    if (play_req[0]) {
                        char map[32] = "nuketown", mode[32] = "tdm";
                        int en = 5, al = 2, df = 2;
                        sscanf(play_req, "%31s %31s %d %d %d", map, mode, &en, &al, &df);
                        g_hub_play_ready = 0;
                        fprintf(stderr, "[452-ui] PLAY button clicked -> launching %s (%s)\n", map, mode);
                        fflush(stderr);
                        g_in_lua = 0;
                        extern int wzm452_is_frontend_room(void);
                        if (!wzm452_is_frontend_room()) wzm452_before_match_lua(c);
                        wzm452_capture_lua_assets(c);
                        wzm452_queue_match(map, mode, en, al, df);
                        g_in_lua = 1;
                    }
                }
                if (g_lui_frames == 30 || g_lui_frames == 90 || g_lui_frames == 180 || (g_lui_frames % 300) == 0) {
                    run_lua_chunk_452(c, L, LUA_452_MENU_STATUS, "wzm452_status");
                    uint32_t clc0 = 0xffffffffu;
                    uint64_t c0p = ld64(IMG(0x54bb7e8ull));
                    if (c0p && !IsBadReadPtr((void *)(uintptr_t)c0p, 16)) clc0 = ld32(c0p + 8);
                    fprintf(stderr, "[452-state] frame=%llu level=%d clc0=%u net=%u cls=%u mode=%u in_match=%d\n",
                            (unsigned long long)g_lui_frames, (int32_t)ld32(IMG(0xc11a688ull)),
                            clc0, ld32(IMG(0x67efe20ull)), ld32(IMG(0xcdcd768ull)), (unsigned)ld8(IMG(0xc115ea8ull)), in_match);
                    fflush(stderr);
                }
                g_in_lua = 0;
            }
            wzm452_apply_gfx_dvars();
        }
        return 0;
    }
    case OFF452_FENCE_PASS_CHECK: {
        uint64_t lr = c->x[30] - rt_img_base;
        if (lr == OFF452_FRONTEND_PASS_A || lr == OFF452_FRONTEND_PASS_B) {
            if (hook_log_on()) fprintf(stderr, "[452] frontend fence check @%#llx -> pass\n", (unsigned long long)lr);
            c->x[0] = 1;
            return 1;
        }
        return 0;
    }
    case OFF452_FATAL_ERROR: {
        fprintf(stderr, "[452] fatal error hook hit (x0=%#llx x1=%#llx x2=%#llx lr=%#llx)\n",
                (unsigned long long)c->x[0], (unsigned long long)c->x[1],
                (unsigned long long)c->x[2], (unsigned long long)(c->x[30] - rt_img_base));
        if (c->x[1] && !IsBadReadPtr((void *)(uintptr_t)c->x[1], 1)) {
            fprintf(stderr, "[452] fatal x1: %.240s\n", (const char *)(uintptr_t)c->x[1]);
        }
        if (c->x[2] && !IsBadReadPtr((void *)(uintptr_t)c->x[2], 1)) {
            fprintf(stderr, "[452] fatal x2: %.240s\n", (const char *)(uintptr_t)c->x[2]);
        }
        uint64_t errbuf = IMG(0xbeb489cull);
        if (!IsBadReadPtr((void *)(uintptr_t)errbuf, 1) && *(const char *)(uintptr_t)errbuf) {
            fprintf(stderr, "[452] Com_Error buf: %.500s\n", (const char *)(uintptr_t)errbuf);
        }
        /* Walk guest frame pointer chain for caller backtrace */
        fprintf(stderr, "[452] backtrace:");
        uint64_t fp = c->x[29];
        for (int i = 0; i < 12 && fp && !(fp & 7) && !IsBadReadPtr((void *)(uintptr_t)fp, 16); i++) {
            uint64_t prev = ld64(fp);
            uint64_t ret = ld64(fp + 8);
            if (ret >= rt_img_base && ret - rt_img_base < 0x10000000ull)
                fprintf(stderr, " <- 0x%llx", (unsigned long long)(ret - rt_img_base));
            else
                fprintf(stderr, " <- %#llx", (unsigned long long)ret);
            if (prev <= fp || prev - fp > 0x100000) break;
            fp = prev;
        }
        fprintf(stderr, "\n");
        fflush(stderr);
        return 0;
    }
    case OFF452_MANIFEST_DECODE: {
        if (hook_log_on()) fprintf(stderr, "[452] manifest decode called (len=%llu)\n", (unsigned long long)c->x[1]);
        return 0;
    }
    case OFF452_CURL_SETOPT_A:
    case OFF452_CURL_SETOPT_B: {
        extern int rt_net_is_offline(void);
        unsigned opt = (unsigned)c->x[1];
        uint64_t v = c->x[2];
        if (opt == 10002 && v && !IsBadReadPtr((void *)(uintptr_t)v, 16)) {
            const char *u = (const char *)(uintptr_t)v;
            if (rt_net_is_offline() && !strncmp(u, "https://", 8)) {
                const char *h = u + 8;
                if (!strncmp(h, "prod.cdni.callofduty.com", 24) ||
                    !strncmp(h, "dev.cdni.callofduty.com", 23) ||
                    !strncmp(h, "cod-assets.cdn.callofduty.com", 29)) {
                    size_t L = strlen(u);
                    char *nu = (char *)malloc(L + 8);
                    if (nu) {
                        if (!strncmp(h, "dev.cdni.callofduty.com", 23) && !strstr(h, "dummy-file")) {
                            snprintf(nu, L + 8, "http://prod.cdni.callofduty.com%s", h + 23);
                        } else {
                            memcpy(nu, "http://", 7);
                            memcpy(nu + 7, h, L - 8 + 1);
                        }
                        c->x[2] = (uint64_t)(uintptr_t)nu;
                        static int nr = 0;
                        if (nr < 30) {
                            nr++;
                            fprintf(stderr, "[452-net] offline: %s -> plain http (local CDN)\n", nu);
                            fflush(stderr);
                        }
                    }
                }
            }
        }
        if (opt == 13 && v == 20 && rt_net_is_offline()) c->x[2] = 1800;
        return 0;
    }
    case OFF452_BDNET_SETSTATUS: {
        extern int rt_net_is_offline(void);
        if (rt_net_is_offline() && (int32_t)c->x[1] == -2) {
            static int nlog;
            if (nlog++ < 10) {
                fprintf(stderr, "[452-net] bdNet status ONLINE_FAILED (-2) -> DONE (2) (offline LAN mode)\n");
                fflush(stderr);
            }
            c->x[1] = 2;
        }
        return 0;
    }
    case OFF452_BDNET_PUMP: {
        extern int rt_net_is_offline(void);
        if (rt_net_is_offline() && c->x[0] && !IsBadWritePtr((void *)(uintptr_t)(c->x[0] + 0x5618), 0x640)) {
            int32_t st = (int32_t)ld32(c->x[0] + 0x5c48);
            uint8_t *pf = (uint8_t *)(uintptr_t)(c->x[0] + 0x561c);
            if (st == 1 && (pf[0] || pf[1])) {
                static int nlog;
                if (nlog++ < 10) {
                    fprintf(stderr, "[452-net] bdNet pump: disabled internet STUN discovery (%u,%u) -> LAN mode\n",
                            pf[0], pf[1]);
                    fflush(stderr);
                }
                pf[0] = 0;
                pf[1] = 0;
            }
        }
        return 0;
    }
    default:
        return wzm452_match_fn_hook(c, off);
    }
}
