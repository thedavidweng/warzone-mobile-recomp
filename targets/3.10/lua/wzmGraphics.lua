-- ADVANCED GRAPHICS (PC): the offline port's own graphics settings, opened from a button on the game's Graphics
-- settings page or with F10 anywhere. Run by runtime/lab_offline.c about 5 times a second; the native side passes
-- the current values (WZM_CFG, from runtime/gfx_settings.c) and whether F10 was pressed (WZM_TOGGLE), and applies
-- the "set:key=value" lines this returns (one per change; "log:..." lines are only logged).
local G=rawget(_G,'ProjectWZMGfx')
if not G or G.v~=2 then
 G={v=2,pending={},cfg={},log={}}
 rawset(_G,'ProjectWZMGfx',G)
 local function onoff(restart) return {{1,'ON'},{0,'OFF'}} end
 local R='AFTER RESTART'
 G.tabs={
  {name='DISPLAY',rows={
   {key='render_scale',label='RENDER RESOLUTION',opts={{0,'GAME'},{50,'50%'},{67,'67%'},{75,'75%'},{85,'85%'},{100,'100%'}}},
   {key='upscaler',label='UPSCALER',opts={{'fsr1','FSR 1'},{'linear','BILINEAR'}}},
   {key='fsr_sharpness',label='FSR SHARPNESS',opts={{0,'MAX'},{0.25,'HIGH'},{0.5,'MEDIUM'},{1,'LOW'},{2,'MIN'}}},
   {key='fps_limit',label='FRAME RATE LIMIT',opts={{0,'GAME'},{30,'30'},{60,'60'},{90,'90'},{120,'120'},{144,'144'},{240,'240'},{1000,'UNLIMITED'}}},
   {key='vsync',label='V-SYNC',note=R,opts={{1,'ON'},{0,'OFF'}}},
   {key='frame_pacing',label='FRAME PACING',opts={{0,'DIRECT WHEN LIMITED'},{1,'ALWAYS THE GAME\'S'}}},
   {key='overlay',label='PERFORMANCE OVERLAY',opts=onoff()},
   {key='menu_style',label='MAIN MENU STYLE',note=R,opts={{'pc','PC'},{'mobile','MOBILE (GAME)'}}},
   {key='menu_bg',label='MAIN MENU BACKGROUND',opts={{0,'3D SCENE'},{1,'PICTURE'}}},
   {key='hud_style',label='IN-MATCH HUD',opts={{'console','CONSOLE (MW2)'},{'mobile','MOBILE (TOUCH)'}}},
   {key='game_fov',label='FIELD OF VIEW',opts={{-1,'GAME'},{60,'60'},{70,'70'},{80,'80'},{90,'90'},{100,'100'},{110,'110'},{120,'120'}}},
  }},
  {name='IMAGE',rows={
   {key='engine_upscaler',label='ENGINE UPSCALER',opts={{-1,'GAME'},{0,'OFF'},{2,'CAS SHARPEN'},{3,'FSR 1'},{4,'FSR 2'}}},
   {key='upscale_quality',label='UPSCALING QUALITY',opts={{-1,'GAME'},{0,'ULTRA PERF.'},{1,'PERFORMANCE'},{2,'BALANCED'},{3,'QUALITY'},{4,'ULTRA QUALITY'},{6,'NATIVE'}}},
   {key='aa_mode',label='ANTI-ALIASING',opts={{-1,'GAME'},{0,'OFF'},{1,'SMAA 1X'},{2,'SMAA T2X'},{3,'FILMIC SMAA T2X'}}},
   {key='smaa_quality',label='SMAA QUALITY',opts={{-1,'GAME'},{0,'VERY LOW'},{1,'LOW'}}},
   {key='colorblind',label='COLOUR-BLIND FILTER',opts={{-1,'OFF'},{1,'PROTANOPE'},{2,'DEUTERANOPE'},{3,'TRITANOPE'}}},
  }},
  {name='DETAIL',rows={
   {key='game_visual_quality',label='RENDER PRESET',opts={{-1,'GAME'},{0,'PEAK'},{1,'V. HIGH'},{2,'HIGH'},{3,'MEDIUM'},{4,'LOW'},{5,'V. LOW'}}},
   {key='texture_quality',label='TEXTURE QUALITY',note=R,opts={{0,'LOW'},{1,'MEDIUM'},{2,'HIGH'}}},
   -- streamed high-detail textures / models from the game's CDN (runtime/shims_io.c texture_dl_on; launcher > Game)
   {key='texture_dl',label='TEXTURE DOWNLOAD',opts={{1,'ON'},{0,'OFF (LOWER DETAIL)'}}},
   {key='shader_quality',label='SHADER QUALITY',note=R,opts={{-1,'GAME'},{0,'DEFAULT'},{1,'MEDIUM'},{2,'LOW'}}},
   {key='lighting',label='DETAIL LEVEL',opts={{-1,'GAME'},{4,'NORMAL'},{5,'HIGH'},{6,'EXTRA'},{7,'ULTRA'}}},
   {key='shadow_cascades',label='SHADOW CASCADES',opts={{-1,'GAME'},{0,'1'},{1,'1-2'},{2,'2-3'}}},
   {key='texture_filter',label='TEXTURE FILTERING',opts={{-1,'GAME'},{1,'BILINEAR'},{2,'2X'},{3,'4X'},{4,'8X'},{5,'16X'}}},
   {key='anisotropy',label='ANISOTROPY OVERRIDE',note=R,opts={{0,'OFF'},{2,'2X'},{4,'4X'},{8,'8X'},{16,'16X'}}},
   {key='game_shadow_quality',label='SHADOW QUALITY',opts={{-1,'GAME'},{0,'LOW'},{1,'MEDIUM'},{2,'HIGH'}}},
   {key='ao_mode',label='AMBIENT OCCLUSION',opts={{-1,'GAME'},{0,'OFF'},{1,'GTAO'},{2,'MDAO'},{3,'GTAO + MDAO'}}},
   {key='ao_quality',label='AO QUALITY',opts={{-1,'GAME'},{0,'LOW'},{1,'MEDIUM'},{2,'HIGH'},{3,'ULTRA'}}},
   {key='reflections',label='WATER REFLECTIONS',opts={{-1,'GAME'},{0,'OFF'},{1,'DEPTH'},{2,'DEPTH + SSR'}}},
  }},
  {name='MOUSE',sub='KEYBOARD + MOUSE IN A MATCH. 1:1 MOUSE AIM: SENSITIVITY 1.0 = 0.1 DEGREES PER MOUSE COUNT. IN MENUS THE MOUSE CLICKS.',rows={
   {key='keyboard_mouse',label='KEYBOARD + MOUSE',opts=onoff()},
   {key='mouse_aim',label='MOUSE AIM',opts={{'direct','1:1 (DIRECT)'},{'stick','STICK EMULATION'}}},
   {key='mouse_sensitivity',label='MOUSE SENSITIVITY',opts={{0.25,'0.25'},{0.5,'0.5'},{0.75,'0.75'},{1,'1.0'},{1.25,'1.25'},{1.5,'1.5'},{2,'2.0'},{3,'3.0'},{4,'4.0'}}},
   {key='mouse_sensitivity_y',label='VERTICAL SENSITIVITY',opts={{0.5,'0.5X'},{0.75,'0.75X'},{1,'1X'},{1.25,'1.25X'},{1.5,'1.5X'}}},
   {key='mouse_smoothing',label='MOUSE SMOOTHING',opts={{0,'OFF'},{10,'10 MS'},{25,'25 MS'},{50,'50 MS'}}},
   {key='invert_y',label='INVERT VERTICAL',opts={{0,'OFF'},{1,'ON'}}},
   {key='aim_toggle',label='AIM DOWN SIGHTS',opts={{0,'HOLD'},{1,'TOGGLE'}}},
   {key='kbm_prompts',label='BUTTON PROMPTS',opts={{1,'YOUR KEYS'},{0,'CONTROLLER BUTTONS'}}},
   {key='switch_layout',label='SWITCH PRO BUTTONS',opts={{'label','AS PRINTED (A = A)'},{'position','XBOX POSITIONS'}}},
   {key='pad_pointer',label='CONTROLLER IN GAME MENUS',opts={{0,'D-PAD FOCUS'},{1,'POINTER'}}},
  }},
  {name='KEYS',sub='SET REPLACES, ADD ADDS ONE MORE (UP TO 4), RESET RESTORES THE DEFAULT. ESC CANCELS.',rows={
   {kb='move_forward',label='MOVE FORWARD'},{kb='move_back',label='MOVE BACK'},{kb='move_left',label='MOVE LEFT'},{kb='move_right',label='MOVE RIGHT'},
   {kb='fire',label='FIRE'},{kb='aim',label='AIM DOWN SIGHTS'},{kb='jump',label='JUMP'},{kb='crouch',label='CROUCH / SLIDE'},
   {kb='sprint',label='SPRINT'},{kb='reload',label='RELOAD / INTERACT'},{kb='switch_weapon',label='SWITCH WEAPON'},{kb='tactical',label='TACTICAL'},
   {kb='lethal',label='LETHAL'},{kb='melee',label='MELEE'},{kb='menu',label='MENU'},{kb='map',label='MAP / SCORES'},
   {kb='dpad_up',label='D-PAD UP'},{kb='dpad_down',label='D-PAD DOWN'},{kb='dpad_left',label='D-PAD LEFT'},{kb='dpad_right',label='D-PAD RIGHT'},
   {kb='free_mouse',label='FREE THE MOUSE (HOLD)'},
  }},
  {name='FIXES',sub='FIXES OF THE PC PORT. ON IS RECOMMENDED; TURN ONE OFF ONLY TO TEST.',rows={
   {key='vt_decode',label='BR TERRAIN TILE DECODE',opts=onoff()},
   {key='subgroup_size',label='VISIBILITY SHADER',note=R,opts={{1,'PLAIN (FIX)'},{0,'GPU WAVE OPS'}}},
   {key='load_sync',label='LOADING SYNC',note=R,opts=onoff()},
   {key='image1d_transition',label='1-D IMAGE LAYOUT FIX',note=R,opts=onoff()},
   {key='invariant_position',label='INVARIANT POSITIONS',note=R,opts=onoff()},
   {key='static_shading_rate',label='FIXED SHADING RATE',note=R,opts=onoff()},
   {key='pipeline_cache',label='PIPELINE CACHE ON DISK',note=R,opts=onoff()},
   {key='astc_gpu',label='GPU TEXTURE DECODING',note=R,opts=onoff()},
   {key='half_float_shaders',label='HALF-FLOAT SHADERS',note=R,opts=onoff()},
   {key='depth_clamp_fix',label='DEPTH CLAMP FIX',opts=onoff()},
   {key='queue_order',label='SECOND-QUEUE SYNC',note=R,opts=onoff()},
  }},
  {name='EXPERIMENTAL',sub='EARLIER TEST SWITCHES. OFF / DEFAULT IS RECOMMENDED.',rows={
   {key='shadow_compare_fix',label='SHADOW COMPARE IN SHADER',note=R,opts=onoff()},
   {key='shadow_compare_bias',label='SHADOW COMPARE BIAS',note=R,opts={{1,'1'},{16,'16'},{1000000,'ALWAYS LIT'}}},
   {key='linear_depth32',label='32-BIT LINEAR DEPTH',note=R,opts=onoff()},
   {key='depth24_emulation',label='24-BIT SHADOW DEPTH',note=R,opts=onoff()},
   {key='ftou_floor',label='FLOAT-TO-UINT FLOOR',note=R,opts=onoff()},
   {key='single_queue',label='SINGLE GPU QUEUE',note=R,opts=onoff()},
   {key='depth_bias_live',label='LIVE DEPTH BIAS',note=R,opts=onoff()},
   {key='depth_match_bias',label='DEPTH MATCH TOLERANCE',opts={{0,'OFF'},{4,'4'},{16,'16'},{64,'64'}}},
   {key='depth_bias_scale',label='DEPTH BIAS SCALE',note=R,opts={{0.5,'0.5X'},{1,'1X'},{2,'2X'},{4,'4X'}}},
   {key='depth_slope_scale',label='DEPTH SLOPE SCALE',note=R,opts={{0.5,'0.5X'},{1,'1X'},{2,'2X'},{4,'4X'}}},
   {key='depth_bias_add',label='DEPTH BIAS ADD',note=R,opts={{-8,'-8'},{0,'0'},{8,'+8'}}},
   {key='device_spec',label='MAP DETAIL (DEVICE TIER)',note=R,opts={{-1,'FULL (PHONE)'},{0,'LOW'}}},
  }},
 }
 -- Android (the Recomp Mod APK, tools/android/wzm_android.js): no PC display / mouse / key / Vulkan-fix options there;
 -- update checks and the controller choice instead.
 G.android=type(WZM_CFG)=='table' and WZM_CFG.platform=='android'
 if G.android then
  -- MOUSE / KEYS: keyboard + mouse in a match (wzm_android.js [kbm], 2026-12-13); the mouse always aims 1:1 there, the
  -- controller rows of the PC MOUSE tab are elsewhere (CONTROLLER IN GAME MENUS on DISPLAY) or PC only (Switch Pro)
  local dropTab={FIXES=true,EXPERIMENTAL=true}
  local dropRow={upscaler=true,fsr_sharpness=true,vsync=true,frame_pacing=true,overlay=true,anisotropy=true,menu_bg=true,
   mouse_aim=true,mouse_smoothing=true,switch_layout=true,pad_pointer=true}
  local tabs={}
  for _,t in ipairs(G.tabs) do
   if not dropTab[t.name] then
    local rows={} for _,r in ipairs(t.rows) do if not (r.key and dropRow[r.key]) then rows[#rows+1]=r end end
    t.rows=rows;tabs[#tabs+1]=t
   end
  end
  -- TEXTURE DOWNLOAD on Android = the map detail stream (Prefetch 'mainHub', G.lnMapDetail; also on the launcher page)
  for _,t in ipairs(tabs) do for i,r in ipairs(t.rows) do if r.key=='texture_dl' then
   t.rows[i]={key='map_detail_dl',label='MAP DETAIL DOWNLOAD',opts={{1,'ON'},{0,'OFF (LOWER DETAIL)'}}}
  end end end
  local disp=tabs[1].rows
  -- MAIN MENU STYLE (wzm_android.js sends the setting as menu_style_set; the PC menus work by touch too)
  for i,r in ipairs(disp) do if r.key=='menu_style' then
   disp[i]={key='menu_style_set',label='MAIN MENU STYLE',opts={{'pc','PC (TOUCH OR CONTROLLER)'},{'mobile','MOBILE (GAME)'}}}
  elseif r.key=='render_scale' then   -- wzm_android.js: the engine's render size (0x188a710), applied live
   disp[i]={key='render_scale',label='RENDER RESOLUTION',opts={{0,'GAME'},{100,'100%'},{90,'90%'},{80,'80%'},{70,'70%'},{60,'60%'},{50,'50%'}}}
  elseif r.key=='fps_limit' then   -- 30..120 (wzm_android.js clamps; a 60 Hz screen stops at 60)
   disp[i]={key='fps_limit',label='FRAME RATE',opts={{30,'30'},{40,'40'},{60,'60'},{90,'90'},{120,'120'}}}
  end end
  -- FRAME GENERATION (wzm_android.js [framegen], 2026-12-10): the game renders half of FRAME RATE, a made frame between
  -- every two of its frames gives the rest (60 on a 60 Hz screen from 30; 120 on a 120 Hz screen from 60). Live.
  for i,r in ipairs(disp) do if r.key=='fps_limit' then table.insert(disp,i+1,{key='frame_gen',label='FRAME GENERATION',opts={{0,'OFF'},{1,'ON (GAME AT HALF)'}}}) break end end
  -- PERFORMANCE OVERLAY (wzm_android.js [perfov] + G.ovTick, 2026-12-11): FPS only, or the PC overlay's full lines + graph
  do local ovRows={{key='overlay_mode',label='PERFORMANCE OVERLAY',opts={{0,'OFF'},{1,'FPS ONLY'},{2,'FULL'}}},
    {key='overlay_pos',label='OVERLAY POSITION',opts={{0,'TOP LEFT'},{1,'TOP RIGHT'},{2,'BOTTOM LEFT'},{3,'BOTTOM RIGHT'}}},
    {key='overlay_size',label='OVERLAY SIZE',opts={{80,'SMALL'},{100,'NORMAL'},{130,'LARGE'}}},
    {key='overlay_opacity',label='OVERLAY BACKDROP',opts={{0,'NONE'},{35,'LIGHT'},{60,'NORMAL'},{85,'DARK'}}}}
   local at=#disp for i,r in ipairs(disp) do if r.key=='frame_gen' then at=i break end end
   for k,row in ipairs(ovRows) do table.insert(disp,at+k,row) end end
  disp[#disp+1]={key='pad_pointer',label='CONTROLLER IN GAME MENUS',opts={{0,'FOCUS FRAME'},{1,'GAME\'S OWN'}}}
  disp[#disp+1]={key='auto_update',label='CHECK FOR UPDATES',opts={{1,'AT START'},{0,'OFF'}}}
  disp[#disp+1]={key='android_launcher',label='LAUNCHER AT START',opts={{1,'ON'},{0,'OFF'}}}
  G.tabs=tabs
 end
 -- [fsr4] PC: ENGINE UPSCALER = FSR 4 in place of the engine's FSR 2 (which runs no upscaler in this build). Picked:
 -- the engine runs its FSR 1 path with SMAA T2X (render size from RENDER RESOLUTION, motion vectors) and the runtime puts
 -- AMD FSR 4 in place of the FSR 1 pass (FSR 3.1 on GPUs without FSR 4); [graphics] upscaler_ml = 1.
 if not G.android and G.tabs then
  for _,t in ipairs(G.tabs) do for _,r in ipairs(t.rows or {}) do if r.key=='engine_upscaler' then
   for i,o in ipairs(r.opts) do if o[1]==4 then r.opts[i]={'fsr4','FSR 4'} end end end end end
 end
 -- [pcfg] PC: FRAME GENERATION (AMD FSR frame generation with the game's motion vectors, runtime shims_vulkan.c [pcfg]):
 -- one generated frame between every two of the game's. Takes full effect after a restart (the window gets one more image).
 if not G.android and G.tabs then local done=false
  for _,t in ipairs(G.tabs) do local rows=t.rows or {} for i,r in ipairs(rows) do if not done and r.key=='vsync' then
   table.insert(rows,i+1,{key='frame_gen',label='FRAME GENERATION',note='AFTER RESTART',opts={{0,'OFF'},{1,'ON'}}}) done=true end end end
 end
 G.tab=G.tab or 1
 local function same(a,b)
  if type(a)=='number' or type(b)=='number' then return math.abs((tonumber(a) or -1)-(tonumber(b) or -2))<0.001 end
  return tostring(a)==tostring(b)
 end
 local function font() return FONTS.GetFont(FONTS.PrimaryBold.File) end
 local function rect(parent,x,y,w,h,color,alpha)
  local e=LUI.UIImage.new();e:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,x*_1080p,(x+w)*_1080p,y*_1080p,(y+h)*_1080p)
  e:SetRGBFromInt(color);e:SetAlpha(alpha or 1);parent:addElement(e);return e
 end
 local function text(parent,value,x,y,w,h,size,left)
  local e=LUI.UIText.new();e:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,x*_1080p,(x+w)*_1080p,y*_1080p,(y+h)*_1080p)
  e:SetFont(font());e:SetFontSize(size*_1080p)
  e:SetAlignment(left and LUI.Alignment.Left or LUI.Alignment.Center);e:setText(value);parent:addElement(e);return e
 end
 -- Controller navigation without a pointer (our own screens): every button / hit area registers its rectangle with
 -- the screen root it was added to; the native side sends d-pad / stick / A / B / LB / RB / Start / Y presses while
 -- pad_nav=1 (cfg.pad_nav_seq + cfg.pad_nav_ev, one letter per press), and a focus frame moves between the items.
 G.navItems=setmetatable({},{__mode='k'});G.navFocus={}
 function G.navAdd(root,id,x,y,w,h,action)
  local l=G.navItems[root]; if not l then l={};G.navItems[root]=l end
  for _,it in ipairs(l) do if it.id==id then it.x,it.y,it.w,it.h,it.action=x,y,w,h,action;return end end
  l[#l+1]={id=id,x=x,y=y,w=w,h=h,action=action}
 end

 -- ===== touch scrolling on our pages (2026-12-05) =====================================================================
 -- Every touch reaches LUI as LUI.UIRoot.ProcessTouchEvent(root, {name=touchbegin|touchmove|touchend, id, x, y}) (PC: the
 -- runtime's touch queue, i.e. touchscreen, mouse button and pad_touch; Android: the game's own touches). While one of our
 -- pages has the controller (G.navRoot, not a game menu), a touch that moves more than TS_THR (3 % of the screen height)
 -- is a drag: the buttons get a touchend far off screen (so no tap, no equip, no page change) and the rest of that touch
 -- scrolls the list it began on (G.tsAdd: a rectangle of the page in its 1920 x 1080 layout units, the size of one row /
 -- column, and a function that scrolls the list by n rows), following the finger row by row. Shorter touches are taps
 -- and reach the buttons as before. Game menus are left alone (their lists follow a drag themselves).
 G.tsAreas=setmetatable({},{__mode='k'})
 function G.tsAdd(root,x,y,w,h,step,horiz,fn)
  local l=G.tsAreas[root] if not l then l={};G.tsAreas[root]=l end
  l[#l+1]={x=x,y=y,w=w,h=h,step=step,horiz=horiz,fn=fn}
 end
 -- a list scroll: top moves by d (clamped to lo..hi), the focused index moves with it; returns the rows really moved
 function G.tsMove(top,idx,d,lo,hi,per,n)
  local nt=math.max(lo,math.min(hi,top+d)) local r=nt-top
  return nt,math.max(1,math.min(math.max(n,1),idx+r*(per or 1))),r
 end
 local TS_THR=32
 local function tsUnits(px,py)
  local ok,x1,y1,x2,y2=pcall(function() return LUI.primaryRoot:getRect() end)
  if not ok or not y2 or y2<=y1 then return nil end
  local sc=(y2-y1)/1080
  return (px-(x1+x2)/2)/sc,(py-(y1+y2)/2)/sc
 end
 function G.tsInstall()
  local RT=rawget(_G,'LUI') and LUI.UIRoot
  if type(RT)~='table' or rawget(RT,'_wzmTs') then return end   -- once per Lua state
  local orig=RT.ProcessTouchEvent if type(orig)~='function' then return end
  rawset(RT,'_wzmTs',true)
  local T
  RT.ProcessTouchEvent=function(root,ev,...)
   if type(ev)~='table' then return orig(root,ev,...) end
   local nm=ev.name
   if nm=='touchbegin' then
    T=nil
    local r,kind pcall(function() r,kind=G.navRoot() end)
    if r and kind and kind~='game' and kind~='aar' then
     local ux,uy=tsUnits(ev.x,ev.y)
     if ux then
      T={id=ev.id,x=ux,y=uy,applied=0}
      for _,a in ipairs(G.tsAreas[r] or {}) do if ux>=a.x and ux<=a.x+a.w and uy>=a.y and uy<=a.y+a.h then T.area=a end end
     end
    end
   elseif T and ev.id==T.id and (nm=='touchmove' or nm=='touchend') then
    local ux,uy=tsUnits(ev.x,ev.y)
    if ux and not T.drag and math.abs(ux-T.x)+math.abs(uy-T.y)>TS_THR then
     T.drag=true
     local c={} for k,v in pairs(ev) do c[k]=v end
     c.name='touchend';c.x=-100000;c.y=-100000
     pcall(orig,root,c,...)
    end
    if T.drag then
     local a=T.area
     if a and ux then
      local d=a.horiz and (T.x-ux) or (T.y-uy)
      local n=(d>=0) and math.floor(d/a.step+0.35) or -math.floor(-d/a.step+0.35)
      if n~=T.applied then local dd=n-T.applied T.applied=n local ok,err=pcall(a.fn,dd) if not ok then G.log[#G.log+1]='log:touch scroll error '..tostring(err) end end
     end
     if nm=='touchend' then T=nil end
     return true
    end
    if nm=='touchend' then T=nil end
   end
   return orig(root,ev,...)
  end
  G.log[#G.log+1]='log:touch scrolling on'
 end
 -- the screen that takes the controller now (topmost of ours), its kind and what B / LB / RB / Start / Y do there
 function G.navRoot()
  if G.overlay and G.overlayTop==G.topName then return G.overlay,'gfx' end
  if G.lanOverlay then return G.lanOverlay,'lan' end
  if G.playOverlay then return G.playOverlay,'play' end
  if G.pcRoot and G.topName=='MainMenuMobile' and G.pcFor and not G.navHubOff then return G.pcRoot,'hub' end
  return nil
 end
 local function navRing(root,it)
  local r=G.navRingFor==root and G.navRingEl
  if not r then
   r=LUI.UIElement.new();r:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
   for i=1,4 do local e=LUI.UIImage.new();e:SetRGBFromInt(15000660);r['s'..i]=e;r:addElement(e) end   -- the START MATCH yellow
   root:addElement(r);G.navRingFor=root;G.navRingEl=r
  end
  local t=4;local x,y,w,h=it.x-t,it.y-t,it.w+2*t,it.h+2*t
  local function put(e,a,b,c,d) e:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,a*_1080p,b*_1080p,c*_1080p,d*_1080p) end
  put(r.s1,x,x+w,y,y+t);put(r.s2,x,x+w,y+h-t,y+h);put(r.s3,x,x+t,y,y+h);put(r.s4,x+w-t,x+w,y,y+h)
 end
 function G.navCurrent(root,kind)
  local l=G.navItems[root] or {}
  if #l==0 then return nil,l end
  local want=G.navFocus[kind]
  for _,it in ipairs(l) do if it.id==want then return it,l end end
  local def=l[1]
  if kind=='hub' then for _,it in ipairs(l) do if it.id=='WZMPcStart' then def=it end end end
  if kind=='lan' or kind=='play' or kind=='gfx' then for _,it in ipairs(l) do if it.y>-380 then def=it break end end end
  if kind=='play' then   -- start on what is selected now
   local lab=rawget(_G,'ProjectWZMLocalCustomization')
   if type(lab)=='table' then for _,it in ipairs(l) do
    if it.id=='WZMPlayMap_'..tostring(lab.selectedMap) or it.id=='WZMPlayMode_'..tostring(lab.mpMode) or it.id=='WZMPlaySquad_'..tostring(lab.squadSize) or it.id=='WZMPlaySec_'..tostring(G.section and G.section() or 'wz') then def=it end
   end end
  end
  G.navFocus[kind]=def.id;return def,l
 end
 local function navMove(cur,l,dx,dy,wide)
  local cx,cy=cur.x+cur.w/2,cur.y+cur.h/2;local best,bs
  for _,it in ipairs(l) do if it~=cur then
   local ix,iy=it.x+it.w/2,it.y+it.h/2
   local along=(ix-cx)*dx+(iy-cy)*dy
   -- overlap on the cross axis counts as "in line"
   local ov,perp
   if dx~=0 then ov=math.min(it.y+it.h,cur.y+cur.h)-math.max(it.y,cur.y);perp=math.abs(iy-cy)
   else ov=math.min(it.x+it.w,cur.x+cur.w)-math.max(it.x,cur.x);perp=math.abs(ix-cx) end
   -- up / down: nearest by distance (any column); left / right: only items in the same row band or roughly level
   local inCone=wide or dy~=0 or ov>0
   if ov>0 then perp=perp*0.1 end
   if along>8 and inCone then local sc=along+perp*3 if not bs or sc<bs then best,bs=it,sc end end
  end end
  -- nothing straight that way: up / down may still reach a row that is off to the side (e.g. the top tabs)
  if not best and dy~=0 and not wide then return navMove(cur,l,dx,dy,true) end
  return best
 end
 function G.navBack(kind)
  if kind=='gfx' then pcall(G.finish) elseif kind=='lan' then pcall(G.lanBack) elseif kind=='play' then G.playClose()
  elseif kind=='hub' and G.sc and G.scCancel then G.scCancel('B pressed') end   -- (2026-12-05) CANCEL a running start
 end
 function G.navEvent(k)
  local root,kind=G.navRoot(); if not root then return end
  local cur,l=G.navCurrent(root,kind); G.navShown=true
  if k=='B' then G.navBack(kind) return end
  if k=='S' and kind=='hub' then for _,it in ipairs(l) do if it.id=='WZMPcStart' then pcall(it.action) end end return end
  -- [side] X (controller) / T (keyboard, a pad_nav letter from shims_window.c / wzm_android.js): switch SPECGRU <-> KORTAC
  if (k=='X' or k=='T') and kind=='hub' then if G.section and G.section()=='wz' then return end if G.sideToggle then pcall(G.sideToggle) end return end
  if (k=='X' or k=='T') and kind=='play' and G.playKind=='bots' then if G.sideToggle then pcall(G.sideToggle) end G.playOpen(G.playParent,'bots') return end
  if k=='T' then return end
  if k=='Y' and kind=='hub' then for _,it in ipairs(l) do if it.id=='WZMPcGraphics' then pcall(it.action) end end return end
  if (k=='L' or k=='R') and kind=='gfx' then local n=#(G.tabs or {}) if n>0 then G.tab=((G.tab or 1)-1+(k=='R' and 1 or -1))%n+1;G.navFocus.gfx='WZMGfxTab'..G.tab;G.close();G.open(G.parent) end return end
  if (k=='L' or k=='R') and kind=='play' then for _,it in ipairs(l) do if it.id==(k=='L' and 'WZMPlayTab1' or 'WZMPlayTab2') then pcall(it.action) end end return end
  if not cur then return end
  if k=='A' then pcall(cur.action) return end
  local d={U={0,-1},D={0,1},Lf={-1,0},Rt={1,0}}
  local m=d[k=='<' and 'Lf' or k=='>' and 'Rt' or k]
  if m then local nx=navMove(cur,l,m[1],m[2]) if nx then G.navFocus[kind]=nx.id end end
 end
 -- every tick: pad_nav on while one of our screens has the controller; new presses; the frame on the focused item
 function G.navTick(cfg)
  local root,kind=G.navRoot()
  local inMatch=false;pcall(function() inMatch=CONDITIONS.InGame() and true or false end)
  local want=(root and (not inMatch or kind=='il' or kind=='aar' or kind=='game')) and 1 or 0
  -- PC in a match: the runtime keeps the controller for the game unless it is told 2 (squad-out summary: SPECTATE / MAIN MENU)
  local pn=(want==1 and inMatch and kind=='aar' and not G.android) and 2 or want
  if pn~=G.navWant then G.navWant=pn;G.pending[#G.pending+1]='set:pad_nav='..pn end
  -- PC: on every page of ours the mouse wheel sends w / W (runtime/shims_window.c) instead of a short swipe that hit our
  -- buttons like a tap (fast wheel scrolling on OPERATORS equipped operators and could close the page); w / W move the
  -- page's list like up / down (G.navEvent below). The game's own menus keep the swipe, which scrolls their lists.
  if not G.android then
   local wn=(want==1 and kind and kind~='game' and kind~='aar') and 1 or 0
   if wn~=G.wheelNav then G.wheelNav=wn;G.pending[#G.pending+1]='set:wheel_nav='..wn end
  end
  local seq=type(cfg)=='table' and tonumber(cfg.pad_nav_seq)
  if seq then
   local ev=tostring(cfg.pad_nav_ev or '')
   if not G.navSeq or seq<G.navSeq then G.navSeq=seq end
   local first=seq-#ev+1
   for s=math.max(G.navSeq+1,first),seq do local c=ev:sub(s-first+1,s-first+1) if want==1 and c~='' then pcall(G.navEvent,c) end end
   G.navSeq=seq
  end
  root,kind=G.navRoot()
  if root and G.navShown then local it=G.navCurrent(root,kind) if it then pcall(navRing,root,it) end end
 end
 -- Controller navigation in the game's own menus (no screen of ours on top, not in a match): every tick the top
 -- menu's element tree is scanned for visible elements that take button_action (the game's buttons), their screen
 -- rectangles go into G.navItems like our own buttons, so the same focus frame / movement apply. A = the element's
 -- own button_action, B = the menu's back button (or leave the menu), moving onto an item of a scrolling grid
 -- scrolls the grid to it. [input] pad_pointer=1 keeps the old controller pointer in the game's menus instead.
 G.gn={tick=0}
 local function gnAlpha(e) local ok,a=pcall(function() return e:GetAlpha() end) return (not ok) or a==nil or a>0.01 end
 local function gnRow(grid,el)
  local ok,rows,cols=pcall(function() return grid:GetNumRows(),grid:GetNumColumns() end)
  if not ok then return end
  for r=0,(rows or 0)-1 do for c=0,(cols or 1)-1 do
   local ok2,x=pcall(function() return grid:GetElementAtPosition(c,r) end)
   if ok2 and x==el then return r,c end
  end end
 end
 function G.gnScan(menu)
  local ok,mx1,my1,mx2,my2=pcall(function() return menu:getRect() end)
  local rok,_,_,RW,RH=pcall(function() return LUI.primaryRoot:getRect() end)
  if not ok or not rok or not RH or RH<=0 or not mx1 or not mx2 then return {} end
  local k=RH/1080;local cx,cy=(mx1+mx2)/2,(my1+my2)/2
  local list={};local back
  local function walk(e,d,grid)
   if d>30 or #list>300 then return end
   if e._wzmHidden or e._wzmNoInput or e.id=='WZMNavRing' then return end
   local tn0=tostring(e._typeName or '')
   if tn0:find('Notification',1,true) or tn0:find('Toast',1,true) then return end   -- chat / social toasts (invisible until shown)
   if not gnAlpha(e) then return end
   if e._isGrid then grid=e end
   local h=e.m_eventHandlers
   local tn=tostring(e._typeName or '')
   local slider=type(h)=='table' and (h.button_left~=nil or tn:find('Slider',1,true)~=nil) and not tn:find('Scrollbar',1,true)
   local tap=type(h)=='table' and h.touchend~=nil and e._focusable==true and not e._isGrid and not tn:find('Scrollbar',1,true)
   if type(h)=='table' and e._focusable~=false and not e._isGrid and (h.button_action or slider or tap) then
    local ok2,x1,y1,x2,y2=pcall(function() return e:getRect() end)
    if ok2 and x2 and x2-x1>4 and y2-y1>4 then
     local on=x2>0 and y2>0 and x1<RW and y1<RH
     if on and grid then   -- inside a scrolling grid: fully inside the grid's visible area
      local gok,gx1,gy1,gx2,gy2=pcall(function() return grid:getRect() end)
      if gok and gy2 then on=x1>=gx1-2 and y1>=gy1-2 and x2<=gx2+2 and y2<=gy2+2 end
     end
     if on or grid then
      local el=e;local kind=h.button_action and 'button' or slider and 'slider' or 'tap'
      -- option rows: the press belongs to the switch / dropdown / toggle inside the row, not the row itself
      if kind=='button' then
       local function inner(x,dd) if dd>6 then return end local c=x:getFirstChild() while c do
         local ch=c.m_eventHandlers local tn2=tostring(c._typeName or '')
         if type(ch)=='table' and ch.button_action and c._focusable~=false and (tn2:find('Switch',1,true) or tn2:find('Dropdown',1,true) or tn2:find('Toggle',1,true) or tn2:find('Check',1,true) or tn2:find('Selector',1,true)) then return c end
         local r=inner(c,dd+1) if r then return r end c=c:getNextSibling() end end
       el=inner(e,0) or e
      end
      local px={x1/RW,y1/RH,x2/RW,y2/RH}
      list[#list+1]={id=tostring(e),el=e,grid=grid,on=on,kind=kind,px=px,x=(x1-cx)/k,y=(y1-cy)/k,w=(x2-x1)/k,h=(y2-y1)/k,
       action=function()
        if kind=='button' then el:processEvent({name='button_action',controller=0,target=el})
        else G.pending[#G.pending+1]=string.format('set:pad_touch=tap,%.4f,%.4f',(px[1]+px[3])/2,(px[2]+px[4])/2) end
       end}
      if on and (e.id=='BackButton' or e.id=='MobileBackButton') then back=e end
     end
    end
    return   -- a button's children are its own parts
   end
   local c=e:getFirstChild() while c do walk(c,d+1,grid) c=c:getNextSibling() end
  end
  walk(menu,0,nil)
  local rank={button=1,slider=2,tap=3};local uniq={}
  for _,it in ipairs(list) do
   local dup
   for j,u in ipairs(uniq) do if math.abs(u.x-it.x)<6 and math.abs(u.y-it.y)<6 and math.abs(u.w-it.w)<math.max(12,u.w*0.1) and math.abs(u.h-it.h)<math.max(12,u.h*0.1) then dup=j break end end
   if not dup then uniq[#uniq+1]=it elseif rank[it.kind]<rank[uniq[dup].kind] then uniq[dup]=it end
  end
  -- an item lying inside a bigger one (an expand arrow on an option row) is not a stop of its own
  list={}
  for _,it in ipairs(uniq) do
   local inside=false
   for _,u in ipairs(uniq) do if u~=it and u.w*u.h>it.w*it.h*2 and it.x>=u.x-2 and it.y>=u.y-2 and it.x+it.w<=u.x+u.w+2 and it.y+it.h<=u.y+u.h+2 then inside=true break end end
   if not inside then list[#list+1]=it end
  end
  table.sort(list,function(a,b) if math.abs(a.y-b.y)>8 then return a.y<b.y end return a.x<b.x end)
  -- an open dropdown is modal: only its option buttons
  local opts={}
  for _,it in ipairs(list) do if tostring(it.el._typeName or ''):find('DropdownList',1,true) then opts[#opts+1]=it end end
  G.gn.modal=#opts>0
  if #opts>0 then list=opts end
  G.gn.back=back
  return list
 end
 -- Android with a controller in use: the end-of-match summary (ScoreboardLayer/MobileBRAARSummary) is no FlowManager
 -- menu and shows while the game still reports a match (often with MainMenuMobile already loaded under it), so neither
 -- the game nor our navigation took the pad there and RETURN TO MENU could only be touched (Retroid, 2026-12-03).
 -- Its button_action does nothing (touch only, like the sliders), so A / Start tap the button's centre.
 -- G.gnTestPad=true stands in for a connected pad in tests (adb taps count as touch and switch the pad state off).
 function G.gnPad() return G.android and (G.gnTestPad==true or (type(G.cfg)=='table' and tonumber(G.cfg.pad_connected)==1)) end
 local function gnKid(e,id)
  if not e then return nil end
  local ok,c=pcall(function() return e:getFirstChild() end)
  while ok and c do if c.id==id then return c end c=c:getNextSibling() end
 end
 local function gnShown(e)
  while e do if not gnAlpha(e) then return false end local ok,p=pcall(function() return e:getParent() end) e=ok and p or nil end
  return true
 end
 function G.gnAar()
  if not G.gnPad() then return nil end
  local over=false
  pcall(function() over=DataSources.inGame.MP.match.matchOver:GetValue(0)==true end)
  if not over then return nil end   -- never while a match is played
  local s=gnKid(gnKid(LUI.primaryRoot,'ScoreboardLayer'),'MobileBRAARSummary')
  local b=gnKid(gnKid(gnKid(s,'MobileBRAARSummaryButtons'),'MobileMPMenuButton'),'PlayAgainButton')
  if not b or not gnShown(b) then return nil end
  local ok,x1,y1,x2,y2=pcall(function() return b:getRect() end)
  local rok,_,_,RW,RH=pcall(function() return LUI.primaryRoot:getRect() end)
  if not ok or not rok or not x2 or not RH or RH<=0 or x2-x1<4 then return nil end
  local k=RH/1080
  G.navItems[s]={{id='WZMAarReturn',x=(x1-RW/2)/k,y=(y1-RH/2)/k,w=(x2-x1)/k,h=(y2-y1)/k,action=function()
   G.pending[#G.pending+1]=string.format('set:pad_touch=tap,%.4f,%.4f',(x1+x2)/2/RW,(y1+y2)/2/RH)
   G.log[#G.log+1]='log:match summary: return to menu (controller)'
  end}}
  G.navFocus.aar='WZMAarReturn';G.navShown=true
  return s
 end
 -- (2026-12-16) Battle Royale, the own squad is out: the summary in SquadEliminatedLayer (SPECTATE / MAIN MENU) comes up
 -- while the match goes on for the others. It is a layer, no FlowManager menu: the mouse stayed captured (PC) and no
 -- controller reached it. Returns the summary and its shown buttons; tapped like the one above.
 function G.seSummary()
  local s=gnKid(gnKid(LUI.primaryRoot,'SquadEliminatedLayer'),'MobileBRAARSummary')
  local bs=gnKid(s,'MobileBRAARSummaryButtons')
  if not bs or not gnShown(bs) then G.seUp=nil return nil end
  local rok,_,_,RW,RH=pcall(function() return LUI.primaryRoot:getRect() end)
  if not rok or not RH or RH<=0 then return nil end
  local k,l=RH/1080,{}
  -- the widget also holds a CONTINUE and a RETURN TO MENU button that are never drawn here, and SPECTATE is no longer
  -- drawn once the match is over; their alpha reads 1 all the same, so the two real ones are named
  local over=false pcall(function() over=DataSources.inGame.MP.match.matchOver:GetValue(0)==true end)
  if not over then pcall(function() over=(tonumber(DataSources.inGame.MP.match.postGameState:GetValue(0)) or 0)>0 end) end   -- earlier than matchOver
  for _,d in ipairs(over and {{'QuitButton'}} or {{'SpectateButton'},{'QuitButton'}}) do
   local b=gnKid(bs,d[1])
   if b and gnShown(b) then
    local ok,x1,y1,x2,y2=pcall(function() return b:getRect() end)
    if ok and x2 and x2-x1>=4 and y2-y1>=4 then
     l[#l+1]={id='WZMSe'..d[1],x=(x1-RW/2)/k,y=(y1-RH/2)/k,w=(x2-x1)/k,h=(y2-y1)/k,action=function()
      G.pending[#G.pending+1]=string.format('set:pad_touch=tap,%.4f,%.4f',(x1+x2)/2/RW,(y1+y2)/2/RH)
      G.log[#G.log+1]='log:squad out: '..d[1]..' (controller)'
     end}
    end
   end
  end
  if #l==0 then return nil end
  if not G.seUp then G.seUp=true;G.navFocus.aar=nil;G.log[#G.log+1]='log:squad out: summary shown, '..#l..' button(s), first '..l[1].id end
  return s,l
 end
 -- (2026-12-10) no match summary (user: "remove the summary screen after a match on both platforms"): once the match is
 -- over (inGame.MP.match.matchOver) and the summary's RETURN TO MENU (ScoreboardLayer/MobileBRAARSummary/.../
 -- PlayAgainButton) is shown, it is pressed by itself after 2 s (the combat record has its final totals by then; the
 -- button takes touch only, so a tap at its centre: pad_touch, PC runtime touch queue / Android game touch). Retried
 -- every 3 s while it stays up, at most 4 times per match. Same on PC and Android, with or without a controller.
 -- G.aarSkipOff=true turns it off.
 function G.aarSkipTick()
  local st=G.aarSkip or {} G.aarSkip=st
  local over=false
  pcall(function() over=DataSources.inGame.MP.match.matchOver:GetValue(0)==true end)
  if not over or G.aarSkipOff then st.seen=nil;st.n=0;return end
  -- [lobbykeep] a guest in an online lobby waits on the summary for the host (G.lobbyGuestWaits): pressing RETURN TO MENU
  -- would take it out of the lobby
  if G.lobbyGuestWaits and G.lobbyGuestWaits() then if not st.guest then st.guest=true G.log[#G.log+1]='log:match summary: guest in a lobby, waiting for the host (not skipped)' end return end
  local b=gnKid(gnKid(gnKid(gnKid(gnKid(LUI.primaryRoot,'ScoreboardLayer'),'MobileBRAARSummary'),'MobileBRAARSummaryButtons'),'MobileMPMenuButton'),'PlayAgainButton')
  if not b or not gnShown(b) then st.seen=nil;return end
  local now=os.time()
  pcall(function() now=Engine.GetMilliseconds()/1000 end)
  if not st.seen then st.seen=now;st.next=now+2;G.log[#G.log+1]='log:match summary shown: returning to the menu in 2 s' return end
  if now<st.next or (st.n or 0)>=4 then return end
  local ok,x1,y1,x2,y2=pcall(function() return b:getRect() end)
  local rok,_,_,RW,RH=pcall(function() return LUI.primaryRoot:getRect() end)
  if not ok or not rok or not x2 or not RW or RW<=0 or not RH or RH<=0 or x2-x1<4 then return end
  st.n=(st.n or 0)+1;st.next=now+3
  G.pending[#G.pending+1]=string.format('set:pad_touch=tap,%.4f,%.4f',(x1+x2)/2/RW,(y1+y2)/2/RH)
  G.log[#G.log+1]='log:match summary skipped: return to menu (try '..st.n..')'
 end
 local navRootOurs=G.gnOursRoot or G.navRoot;G.gnOursRoot=navRootOurs
 function G.navRoot()
  local aar=G.gnAar() if aar then return aar,'aar' end
  if not G.android or G.gnPad() then
   local se,l=G.seSummary()
   if se then
    G.navItems[se]=l
    local have=false for _,it in ipairs(l) do if it.id==G.navFocus.aar then have=true end end
    if not have then G.navFocus.aar=l[1].id end
    if G.android then G.navShown=true end
    return se,'aar'
   end
  end
  local r,kind=navRootOurs()
  if r then return r,kind end
  if type(G.cfg)=='table' and tonumber(G.cfg.pad_pointer)==1 then return nil end
  local inMatch=false;pcall(function() inMatch=CONDITIONS.InGame() and true or false end)
  -- in a match only Android takes the pad into the game's menus (pause, leave popup, settings); the PC keeps its
  -- View-hold pointer there. The bare HUD (no menu) and the in-match loadouts (ours, 'il') stay as they were.
  if inMatch and not G.gnPad() then return nil end
  local top=topMenu and topMenu() or LUI.FlowManager.GetStackTop(LUI.FlowManager.GetFlowManager(LUI.primaryRoot))
  local menu=top and top.menu
  if not menu then return nil end
  if inMatch and (top.name=='MainMenuMobile' or top.name=='MobileIngameLoadoutSelection') then return nil end
  -- Android without a controller: nothing to navigate. The scan reads every element of the game's top menu; on a menu
  -- that is being torn down (in-match loadouts -> spawn) that read faulted natively and LuaJIT crashed a second later
  -- (S25, 2026-12-02). So: no scan without a pad, and a menu only once it has been on top for 3 ticks (~0.6 s).
  if G.android and not G.gnPad() then return nil end
  if G.gn.seenMenu~=menu then G.gn.seenMenu=menu;G.gn.seenAt=G.gn.tick end
  if G.gn.tick-(G.gn.seenAt or 0)<3 then return nil end
  if G.gn.menu~=menu or G.gn.force or G.gn.scanAt~=G.gn.tick then
   local fresh=G.gn.menu~=menu
   G.gn.menu=menu;G.gn.force=false;G.gn.scanAt=G.gn.tick
   local wasModal=G.gn.modal
   local l=G.gnScan(menu);G.navItems[menu]=l
   if G.gn.modal and not wasModal and #l>0 then G.gn.ddOwner=G.gn.lastItem;G.navFocus.game=l[1].id;G.gn.pressed=true end
   if wasModal and not G.gn.modal and G.gn.ddOwner then G.navFocus.game=G.gn.ddOwner.id;G.gn.ddOwner=nil end
   if fresh then G.gn.pressed=false;G.navShown=false end
   local have=false for _,it in ipairs(l) do if it.id==G.navFocus.game then have=true break end end
   if not G.gn.pressed or not have then   -- new menu / the focused item went away: the first big item on screen (not a corner icon)
    local big=0 for _,it in ipairs(l) do big=math.max(big,it.w*it.h) end
    G.navFocus.game=nil
    for _,it in ipairs(l) do if it.on and it.w*it.h>=big*0.25 and (#l==1 or it.el.id~='CloseButton') then G.navFocus.game=it.id break end end   -- a popup's X is no default
   end
  end
  return menu,'game'
 end
 local navEventOurs=G.gnOursEvent or G.navEvent;G.gnOursEvent=navEventOurs
 function G.navEvent(k)
  local root,kind=G.navRoot()
  if kind=='aar' then   -- the summary: A / Start = RETURN TO MENU, nothing else to move to (squad out: two buttons)
   if k~='S' and #(G.navItems[root] or {})>1 then return navEventOurs(k) end
   if k=='A' or k=='S' then local it=G.navCurrent(root,'aar') if it then pcall(it.action) end end
   return
  end
  if kind~='game' then return navEventOurs(k) end
  G.gn.pressed=true
  if k=='B' and G.gn.modal then   -- close the open dropdown through its row
   if G.gn.ddOwner then pcall(G.gn.ddOwner.action) end
   G.gn.force=true;return
  end
  if k=='B' then
   if G.gn.back then pcall(function() G.gn.back:processEvent({name='button_action',controller=0,target=G.gn.back}) end) end
   G.gn.backFor=root;G.gn.backAt=G.gn.tick;G.gn.force=true;return
  end
  -- LB / RB: the menu's tab row (elements whose type names a tab), one to the left / right of the last one used
  if k=='L' or k=='R' then
   local tabs={}
   for _,it in ipairs(G.navItems[root] or {}) do if tostring(it.el._typeName or ''):find('Tab',1,true) then tabs[#tabs+1]=it end end
   if #tabs>1 then
    table.sort(tabs,function(a,b) return a.x<b.x end)
    local i=(G.gn.tabFor==root and G.gn.tabIdx) or 1
    i=math.max(1,math.min(#tabs,i+(k=='R' and 1 or -1)))
    G.gn.tabFor=root;G.gn.tabIdx=i;pcall(tabs[i].action);G.gn.force=true
   end
   return
  end
  local cur0=G.navCurrent(root,'game')
  if cur0 and not G.gn.modal then G.gn.lastItem=cur0 end
  if (k=='<' or k=='>') and cur0 and cur0.kind=='slider' then G.gnSlide(cur0,k=='>' and 1 or -1) return end
  local before=G.navFocus.game
  navEventOurs(k)
  G.gn.force=true
  local cur=G.navCurrent(root,'game')
  if cur and cur.id~=before then G.gnShow(cur) end
 end
 -- a slider (touch only in the mobile UI): drag its handle by 5 % of the bar, or tap the bar if no handle is found
 function G.gnSlide(it,dir)
  local function find(e,pat,d) if not e or d>8 then return end if tostring(e._typeName or ''):find(pat,1,true) then return e end
   local c=e:getFirstChild() while c do local r=find(c,pat,d+1) if r then return r end c=c:getNextSibling() end end
  local bar=find(it.el,'SliderBar',0) or it.el
  local hd=find(bar,'SliderHandle',0)
  local ok,_,_,RW,RH=pcall(function() return LUI.primaryRoot:getRect() end)
  local bok,bx1,by1,bx2,by2=pcall(function() return bar:getRect() end)
  if not ok or not bok then return end
  local step=(bx2-bx1)*0.05*dir;local y=(by1+by2)/2
  local hx=(bx1+bx2)/2
  if hd then local hok,a,_,c=pcall(function() return hd:getRect() end) if hok then hx=(a+c)/2 end end
  local tx=math.max(bx1+1,math.min(bx2-1,hx+step))
  G.pending[#G.pending+1]=string.format('set:pad_touch=drag,%.4f,%.4f,%.4f,%.4f',hx/RW,y/RH,tx/RW,y/RH)
 end
 -- bring the focused item on screen (its grid scrolls to its row / column) and give it the game's own focus look
 function G.gnShow(it)
  local old=G.gn.focusEl
  if old and old~=it.el then pcall(function() old:processEvent({name='lose_focus',controller=0}) end) end
  G.gn.focusEl=it.el
  pcall(function() it.el:processEvent({name='gain_focus',controller=0}) end)
  if it.grid and not it.on then
   local r,c=gnRow(it.grid,it.el)
   if r then pcall(function() if (it.grid:GetNumColumns() or 1)>1 and it.grid:GetNumRows()==1 then it.grid:SetTargetColumn(c,true,true) else it.grid:SetTargetRow(r,true,true) end end) end
  end
 end
 local navTickOurs=G.gnOursTick or G.navTick;G.gnOursTick=navTickOurs
 function G.navTick(cfg)
  G.gn.tick=G.gn.tick+1
  -- B on a game menu whose back button did nothing (or has none): leave it like the Android Back key would
  if G.gn.backFor and G.gn.tick-G.gn.backAt>=3 then
   local m=G.gn.backFor;G.gn.backFor=nil
   local top=LUI.FlowManager.GetStackTop(LUI.FlowManager.GetFlowManager(LUI.primaryRoot))
   if top and top.menu==m and top.name~='MainMenuMobile' then pcall(function() LUI.FlowManager.RequestLeaveMenu(m) end) end
  end
  return navTickOurs(cfg)
 end
 local function button(parent,id,value,x,y,w,h,selected,action,size)
  local e=LUI.UIButton.new();e.id=id;e:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,x*_1080p,(x+w)*_1080p,y*_1080p,(y+h)*_1080p)
  -- the PC pages' black / yellow style: chosen = yellow with dark text, else dark grey with white text
  local fill=LUI.UIImage.new();fill:SetAnchorsAndPosition(0,0,0,0,0,0,0,0);fill:SetRGBFromInt(selected and 15000660 or 1579290);e:addElement(fill)
  local t=LUI.UIText.new();t:SetAnchorsAndPosition(0,0,0.5,0.5,0,0,-(size/2)*_1080p,(size/2)*_1080p)
  t:SetFont(font());t:SetFontSize(size*_1080p);t:SetAlignment(LUI.Alignment.Center);t:setText(value);if selected then t:SetRGBFromInt(723466) end;e:addElement(t)
  e:registerEventHandler('button_action',function()action();return true end)
  e:registerEventHandler('button_action_disable',function()action();return true end)
  parent:addElement(e);G.navAdd(parent,id,x,y,w,h,action);return e
 end
 -- BACK on every page of ours (touch / mouse): does what B does on that page
 function G.uiBack() local s=G.navShown pcall(G.navEvent,'B') G.navShown=s end
 local function backButton(o,x,y,w,h)
  button(o,'WZMBack','BACK',x or -930,y or 470,w or 240,h or 60,false,G.uiBack,28)
 end
 local function topMenu()
  local flow=LUI.FlowManager.GetFlowManager(LUI.primaryRoot)
  local top=flow and LUI.FlowManager.GetStackTop(flow)
  return top
 end
 function G.close()
  local o=G.overlay;G.overlay=nil
  if o then pcall(function()o:RemoveFromParent()end)end
 end
 -- The game's Graphics page is skipped: opening it shows ADVANCED GRAPHICS straight away (its GAME tab has the game's own
 -- options), and leaving ADVANCED GRAPHICS also leaves the game's page underneath ([game] skip_game_graphics, default 1).
 local function leaveMenu(menu)
  local fm=LUI.FlowManager
  if fm and fm.RequestLeaveMenu and pcall(fm.RequestLeaveMenu,menu) then return true end
  return pcall(function() menu:processEvent({name='button_secondary',controller=0}) end)
 end
 function G.cmd(key,value) G.pending[#G.pending+1]='set:'..key..'='..tostring(value) end
 -- The game's field of view (option FOVMobile = profile value TargetHorizontalFoV, 60..120, game default 80). Its
 -- setter is a UI wrapper; the real one (first upvalue) takes (option, controller, value).
 function G.fovGet()
  local O=OPTIONS_DATA_GENERATED and OPTIONS_DATA_GENERATED.options.FOVMobile; if not O then return nil end
  return OPTIONS.GetOptionDvarOrProfileDataGetter(O)(0)
 end
 function G.fovSet(v)
  local O=OPTIONS_DATA_GENERATED and OPTIONS_DATA_GENERATED.options.FOVMobile; if not O then return false end
  local _,raw=debug.getupvalue(OPTIONS.GetOptionDvarOrProfileDataSetter(O),1)
  raw(O,0,v); return true
 end
 -- Mouse aim (runtime/shims_window.c, [input] mouse_aim=direct) steers the right stick; while it does, the game's
 -- controller look sensitivity is raised (value v; the game caps it at 4) so fast mouse turns are not capped, and put back after.
 function G.lookSens(v)
  local ids={'LookHorzSens','LookVertSens'}
  local function opt(id) return OPTIONS_DATA_GENERATED and OPTIONS_DATA_GENERATED.options[id] end
  if v and v>0 then
   if not G.lookSaved then G.lookSaved={} for _,id in ipairs(ids) do local O=opt(id) if O then G.lookSaved[id]=OPTIONS.GetOptionDvarOrProfileDataGetter(O)(0) end end end
   for _,id in ipairs(ids) do local O=opt(id) if O then local _,raw=debug.getupvalue(OPTIONS.GetOptionDvarOrProfileDataSetter(O),1) raw(O,0,v) end end
  elseif G.lookSaved then
   for id,old in pairs(G.lookSaved) do local O=opt(id) if O then local _,raw=debug.getupvalue(OPTIONS.GetOptionDvarOrProfileDataSetter(O),1) raw(O,0,old) end end
   G.lookSaved=nil
  end
 end
 function G.finish()
  local auto=G.auto;local parent=G.parent
  G.auto=false;G.close()
  if auto and parent then
   local ok=leaveMenu(parent)
   G.log[#G.log+1]='log:advanced graphics closed: game graphics page '..(ok and 'left' or 'could not be left')
  end
 end
 function G.set(key,value)
  if key=='engine_upscaler' and not G.android then   -- [fsr4]
   local ml=(value=='fsr4') and 1 or 0
   G.cfg.upscaler_ml=ml;G.pending[#G.pending+1]='set:upscaler_ml='..ml
   if ml==1 then
    for _,kv in ipairs({{'engine_upscaler',3},{'aa_mode',2}}) do
     G.cfg[kv[1]]=kv[2];G.pending[#G.pending+1]='set:'..kv[1]..'='..kv[2]
     for _,g in ipairs(G.GAME or {}) do if g.key==kv[1] and g.dvar and G.dset then pcall(G.dset,g.dvar,kv[2]); g.last=G.dget(g.dvar) end end
    end
    G.cfg.engine_upscaler='fsr4';G.close();G.open(G.parent);return
   end
  end
  G.cfg[key]=value
  G.pending[#G.pending+1]='set:'..key..'='..tostring(value)
  if key=='game_fov' and tonumber(value) and tonumber(value)>=60 then pcall(G.fovSet,tonumber(value)) end
  -- the game's own options: change the engine value now as well
  for _,g in ipairs(G.GAME or {}) do
   if g.key==key and g.dvar and G.dset and tonumber(value) and tonumber(value)>=0 then
    if key=='game_visual_quality' and G.vqMin then pcall(G.dset,G.vqMin,0) end
    pcall(G.dset,g.dvar,tonumber(value)); g.last=G.dget(g.dvar)
   end
  end
  G.close();G.open(G.parent)
 end
 do
 -- [gfxui] (2026-12-13) PC SETTINGS / SETTINGS in the launcher's style: a top bar with the tabs, one scrolling column of
 -- rows grouped under yellow section headings, each row a label with a short grey description and on the right a value
 -- field "<  VALUE  >" (left / right or a click steps through the choices) or an ON / OFF switch. Controller: up / down
 -- go row by row (the list scrolls), left / right change the value, LB / RB the tab, A the next value; the mouse wheel and
 -- a touch drag scroll the list. Data: G.tabs rows (key / label / opts / note / kb), headings from G.HEADS.
 local YEL,BLACK,PANEL,ROW,FIELD,GREY,WHITE,DARKT,SW_OFF,BTN=15000660,723466,1579290,2302758,657931,10526880,15461355,1710618,4144959,2894892
 local function font() return FONTS.GetFont(FONTS.PrimaryBold.File) end
 local function rect(p,x,y,w,h,c,a) local e=LUI.UIImage.new();e:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,x*_1080p,(x+w)*_1080p,y*_1080p,(y+h)*_1080p);e:SetRGBFromInt(c);e:SetAlpha(a or 1);p:addElement(e);return e end
 local function text(p,v,x,y,w,h,size,align,col)
  local e=LUI.UIText.new();e:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,x*_1080p,(x+w)*_1080p,y*_1080p,(y+h)*_1080p)
  e:SetFont(font());e:SetFontSize(size*_1080p)
  e:SetAlignment(align=='c' and LUI.Alignment.Center or align=='r' and LUI.Alignment.Right or LUI.Alignment.Left)
  e:setText(v);if col then e:SetRGBFromInt(col) end;p:addElement(e);return e
 end
 -- a touch / click area (a nav item of its own only with nav=true)
 local function area(p,id,x,y,w,h,action,nav)
  local e=LUI.UIButton.new();e.id=id;e:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,x*_1080p,(x+w)*_1080p,y*_1080p,(y+h)*_1080p)
  local f=LUI.UIImage.new();f:SetAnchorsAndPosition(0,0,0,0,0,0,0,0);f:SetRGBFromInt(0);f:SetAlpha(0.01);e:addElement(f)
  e:registerEventHandler('button_action',function()action();return true end)
  e:registerEventHandler('button_action_disable',function()action();return true end)
  p:addElement(e);if nav then G.navAdd(p,id,x,y,w,h,action) end;return e
 end
 local function same(a,b)
  if type(a)=='number' or type(b)=='number' then return math.abs((tonumber(a) or -1)-(tonumber(b) or -2))<0.001 end
  return tostring(a)==tostring(b)
 end
 -- short descriptions (the launcher's wording where it has the same setting)
 G.DESC={
  render_scale='The game renders at this share of the window, then scales up',
  upscaler='How the picture is scaled to the window',
  fsr_sharpness='Sharpening of the FSR 1 window scaling',
  fps_limit='Frames per second at most',
  vsync='Waits for the screen: no tearing, a little more input delay',
  frame_gen='A made frame between every two of the game\'s: smoother motion',
  frame_pacing='Who spaces the frames out while a limit is set',
  overlay='FPS, frame time, GPU and CPU over the game (Shift+F12)',
  menu_style='PC: our menus for mouse and controller. MOBILE: the game\'s own',
  menu_bg='Behind the main menu: the 3D scene or a picture',
  hud_style='The HUD in matches',
  game_fov='60-120; the game\'s default is 80',
  engine_upscaler='The game\'s own upscaler / sharpener',
  upscale_quality='Render size the engine upscaler starts from',
  aa_mode='Smoothing of edges',
  smaa_quality='Quality of the SMAA edge search',
  colorblind='Colour filter for colour-blind players',
  game_visual_quality='The game\'s own preset for the detail settings below',
  texture_quality='Resolution of the textures the game loads',
  texture_dl='High-detail textures and models from the game\'s servers',
  map_detail_dl='High-detail map data, downloaded in the background',
  shader_quality='Shader detail level of the game',
  lighting='Level of detail and lighting distance',
  shadow_cascades='How many shadow ranges are drawn',
  texture_filter='Sharpness of textures seen at an angle',
  anisotropy='Forces anisotropic filtering in the driver',
  game_shadow_quality='Shadow map resolution',
  ao_mode='Contact shadows in corners and under objects',
  ao_quality='Quality of the ambient occlusion',
  reflections='Reflections on water',
  keyboard_mouse='Off: only controllers in matches',
  mouse_aim='1:1 turns the view like a PC shooter; stick emulation is the old way',
  mouse_sensitivity='1:1: 1.0 = 0.1 degrees per mouse count',
  mouse_sensitivity_y='Relative to the horizontal one',
  mouse_smoothing='Stick emulation only',
  invert_y='Mouse up looks down',
  aim_toggle='Hold the aim key, or press once to aim and again to stop',
  kbm_prompts='The HUD shows your keys while you play on keyboard + mouse',
  switch_layout='Nintendo Switch Pro controller button names',
  pad_pointer='The game\'s own menus: a focus frame or the game\'s pointer',
  overlay_mode='FPS only, or the full lines with a frame-time graph',
  overlay_pos='Corner of the screen',overlay_size='Size of the overlay text',overlay_opacity='Darkness of the box behind it',
  auto_update='Looks for a new Recomp Mod build when the game starts',
  android_launcher='The start page with patch notes, content and PLAY',
  menu_style_set='PC: our menus for touch and controller. MOBILE: the game\'s own',
 }
 -- section headings: tab -> {first row of the section (key, or kb:<action>), heading[, note]}
 G.HEADS={
  DISPLAY={{'render_scale','RESOLUTION'},{'fps_limit','FRAME RATE'},{'game_fov','VIEW'},{'menu_style','MENUS AND HUD'},{'menu_style_set','MENUS AND HUD'},{'pad_pointer','CONTROLLER'},{'auto_update','RECOMP MOD'}},
  GRAPHICS={{'engine_upscaler','UPSCALING'},{'aa_mode','IMAGE'},{'game_visual_quality','DETAIL'},{'shadow_cascades','SHADOWS AND LIGHT'}},
  CONTROLS={{'keyboard_mouse','KEYBOARD AND MOUSE'},{'switch_layout','CONTROLLER'},{'kb:move_forward','KEYS','SET REPLACES, ADD ADDS ONE (UP TO 4), RESET RESTORES THE DEFAULT, ESC CANCELS'}},
  ADVANCED={{'vt_decode','PC PORT FIXES','ON IS RECOMMENDED; TURN ONE OFF ONLY TO TEST'},{'shadow_compare_fix','EXPERIMENTAL','EARLIER TEST SWITCHES; OFF / DEFAULT IS RECOMMENDED'}},
 }
 -- the old seven tabs -> four (DISPLAY, GRAPHICS, CONTROLS, ADVANCED); rows keep their order
 function G.gfxRegroup()
  if G.gfxGrouped then return end
  local by={} for _,t in ipairs(G.tabs) do by[t.name]=t end
  if not (by.IMAGE or by.MOUSE or by.FIXES) then G.gfxGrouped=true return end
  local function rows(...) local out={} for _,n in ipairs({...}) do for _,r in ipairs((by[n] or {}).rows or {}) do out[#out+1]=r end end return out end
  local disp=rows('DISPLAY')
  local function take(l,k) for i,r in ipairs(l) do if r.key==k then table.remove(l,i) return r end end end
  local ups,shp=take(disp,'upscaler'),take(disp,'fsr_sharpness')   -- the window scaling rows go under RESOLUTION
  for i,r in ipairs(disp) do if r.key=='render_scale' then if shp then table.insert(disp,i+1,shp) end if ups then table.insert(disp,i+1,ups) end break end end
  do local fov=take(disp,'game_fov')   -- FIELD OF VIEW under its own heading, before the menus
   if fov then local at=#disp+1 for i,r in ipairs(disp) do if r.key=='menu_style' or r.key=='menu_style_set' then at=i break end end table.insert(disp,at,fov) end end
  local nt={}
  if by.DISPLAY then nt[#nt+1]={name='DISPLAY',rows=disp} end
  if by.IMAGE or by.DETAIL then nt[#nt+1]={name='GRAPHICS',rows=rows('IMAGE','DETAIL')} end
  if by.MOUSE or by.KEYS then nt[#nt+1]={name='CONTROLS',rows=rows('MOUSE','KEYS'),hasKb=by.KEYS~=nil} end
  if by.FIXES or by.EXPERIMENTAL then nt[#nt+1]={name='ADVANCED',rows=rows('FIXES','EXPERIMENTAL')} end
  G.tabs=nt;G.tab=math.max(1,math.min(G.tab or 1,#nt));G.gfxGrouped=true
 end
 -- the flat list of one tab: headings and rows
 local function lines(tab)
  local H={} for _,h in ipairs(G.HEADS[tab.name] or {}) do H[h[1]]=h end
  local out={} local seen={}
  for _,r in ipairs(tab.rows or {}) do
   local h=H[r.key or ('kb:'..tostring(r.kb))]
   if h and not seen[h[2]] then seen[h[2]]=true;out[#out+1]={head=h[2],note=h[3]} end
   out[#out+1]=r
  end
  return out
 end
 local function isSwitch(r) local o=r.opts return o and #o==2 and ((o[1][2]=='ON' and o[2][2]=='OFF') or (o[1][2]=='OFF' and o[2][2]=='ON')) end
 local function optIndex(r) for i,o in ipairs(r.opts or {}) do if same(G.cfg[r.key],o[1]) then return i end end return nil end
 function G.gfxStep(r,d)
  local n=#(r.opts or {}) if n==0 then return end
  local i=optIndex(r) or (d>0 and 0 or n+1)
  i=((i-1+d)%n)+1
  G.set(r.key,r.opts[i][1])
 end
 -- layout (1920 x 1080 units, origin in the middle)
 local CX0,CW=-680,1360          -- the column
 local VY0,VY1=-300,438          -- the list viewport
 local RH,HH=88,70               -- row / heading heights (with the gap)
 function G.open(parent)
  if G.overlay or not parent then return end
  G.gfxRegroup()
  if not G.android and type(G.cfg)=='table' and tonumber(G.cfg.upscaler_ml)==1 then G.cfg.engine_upscaler='fsr4' end   -- [fsr4] shown as FSR 4
  G.parent=parent
  local o=LUI.UIButton.new();o.id='WZMAdvancedGraphics';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
  rect(o,-1600,-900,3200,1800,0,0.94)   -- whole screen; a stretched image only covered the parent's safe area (Retroid)
  -- top bar: title, tabs (selected white with a yellow underline), build at the right
  rect(o,-1600,-540,3200,86,BLACK,0.98)
  text(o,G.android and 'SETTINGS' or 'PC SETTINGS',-930,-515,420,36,30,'l',YEL)
  local tw=0 for _,t in ipairs(G.tabs) do tw=tw+34+#t.name*16 end tw=tw+18*(#G.tabs-1)
  local tx=-math.floor(tw/2)   -- tabs centred, as on the main menu's top bar
  for ti,t in ipairs(G.tabs) do
   local idx=ti local w=34+#t.name*16 local sel=ti==G.tab
   text(o,t.name,tx,-514,w,34,28,'c',sel and WHITE or GREY)
   if sel then rect(o,tx+10,-462,w-20,5,YEL,1) end
   area(o,'WZMGfxTab'..ti,tx,-536,w,80,function() G.tab=idx;G.gfxTop=1;G.navFocus.gfx='WZMGfxTab'..idx;G.close();G.open(G.parent) end,true)
   tx=tx+w+18
  end
  text(o,(G.android and G.cfg and G.cfg.build) and ('RECOMP MOD | BUILD '..tostring(G.cfg.build)) or 'RECOMP MOD',510,-512,420,30,24,'r',GREY)
  rect(o,-1600,-456,3200,4,YEL,1)
  rect(o,-900,-452,1800,992,PANEL,0.92)
  local tab=G.tabs[G.tab] or G.tabs[1]
  text(o,tab.name,CX0,-418,900,64,58,'l',WHITE)
  text(o,G.android and ('RECOMP MOD BUILD '..tostring(G.cfg and G.cfg.build or '?')..'. B / BACK CLOSES THIS PAGE.') or 'SAVED TO WZM_SETTINGS.INI. F10 OPENS THIS MENU ANYWHERE, ESC / B CLOSES IT.',CX0,-348,CW,28,21,'l',GREY)
  -- the rows: from line G.gfxTop as many as fit
  local L=lines(tab);local n=#L
  local function hgt(l) return l.head and HH or RH end
  local VH=VY1-VY0
  local maxTop=n do local h=0 for i=n,1,-1 do h=h+hgt(L[i]) if h>VH then break end maxTop=i end end
  G.gfxTop=math.max(1,math.min(G.gfxTop or 1,maxTop))
  G.gfxLines,G.gfxMaxTop=L,maxTop
  -- keep the row the controller moved to in view (with its heading when it is the first of a section)
  local want=G.gfxWant;G.gfxWant=nil
  if want then
   if L[want-1] and L[want-1].head then want=want-1 end
   if want<G.gfxTop then G.gfxTop=want
   else local h=0 for i=G.gfxTop,G.gfxWantEnd or want do h=h+hgt(L[i] or {}) end
    local e=G.gfxWantEnd or want
    while h>VH and G.gfxTop<e do h=h-hgt(L[G.gfxTop]);G.gfxTop=G.gfxTop+1 end end
   G.gfxTop=math.max(1,math.min(G.gfxTop,maxTop))
  end
  G.gfxWantEnd=nil
  local y=VY0
  for i=G.gfxTop,n do
   local l=L[i] local h=hgt(l)
   if y+h>VY1+4 then break end
   if l.head and (not L[i+1] or y+h+hgt(L[i+1])>VY1+4) then break end   -- no heading without a row under it
   if l.head then
    text(o,l.head,CX0,y+24,700,38,32,'l',YEL)
    if l.note then local hx=CX0+#l.head*20+40 text(o,l.note,hx,y+34,CX0+CW-hx,24,18,'l',GREY) end
   else
    local r=l local rh=RH-8 local id='WZMGfxRow_'..tostring(r.key or r.kb)
    local f=tostring(G.navFocus.gfx or '')
    local foc=f==id or (r.kb~=nil and f:sub(-#r.kb-1)=='_'..r.kb and f:find('^WZMKb')~=nil)
    rect(o,CX0,y,CW,rh,ROW,0.96)
    if foc and G.navShown then rect(o,CX0,y,6,rh,YEL,1) end
    local desc=G.DESC[r.key] if r.note then desc=(desc and (desc..' - ') or '')..string.lower(r.note) end
    if desc then desc=string.upper(string.sub(desc,1,1))..string.sub(desc,2) end
    if desc and not r.kb then
     text(o,r.label,CX0+30,y+14,760,32,28,'l',WHITE)
     text(o,desc,CX0+30,y+50,800,24,20,'l',GREY)
    else text(o,r.label,CX0+30,y+math.floor((rh-28)/2),480,32,28,'l',WHITE) end
    local fx=CX0+CW-26-440
    if r.kb then
     local cap=G.cfg.kb_capture==r.kb local add=tonumber(G.cfg.kb_capture_add)==1
     local cur=cap and (add and 'PRESS A KEY / BUTTON TO ADD' or 'PRESS A KEY / BUTTON') or tostring(G.cfg['kb_'..r.kb] or '-')
     if cur=='none' or cur=='' then cur='-' end
     rect(o,CX0+500,y+12,430,rh-24,cap and YEL or FIELD,cap and 0.35 or 1)
     text(o,string.upper(cur),CX0+520,y+math.floor((rh-24)/2),410,28,24,'l',WHITE)
     local a=r.kb local bx=CX0+CW-26-396
     for _,b in ipairs({{'SET',function()G.cmd('kb_capture',a)end,cap and not add},{'ADD',function()G.cmd('kb_add',a)end,cap and add},{'RESET',function()G.cmd('kb_reset',a)end,false}}) do
      local bid='WZMKb'..b[1]:sub(1,1)..b[1]:sub(2):lower()..'_'..a
      rect(o,bx,y+12,124,rh-24,b[3] and YEL or BTN,1)
      text(o,b[1],bx,y+math.floor((rh-22)/2),124,26,22,'c',b[3] and DARKT or WHITE)
      area(o,bid,bx,y+12,124,rh-24,b[2],true)
      bx=bx+136
     end
    elseif isSwitch(r) then
     local on=same(G.cfg[r.key],1)
     local onv,offv for _,op in ipairs(r.opts) do if op[2]=='ON' then onv=op[1] else offv=op[1] end end
     local sx=CX0+CW-26-96 local my=y+math.floor(rh/2)
     text(o,on and 'ON' or 'OFF',sx-100,my-14,84,28,24,'r',on and YEL or GREY)
     rect(o,sx,my-20,96,40,on and YEL or SW_OFF,1)
     rect(o,on and (sx+58) or (sx+6),my-14,32,28,on and DARKT or GREY,1)
     local act=function() G.set(r.key,on and offv or onv) end
     area(o,id..'_A',CX0,y,CW,rh,act)
     G.navAdd(o,id,CX0,y,CW,rh,act)
    else
     local i=optIndex(r) local v=i and r.opts[i][2] or string.upper(tostring(G.cfg[r.key] or '-'))
     local my=y+math.floor(rh/2)
     rect(o,fx,y+12,440,rh-24,FIELD,1)
     text(o,'<',fx+4,my-15,46,30,26,'c',GREY)
     text(o,'>',fx+390,my-15,46,30,26,'c',GREY)
     text(o,v,fx+50,my-13,340,28,24,'c',WHITE)
     local nx=function() G.gfxStep(r,1) end
     area(o,id..'_A',CX0,y,fx-CX0,rh,nx)
     area(o,id..'_P',fx,y,80,rh,function() G.gfxStep(r,-1) end)
     area(o,id..'_V',fx+80,y,280,rh,nx)
     area(o,id..'_N',fx+360,y,80,rh,nx)
     G.navAdd(o,id,CX0,y,CW,rh,nx)
    end
   end
   y=y+h
  end
  -- scroll bar (only when the list is longer than the view)
  if maxTop>1 then
   local tot=0 for i=1,n do tot=tot+hgt(L[i]) end
   local th=math.max(60,math.floor(VH*VH/tot))
   local ty=VY0+math.floor((VH-th)*(G.gfxTop-1)/math.max(1,maxTop-1))
   rect(o,CX0+CW+26,VY0,4,VH,4210752,1);rect(o,CX0+CW+24,ty,8,th,YEL,1)
  end
  G.tsAdd(o,CX0,VY0,CW,VH,RH,false,function(d) G.gfxScroll(d) end)
  rect(o,-220,460,440,60,YEL,1);text(o,'DONE',-220,474,440,32,28,'c',DARKT)
  area(o,'WZMGfxDone',-220,460,440,60,function()G.finish()end,true)
  o:registerEventHandler('button_secondary',function()G.finish();return true end)
  G.overlay=o;G.overlayTop=G.topName;parent:addElement(o)
 end
 function G.gfxScroll(d)
  local t=math.max(1,math.min(G.gfxMaxTop or 1,(G.gfxTop or 1)+d))
  if t~=G.gfxTop then G.gfxTop=t;if G.overlay then G.close();G.open(G.parent) end end
 end
 -- [gfxui] MATCH RULES in the settings page's layout (2026-12-13, user: "the game rules page is cluttered"): one column
 -- of rows under section headings, each with a short description and a value field "<  VALUE  >" (GAME = the mode's
 -- own value); the list scrolls like the settings page. Called by G.playOpen (kind 'rules') with
 -- a = {cur=function(r) -> value or nil, set=function(r,v), ro=true for a lobby guest, deny=function(), reopen=function(),
 --      mode='TEAM DEATHMATCH', note='...'}
 G.RULEHEADS={rule_time='LIMITS',rule_health='PLAYERS',rule_killstreaks='LOADOUT AND HUD'}
 G.RULEDESC={
  rule_time='How long a match lasts',
  rule_score='Points that end the match',
  rule_wins='Rounds a side has to win (modes with rounds)',
  rule_lives='Lives per player (modes with lives)',
  rule_health='Health of every player; the game\'s own value is 100',
  rule_respawn='Seconds before you are back after a death',
  rule_ff='What shooting a team mate does',
  rule_hardcore='Less health, almost no HUD, friendly fire on',
  rule_headshots='Only shots to the head do damage',
  rule_killstreaks='Killstreaks you earn can be called in',
  rule_perks='The perks of the loadouts work',
  rule_killcam='The replay of your death',
  rule_radar='The minimap always shows every enemy',
 }
 -- [gfxui] a page body in the settings page's layout (2026-12-13; MATCH RULES and BOT SETTINGS): one column of rows under
 -- section headings, each with a short description and a value field "<  VALUE  >", scrolling like the settings page.
 -- a = {title, note, lines = { {head='...'} | {id, label, desc, opts={{value,label},...}, cur=value, set=function(v),
 --      dim=true (show the first option grey: GAME), free=true (allowed for a lobby guest)} },
 --      foot = { {id, label, action, yellow} } (centred at the bottom), ro, deny, reopen}
 local function hgtL(l) return l.head and HH or RH end
 function G.listPage(o,a)
  local L=a.lines local n=#L local VH=VY1-VY0
  if G.listKind~=a.kind then G.listKind=a.kind;G.listTop=1;G.listFocus=nil end
  if G.listFocus then G.navFocus.play=G.listFocus end   -- G.playOpen (every redraw) clears the focus
  G.listFor=o
  rect(o,-900,-452,1800,992,PANEL,0.92)
  text(o,a.title or '',CX0,-418,1100,64,58,'l',WHITE)
  text(o,a.note or '',CX0,-348,CW,28,21,'l',GREY)
  local maxTop=n do local h=0 for i=n,1,-1 do h=h+hgtL(L[i]) if h>VH then break end maxTop=i end end
  G.listTop=math.max(1,math.min(G.listTop or 1,maxTop))
  local want=G.listWant;G.listWant=nil
  if want and L[want] then
   if L[want-1] and L[want-1].head then want=want-1 end
   if want<G.listTop then G.listTop=want
   else local h=0 for i=G.listTop,want do h=h+hgtL(L[i]) end while h>VH and G.listTop<want do h=h-hgtL(L[G.listTop]);G.listTop=G.listTop+1 end end
   G.listTop=math.max(1,math.min(G.listTop,maxTop))
  end
  G.listCtx={L=L,maxTop=maxTop,a=a}
  local y=VY0
  for i=G.listTop,n do
   local l=L[i] local h=hgtL(l)
   if y+h>VY1+4 then break end
   if l.head and (not L[i+1] or y+h+hgtL(L[i+1])>VY1+4) then break end
   if l.head then text(o,l.head,CX0,y+24,900,38,32,'l',YEL)
   else
    local r=l local rh=RH-8 local id='WZMList_'..r.id
    rect(o,CX0,y,CW,rh,ROW,0.96)
    if G.navFocus.play==id and G.navShown then rect(o,CX0,y,6,rh,YEL,1) end
    if r.desc and r.desc~='' then
     text(o,r.label,CX0+30,y+14,760,32,28,'l',WHITE)
     text(o,r.desc,CX0+30,y+50,820,24,20,'l',GREY)
    else text(o,r.label,CX0+30,y+math.floor((rh-28)/2),760,32,28,'l',WHITE) end
    local opts=r.opts or {} local idx=1
    for j,op in ipairs(opts) do if r.cur~=nil and op[1]==r.cur then idx=j end end
    local fx=CX0+CW-26-440 local my=y+math.floor(rh/2)
    rect(o,fx,y+12,440,rh-24,FIELD,1)
    text(o,'<',fx+4,my-15,46,30,26,'c',GREY);text(o,'>',fx+390,my-15,46,30,26,'c',GREY)
    text(o,opts[idx] and opts[idx][2] or '-',fx+50,my-13,340,28,24,'c',(r.dim and idx==1) and GREY or (r.dim and YEL or WHITE))
    local li=i
    local function stepf(d)
     if a.ro and not r.free then return a.deny() end
     if #opts==0 then return end
     local j=((idx-1+d)%#opts)+1 r.set(opts[j][1]);G.listWant=li;G.listFocus=G.navFocus.play;a.reopen()
    end
    local nx=function() stepf(1) end
    area(o,id..'_A',CX0,y,fx-CX0,rh,nx)
    area(o,id..'_P',fx,y,80,rh,function() stepf(-1) end)
    area(o,id..'_V',fx+80,y,280,rh,nx)
    area(o,id..'_N',fx+360,y,80,rh,nx)
    G.navAdd(o,id,CX0,y,CW,rh,nx)
    r._step=stepf
   end
   y=y+h
  end
  if maxTop>1 then
   local tot=0 for i=1,n do tot=tot+hgtL(L[i]) end
   local th=math.max(60,math.floor(VH*VH/tot))
   local ty=VY0+math.floor((VH-th)*(G.listTop-1)/math.max(1,maxTop-1))
   rect(o,CX0+CW+26,VY0,4,VH,4210752,1);rect(o,CX0+CW+24,ty,8,th,YEL,1)
  end
  G.tsAdd(o,CX0,VY0,CW,VH,RH,false,function(d) G.listScroll(d) end)
  -- the buttons at the bottom: the first one yellow (BACK), centred together
  local F=a.foot or {} local ws={} local tw=0
  for i,b in ipairs(F) do ws[i]=b[4] and 440 or 300 tw=tw+ws[i] end tw=tw+40*(#F-1)
  local bx=-math.floor(tw/2)
  for i,b in ipairs(F) do
   rect(o,bx,460,ws[i],60,b[4] and YEL or BTN,1);text(o,b[2],bx,474,ws[i],32,b[4] and 28 or 24,'c',b[4] and DARKT or WHITE)
   area(o,b[1],bx,460,ws[i],60,b[3],true)
   bx=bx+ws[i]+40
  end
  G.listFoot=F
 end
 function G.listScroll(d)
  local c=G.listCtx if not c then return end
  local t=math.max(1,math.min(c.maxTop or 1,(G.listTop or 1)+d))
  if t~=G.listTop then G.listTop=t;c.a.reopen() end
 end
 G.gfxHasKb=function() local t=G.tabs[G.tab] return t and (t.hasKb or t.name=='KEYS') end
 end
 -- LAN PLAY (System Link): host a match on this PC or join one on the home network. It replaces the game's MW2 System
 -- Link menus (their server browser is missing from the mobile build). Host: the game's private party, started with
 -- xstartprivateparty, and the Lab's own match start. Join: the browser's native search / join, run by
 -- runtime/lab_offline.c ("lan:" lines; the found games come back as cfg.lan_list, info strings with | separators).
 G.lan=G.lan or {map=1,mode=1,bots=0,list={},gen=-1}
 local function lanN(t,h) for k,v in pairs(t) do if tostring(k):find(h,1,true) then return v end end error('missing '..h) end
 local function lanExec(cmd) return lanN(Engine,'b81a5136c5503e4')(cmd) end
 local function lanField(info,key) return tostring(info):match('|'..key..'|([^|]*)') end
 local function lanMaps() return rawget(_G,'ProjectWZMMPMaps') or {} end
 local function lanModes() return rawget(_G,'ProjectWZMMPModes') or {{ref='war',name='TEAM DEATHMATCH'}} end
 function G.lanState()
  -- host: Lobby.AreWePrivatePartyHost is not registered under that name in this build (the call always failed, so
  -- the host's START MATCH thought it was a guest once someone had joined: "start pressed in a joined lobby").
  -- Use it if it ever exists; otherwise our own state: we pressed HOST and have not joined anyone since.
  local host,members=nil,1
  pcall(function() local f=Lobby.AreWePrivatePartyHost if type(f)=='function' then host=f(0) and true or false end end)
  if host==nil then host=(G.lan.hosting and not G.lan.joined) and true or false end
  pcall(function() members=tonumber(Lobby.GetCurrentNumLobbyMembers(0)) or 1 end)
  return host,members
 end
 function G.lanHost()
  -- what the game's own Lobby.OpenSystemLinkLobby does, without its MW2 menu: system-link dvars, a private party, and
  -- xstartlobby (the lobby server: it answers the other PCs' LAN search with islobby 1 and starts the match later)
  pcall(Lobby.SetupSystemLinkDvars,0)
  local ok,err=pcall(lanExec,'xstartprivateparty')
  -- [lobbymax] (2026-12-15, ticket #0081) xstartlobby makes the lobby with the player limit dvar of that moment (lobby party
  -- 0x5da2db8 +0x51ec0). It is 16 at start-up, but STOP HOSTING / leaving a lobby (xstopprivatematchlobby) sets it to the
  -- private party's 6, so every later HOST in the same run made a 6-player lobby: host + 5, then "room is full" (S21 FE:
  -- max 16 / 6 / 16 with this line). The Lab's match start sets its own value later (MP 12, BR bots + host).
  pcall(function() lanN(Dvar,'2414681ecab880f')('#x3818c699a5caaee4f',16) end)
  if ok then ok,err=pcall(lanExec,'xstartlobby') end
  G.lan.hosting=true;G.lan.status=ok and 'HOSTING. OTHER PCS CAN NOW FIND THIS GAME UNDER SEARCH.' or ('COULD NOT HOST: '..tostring(err))
  G.pending[#G.pending+1]='lan:lobby_hosting=1'   -- [lobbykeep] kept natively: every match gives the menus a new Lua state
  G.log[#G.log+1]='log:lan: host '..(ok and 'started' or ('failed '..tostring(err)))
  G.lanRefresh()
 end
 function G.lanStop()
  -- (2026-12-05) no xstopprivateparty any more: it stopped the player's own private party, so the member list kept showing the
  -- old lobby (a guest stayed in the host's lobby party anyway). The lobby itself is closed / left in G.lobbyLeft ([lobby]).
  G.lan.hosting=false;G.lan.joined=nil;G.lan.status='LEFT THE LAN LOBBY.'
  G.pending[#G.pending+1]='lan:lobby_hosting=0'   -- [lobbykeep]
  G.log[#G.log+1]='log:lan: left the party';G.lanRefresh()
 end
 function G.lanSearch()
  G.lan.searching=true;G.lan.status='SEARCHING THE HOME NETWORK...'
  G.pending[#G.pending+1]='lan:search';G.lanRefresh()
 end
 function G.lanJoin(i,name)
  G.lan.joined=name;G.lan.status='JOINING '..tostring(name)..'...'
  G.pending[#G.pending+1]='lan:join='..(i-1);G.lanRefresh()
 end
 function G.lanStart()
  local map=lanMaps()[G.lan.map] or {ref='mp_mgl_slaughterhouse'}
  local mode=lanModes()[G.lan.mode] or {ref='war'}
  local b=G.lan.bots or 0
  local ok,err=pcall(function()
   lanN(Dvar,'2414681ecab880f')('#x3818c699a5caaee4f',12)
   lanN(Dvar,'2414681ecab880f')('#x33c4bfc3d1fd6467f',-1)
   lanN(MatchRules,'e859fda0484d3de')(mode.ref)
   lanN(MatchRules,'4ab57db91146f919')(1)
   MLG.SetUsingMLGRules(false)
   lanN(Lobby,'e91bda4a0c29fab')(Lobby.BotTeams.FFA,0)
   -- per-team bots from the BOTS page: your side's bots on your team (KorTac = team 1 = Enemy, SpecGru = team 2 = Friendly)
   local t1,t2=math.floor(b/2),b-math.floor(b/2)
   if G.lan.allies and G.lan.opp then
    if (G.side and G.side() or 0)==1 then t1,t2=G.lan.allies,G.lan.opp else t1,t2=G.lan.opp,G.lan.allies end
   end
   lanN(Lobby,'e91bda4a0c29fab')(Lobby.BotTeams.Friendly,t2)
   lanN(Lobby,'e91bda4a0c29fab')(Lobby.BotTeams.Enemy,t1)
   do local rm=rawget(_G,'ProjectWZMRealMap') lanN(Dvar,'e3cb005036e0c0f')('#x3ef237da69bb64ef6',type(rm)=='function' and (rm(map.ref)) or map.ref) end   -- [poi]
   lanExec('xupdatepartystate')
   lanN(Lobby,'5f9b0f2b5d6708c')(true)
  end)
  G.log[#G.log+1]='log:lan: start '..tostring(map.ref)..' '..tostring(mode.ref)..' bots '..b..(ok and '' or (' failed '..tostring(err)))
  if not ok then G.lan.status='COULD NOT START: '..tostring(err);G.lanRefresh();return end
  G.lan.status='STARTING '..tostring(map.name or map.ref)..'...';G.lanRefresh()
  LUI.primaryRoot:Wait(1500).onComplete=function() pcall(MP_COMMON.StartPrivateMatch,0) end
 end
 -- opened from the game's SELECT MODE menu (defaultLua.lua, LAN PLAY): start with its multiplayer map and mode
 function G.lanFrom(lab,maps,modes)
  if type(lab)~='table' then return end
  for i,m in ipairs(maps or {}) do if m.ref==lab.selectedMap then G.lan.map=i end end
  for i,m in ipairs(modes or {}) do if m.ref==lab.mpMode then G.lan.mode=i end end
 end
 function G.lanBack()
  G.lanClose();G.pending[#G.pending+1]='lan:poll=0'
  local lab=rawget(_G,'ProjectWZMLocalCustomization')
  if type(lab)=='table' and lab.openModeMenu then pcall(lab.openModeMenu,'mp') end
 end
 function G.lanClose()
  local o=G.lanOverlay;G.lanOverlay=nil
  if o then pcall(function()o:RemoveFromParent()end)end
 end
 function G.lanRefresh() if G.lanOverlay then local p=G.lanParent;G.lanClose();G.lanOpen(p) end end
 function G.lanOpen(parent)
  if G.lanOverlay or not parent then return end
  G.lanParent=parent
  local host,members=G.lanState();G.lan.members=members;G.lan.isHost=host
  local o=LUI.UIButton.new();o.id='WZMLanPlay';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
  local bg=rect(o,-1600,-900,3200,1800,0,0.94)   -- whole screen; a stretched image only covered the parent's safe area (Retroid)
  text(o,'LAN PLAY',-760,-510,1520,60,44,true)
  text(o,'PLAY WITH OTHER PCS ON YOUR HOME NETWORK. ONE PC HOSTS, THE OTHERS SEARCH AND JOIN. THE HOST STARTS THE MATCH.',-760,-450,1520,30,20,true)
  -- left: host
  rect(o,-770,-400,760,800,1315860,0.85)
  text(o,'HOST',-750,-390,700,40,32,true)
  local maps,modes=lanMaps(),lanModes()
  if G.lan.map>#maps then G.lan.map=1 end
  if G.lan.mode>#modes then G.lan.mode=1 end
  local function cycler(label,y,cur,n,setf)
   text(o,label,-750,y+14,200,32,24,true)
   button(o,'WZMLan_'..label..'_prev','<',-540,y,80,60,false,function()setf(((cur-2)%math.max(n,1))+1)end,28)
   rect(o,-450,y,360,60,2631720,0.9)
   button(o,'WZMLan_'..label..'_next','>',-80,y,80,60,false,function()setf((cur%math.max(n,1))+1)end,28)
   return y
  end
  local mp=maps[G.lan.map];local md=modes[G.lan.mode]
  cycler('MAP',-320,G.lan.map,#maps,function(v)G.lan.map=v;G.lanRefresh()end)
  text(o,mp and mp.name or '-',-450,-306,360,32,24)
  cycler('MODE',-240,G.lan.mode,#modes,function(v)G.lan.mode=v;G.lanRefresh()end)
  text(o,md and md.name or '-',-450,-226,360,32,22)
  text(o,'BOTS',-750,-146,200,32,24,true)
  for i,v in ipairs({0,2,4,6,10})do local val=v
   button(o,'WZMLan_bots_'..v,tostring(v),-540+(i-1)*92,-160,84,60,G.lan.bots==v,function()G.lan.bots=val;G.lanRefresh()end,24)
  end
  if G.lan.hosting and host then
   text(o,'YOU ARE HOSTING. PLAYERS IN THE LOBBY: '..tostring(members),-750,-60,720,32,24,true)
   -- (2026-12-05) START MATCH starts at once and then shows the start's phase and time (G.scPress); the page is rebuilt
   -- often, the button is drawn from G.sc
   G.lanStartEl=G.scEl(button(o,'WZMLanStart','START MATCH',-750,10,720,80,true,function()G.scPress('lan',nil,function()G.lanStart()end)end,30));G.scRedraw()
   button(o,'WZMLanStop','STOP HOSTING',-750,110,720,64,false,function()G.lanStop()end,24)
  else
   text(o,'HOST A LOBBY, WAIT FOR THE OTHERS TO JOIN, THEN START THE MATCH.',-750,-60,720,60,20,true)
   button(o,'WZMLanHost','HOST LAN LOBBY',-750,10,720,80,false,function()G.lanHost()end,30)
  end
  -- right: join
  rect(o,10,-400,760,800,1315860,0.85)
  text(o,'JOIN',30,-390,700,40,32,true)
  button(o,'WZMLanSearch','SEARCH',30,-330,720,64,G.lan.searching==true,function()G.lanSearch()end,26)
  local list=G.lan.list or {}
  if #list==0 then text(o,G.lan.searching and 'NO GAMES FOUND YET. IS THE HOST IN ITS LAN LOBBY?' or 'PRESS SEARCH TO FIND GAMES ON THIS NETWORK.',30,-240,720,30,20,true) end
  local shown=0
  for i,info in ipairs(list)do if shown>=6 then break end
   if G.secMapFits(G.secInfoMap(info)) then shown=shown+1   -- [section] the other side's games are not listed
   local idx=i
   local name=lanField(info,'hostname') or lanField(info,'gamertag') or ('GAME '..i)
   local extra=(lanField(info,'mapname') or '')..' '..(lanField(info,'gametype') or '')
   local y=-250+(shown-1)*90
   rect(o,30,y,520,80,2631720,0.9)
   text(o,string.upper(name),45,y+8,500,32,24,true)
   text(o,string.upper(extra),45,y+44,500,26,18,true)
   button(o,'WZMLanJoin'..i,'JOIN',560,y,190,80,G.lan.joined==name,function()G.lanJoin(idx,name)end,26)
   end
  end
  if #list>0 and shown==0 then   -- [section] games were found, but all on the other side
   local oth=(G.section()=='mp') and 'WARZONE' or 'MULTIPLAYER'
   text(o,#list..' GAME'..(#list>1 and 'S' or '')..' FOUND IN '..oth..'. SWITCH SIDES WITH THE TOP BAR (WZM | ... >) TO SEE '..(#list>1 and 'THEM' or 'IT')..'.',30,-240,720,60,20,true)
  end
  if not host and members>1 and G.lobbyView then   -- [lobby] the host's match, in the HOST panel
   local s1,s2,s3=G.playSummary()
   local hl=text(o,G.lobbyHostLabel(),-750,200,720,30,22,true) pcall(hl.SetRGBFromInt,hl,15000660)
   text(o,s1..'  |  '..s2,-750,236,720,30,22,true);text(o,s3,-750,270,720,30,20,true)
   text(o,'RULES: '..G.rulesSummary(),-750,304,720,30,20,true)
  end
  if not host and members>1 then text(o,'IN A LAN LOBBY ('..members..' PLAYERS). THE HOST STARTS THE MATCH.',30,300,720,30,20,true)
   button(o,'WZMLanLeave','LEAVE LOBBY',30,340,720,50,false,function()G.lanStop()end,22) end
  if G.lan.status then text(o,G.lan.status,-760,420,1520,30,22,true) end
  button(o,'WZMLanBack','BACK',-300,470,600,64,false,function()G.lanBack()end,28)
  o:registerEventHandler('button_secondary',function()G.lanBack();return true end)
  G.lanOverlay=o;G.lanTop=G.topName;parent:addElement(o)
  G.pending[#G.pending+1]='lan:poll=1'
 end
 -- (unused since LAN PLAY moved into SELECT MODE) a LAN PLAY button on the main menu
 function G.lanButton(menu)
  if G.lanBtnFor==menu then return end
  G.lanBtnFor=menu
  button(menu,'WZMLanPlayButton','LAN PLAY',-930,150,330,70,false,function()G.lanOpen(menu)end,26)
 end
 -- The "ADVANCED GRAPHICS" button on the game's Graphics settings page (top right, above the setting rows).
 function G.addButton(menu)
  if G.buttonMenu==menu then return end
  G.buttonMenu=menu
  button(menu,'WZMAdvancedGraphicsButton','ADVANCED GRAPHICS (PC)',300,-525,600,70,false,function()G.open(menu)end,24)
  G.log[#G.log+1]='log:advanced graphics button added to '..tostring(G.topName)
 end
 -- One-time probe (WZM_GFX_PROBE=1): dump what the game's graphics settings are made of to gfx_probe.txt -
 -- globals, settings-related tables, and the string constants of their functions (LuaJIT jit.util).
 function G.probe()
  local out={}
  local function w(s) out[#out+1]=s end
  local ju=nil
  pcall(function() ju=require('jit.util') end)
  if not ju then local j=rawget(_G,'jit'); ju=j and j.util end
  w('jit.util='..tostring(ju~=nil)..' jit='..tostring(rawget(_G,'jit')~=nil))
  local seen={}
  local function consts(f,depth,prefix)
   if not ju or depth>4 then return end
   local ok,info=pcall(ju.funcinfo,f)
   if not ok or type(info)~='table' then return end
   if seen[f] then return end; seen[f]=true
   w(prefix..'@'..tostring(info.source)..':'..tostring(info.linedefined)..'-'..tostring(info.lastlinedefined))
   local strs={}
   for i=1,(info.gcconsts or 0) do
    local ok2,k=pcall(ju.funck,f,-i)
    if ok2 then
     if type(k)=='string' then strs[#strs+1]=k
     elseif type(k)=='proto' or (type(k)~='table' and k~=nil) then consts(k,depth+1,prefix..'  ') end
    end
   end
   for i=0,(info.nconsts or 0)-1 do local ok3,k=pcall(ju.funck,f,i); if ok3 and type(k)=='number' then strs[#strs+1]='#'..tostring(k) end end
   if #strs>0 then w(prefix..'  K: '..table.concat(strs,' | ')) end
  end
  local function dumpTable(name,t,depth)
   if type(t)~='table' or seen[t] or depth>2 then return end
   seen[t]=true
   local keys={}
   for k,v in pairs(t) do keys[#keys+1]=k end
   table.sort(keys,function(a,b)return tostring(a)<tostring(b)end)
   for _,k in ipairs(keys) do
    local v=t[k]
    local line=name..'.'..tostring(k)..' : '..type(v)
    if type(v)=='string' or type(v)=='number' or type(v)=='boolean' then line=line..' = '..tostring(v) end
    w(line)
    if type(v)=='function' then consts(v,0,'    ')
    elseif type(v)=='table' then dumpTable(name..'.'..tostring(k),v,depth+1) end
   end
  end
  -- 1. globals
  local gk={}
  for k,v in pairs(_G) do gk[#gk+1]=tostring(k)..':'..type(v) end
  table.sort(gk); w('GLOBALS '..#gk..': '..table.concat(gk,' '))
  -- 2. settings-related globals
  local pat={'setting','graphic','quality','shadow','texture','device','tier','perf','video','render','resolution','fps','framerate','upscal','preset','bloom','fov'}
  for k,v in pairs(_G) do
   local n=tostring(k):lower()
   for _,p in ipairs(pat) do if n:find(p,1,true) then w('== '..tostring(k)); if type(v)=='table' then dumpTable(tostring(k),v,0) elseif type(v)=='function' then consts(v,0,'  ') end break end end
  end
  -- 3. menu builders whose name mentions settings
  local mb=rawget(_G,'MenuBuilder')
  if type(mb)=='table' then
   for tk,tv in pairs(mb) do
    if type(tv)=='table' then
     for k,v in pairs(tv) do
      local n=tostring(k):lower()
      if n:find('setting',1,true) or n:find('graphic',1,true) then w('== MenuBuilder.'..tostring(tk)..'.'..tostring(k)..' : '..type(v)); if type(v)=='function' then consts(v,0,'  ') end end
     end
    end
   end
  end
  -- 4. LUI menu definitions mentioning settings
  local lui=rawget(_G,'LUI')
  if type(lui)=='table' and type(lui.MenuTemplate)=='table' then w('LUI.MenuTemplate present') end
  for k,v in pairs(_G) do
   if type(v)=='table' and tostring(k):find('^[A-Z]') and not tostring(k):lower():find('setting',1,true) then
    for k2,v2 in pairs(v) do
     local n=tostring(k2):lower()
     if type(k2)=='string' and (n:find('graphic',1,true) or n:find('shadow',1,true) or n:find('texturequal',1,true) or n:find('devicetier',1,true) or n:find('qualitypreset',1,true)) then
      w('== '..tostring(k)..'.'..k2..' : '..type(v2))
      if type(v2)=='function' then consts(v2,0,'  ') elseif type(v2)=='table' then dumpTable(tostring(k)..'.'..k2,v2,1) end
     end
    end
   end
  end
  return out
 end

 -- element tree of a menu (ids, element kinds, text where readable) for the probe
 function G.tree(e,depth,out)
  if depth>14 or #out>4000 then return end
  local t=''
  pcall(function() if e.getText then t=tostring(e:getText()) end end)
  out[#out+1]=string.rep(' ',depth)..tostring(e.id)..(t~='' and (' "'..t..'"') or '')
  local c=e.getFirstChild and e:getFirstChild()
  while c do G.tree(c,depth+1,out); c=c:getNextSibling() end
 end

 -- Unlock the game's own Graphics settings (MobileSettingsGraphics). The phone profile pins Visual Quality to one
 -- level: OPTIONS.MobileInitMobileVisualQualityOptionData reads the allowed range from two device dvars
 -- (0x2e6ee1c811731c3b / 0x2e4bd7c8114cbe85, both 5 = "Very Low"); with the lower one at 0 the dropdown offers
 -- Peak, High, Medium, Low, Very Low. Anti-Aliasing is hidden while its dvar 0xaeffb2cca440e927 is 2 ("unsupported";
 -- 0 off, 1 on). The chosen values are reported to the native side ("set:game_*") and re-applied at start-up.
 local GAME={ {key='game_visual_quality',opt='MobileVisualQuality',init='MobileInitMobileVisualQualityOptionData',hex='7cd753216ba4e393'},
  {key='game_shadow_quality',init='MobileInitMobileShadowQualityOptionData',hex='d13c379878f78cae'},
  {key='game_fps_target',init='MobileInitFramerateCapOptionData',hex='185195a02693b3c5'},
  {key='game_resolution_mode',init='MobileInitMobileResolutionModeOptionData',hex='1a548efd2086eda2'},
  {key='game_upscaling',init='MobileInitMobileUpscalingQualityOptionData',hex='70e6f8a16fcfc0c4'},
  {key='game_aa',hex='aeffb2cca440e927'} }
 G.GAME=GAME
 local function constOf(f,hex)
  local ju=require('jit.util')
  local info=ju.funcinfo(f)
  for i=1,(info.gcconsts or 0) do local ok,k=pcall(ju.funck,f,-i); if ok and tostring(k):find(hex,1,true) then return k end end
 end
 function G.unlock(cfg)
  if G.unlocked then return end
  local O=rawget(_G,'OPTIONS_DATA_GENERATED'); O=O and O.options
  local OP=rawget(_G,'OPTIONS'); local dv=rawget(_G,'Dvar')
  if not O or not OP or not dv or not O.MobileVisualQuality or not O.MobileAntiAliasing or not OP.MobileInitMobileVisualQualityOptionData then return end
  local vqInit=OP.MobileInitMobileVisualQualityOptionData
  local get,set
  for k,v in pairs(dv) do local n=tostring(k); if n:find('0622eaab59aa27e9b',1,true) then get=v elseif n:find('f2414681ecab880f',1,true) then set=v end end
  if not get or not set then return end
  G.dget,G.dset=get,set
  for _,g in ipairs(GAME) do
   local src=g.init and OP[g.init] or O.MobileAntiAliasing.value
   g.dvar=src and constOf(src,g.hex)
  end
  local vqMin=constOf(vqInit,'2e6ee1c811731c3b')
  G.vqMin=vqMin
  if vqMin then
   pcall(set,vqMin,0)
   local ok,t=pcall(vqInit,0)
   if ok and type(t)=='table' then for k,v in pairs(t) do if type(v)=='function' then O.MobileVisualQuality[k]=v end end end
  end
  local aa=GAME[6].dvar
  if aa and get(aa)==2 then pcall(set,aa,0) end
  O.MobileAntiAliasing.buildCondition=function() return true end
  -- re-apply the saved choices (the engine may have reset them from the device profile at start-up)
  local applied={}
  for _,g in ipairs(GAME) do
   local want=type(cfg)=='table' and tonumber(cfg[g.key]) or -1
   if g.dvar and want and want>=0 and get(g.dvar)~=want then pcall(set,g.dvar,want);applied[#applied+1]=g.key..'='..want end
   g.last=g.dvar and get(g.dvar)
  end
  do local want=type(cfg)=='table' and tonumber(cfg.game_fov) or -1
     if want and want>=60 then local ok,cur=pcall(G.fovGet); if ok and cur~=want and pcall(G.fovSet,want) then applied[#applied+1]='game_fov='..want end end end
  G.unlocked=true
  G.log[#G.log+1]='log:game graphics settings unlocked (visual quality '..tostring(GAME[1].dvar and get(GAME[1].dvar))..', anti-aliasing '..tostring(aa and get(aa))..')'..(#applied>0 and ('; re-applied '..table.concat(applied,' ')) or '')
 end
 -- report changes made in the game's own menu so they are saved
 function G.watch()
  if not G.unlocked then return end
  for _,g in ipairs(GAME) do
   if g.dvar then
    local v=G.dget(g.dvar)
    if v~=g.last then
     -- Only a change made in a settings menu is the player's choice. Anything else (the device profile applied again
     -- when a match loads, which also narrows the Visual Quality range back to the phone's level) gets the saved
     -- value put back instead of being saved.
     local want=type(G.cfg)=='table' and tonumber(G.cfg[g.key]) or -1
     local inSettings=G.topName and tostring(G.topName):lower():find('setting',1,true)
     -- [vqkeep] (2026-12-15, ticket #0075) with the game's graphics page skipped (skip_game_graphics, the default) the
     -- player cannot change these in the game's UI at all: our page saves its own changes (G.set, which also sets
     -- g.last). A match's device profile dropped Visual Quality to 3 just as Pause > Settings > Graphics opened, and
     -- that was saved as the player's choice (Very Low came back as Medium after the next restart). Same while our
     -- page is open on top of a settings menu.
     local skipGfx=type(G.cfg)~='table' or tonumber(G.cfg.skip_game_graphics)~=0
     if inSettings and (skipGfx or G.overlay) then inSettings=false end
     if not inSettings then
      if want and want>=0 and type(v)=='number' and v~=want then
       if g.key=='game_visual_quality' and G.vqMin then pcall(G.dset,G.vqMin,0) end
       pcall(G.dset,g.dvar,want); v=G.dget(g.dvar)
       G.log[#G.log+1]='log:'..g.key..' was changed outside the settings menu; saved value '..want..' restored'
      end
     elseif type(v)=='number' then G.pending[#G.pending+1]='set:'..g.key..'='..v end
     g.last=v
    end
   end
  end
 end

-- Main menu: hide the buttons that do nothing offline (Add Friends, the squad / private lobby panel, The Keep,
-- Battle Pass, Store). Gear Up, the mode card and Play stay. Widgets are rebuilt after a match, so each new one is
-- hidden once (marked on the widget).
 local function findId(w,id,d)
  d=d or 0 if d>12 or not w then return nil end
  local c=w:getFirstChild()
  while c do if c.id==id then return c end local x=findId(c,id,d+1) if x then return x end c=c:getNextSibling() end
 end
 -- NO FLASHING of the game's UI under our pages. A game widget we hide is pinned at alpha 0: its SetAlpha (and setAlpha,
 -- if there is one) is wrapped once on the instance, so the game's own clips / focus animations / data-model refreshes
 -- (all Lua calls) can't bring it back between two of our ticks (they did: everything was re-hidden only at 5 Hz, so
 -- the game's menus flashed through ours). The alpha the game asks for while pinned is kept (w._wzmPinA) and given
 -- back by G.nfUnpin. Only the pinning tag unpins (one widget can be hidden by two pages). G.nf counts per tag:
 -- reshow (a pinned / already hidden widget found visible again by a tick: what still flashes), blocked (game re-show
 -- calls the pin swallowed), fresh (first hides; keeps rising on a steady screen = the game rebuilds widgets).
 -- G.nf.on=false (live console) goes back to the old re-hide-every-tick behaviour, for comparisons.
 G.nf=G.nf or {on=true}
 G.nf.cur=G.nf.cur or {reshow={},blocked={},fresh={}}
 G.nf.cum=G.nf.cum or {reshow={},blocked={},fresh={}}
 G.nf.pins=G.nf.pins or setmetatable({},{__mode='k'})
 local function nfInc(kind,tag) tag=tostring(tag or '?') local a,b=G.nf.cur[kind],G.nf.cum[kind] a[tag]=(a[tag] or 0)+1 b[tag]=(b[tag] or 0)+1 end
 G.nfInc=nfInc
 function G.nfPin(w,tag)
  if not w or G.nf.on==false then return false end
  if w._wzmPin then return true end
  return (pcall(function()
   if not w._wzmPinW then
    local base=w.SetAlpha
    if type(base)~='function' then error('no SetAlpha') end
    w.SetAlpha=function(self,a,...) if self._wzmPin then self._wzmPinA=a if a and a~=0 then nfInc('blocked',self._wzmPin) end return base(self,0,...) end return base(self,a,...) end
    local lb=w.setAlpha
    if type(lb)=='function' and lb~=base then
     w.setAlpha=function(self,a,...) if self._wzmPin then self._wzmPinA=a if a and a~=0 then nfInc('blocked',self._wzmPin) end return lb(self,0,...) end return lb(self,a,...) end
    end
    w._wzmPinW=true
   end
   local a=1 pcall(function() a=w:GetAlpha() end)
   w:SetAlpha(0)   -- (not pinned yet: straight through)
   w._wzmPinA=a;w._wzmPin=tag or '?';G.nf.pins[w]=true
  end))
 end
 -- a: the alpha to give back (default: the last one the game asked for, or the one it had when pinned)
 function G.nfUnpin(w,tag,a)
  if not w or not w._wzmPin or (tag and w._wzmPin~=tag) then return end
  w._wzmPin=nil;G.nf.pins[w]=nil
  local v=a if v==nil then v=w._wzmPinA end if v==nil then v=1 end
  pcall(w.SetAlpha,w,v)
 end
 function G.nfUnpinTag(tag) local l={} for w in pairs(G.nf.pins) do if w._wzmPin==tag then l[#l+1]=w end end for _,w in ipairs(l) do G.nfUnpin(w,tag) end end
 function G.nfUnpinAll() local l={} for w in pairs(G.nf.pins) do l[#l+1]=w end for _,w in ipairs(l) do G.nfUnpin(w) end end
 -- hide a game widget (alpha only; input is up to the caller) and keep it hidden
 function G.nfHide(w,tag)
  if not w or not w.GetAlpha then return end
  local ok,a=pcall(w.GetAlpha,w)
  local vis=ok and a and a~=0
  if vis then nfInc(w._wzmNfSeen and 'reshow' or 'fresh',tag) end
  w._wzmNfSeen=true
  if G.nf.on~=false and not w._wzmPin and G.nfPin(w,tag) then return end   -- (the pin takes it to 0 and keeps its alpha)
  if vis then pcall(w.SetAlpha,w,0) end
 end
 -- about every 10 s: log what our ticks still had to re-hide (should stay empty)
 function G.nfReport()
  local nf=G.nf nf.t=(nf.t or 0)+1
  if nf.t%50~=0 then return end
  local function s(t) local p={} for k,v in pairs(t) do p[#p+1]=k..'='..v end table.sort(p) return table.concat(p,',') end
  if next(nf.cur.reshow) then G.log[#G.log+1]='log:noflash re-hidden '..s(nf.cur.reshow)..' | blocked '..s(nf.cur.blocked)..' | fresh '..s(nf.cur.fresh)..(nf.on==false and ' (pin off)' or '') end
  nf.cur={reshow={},blocked={},fresh={}}
 end
 local function hideW(w)
  if not w then return end
  G.nfHide(w,'hub')
  if w._wzmHidden then return end
  w._wzmHidden=true
  for _,f in ipairs({{'SetHandleMouseTree',false},{'SetHandleTouchTree',false},{'SetHandleMouse',false},{'SetFocusable',false}}) do
   if w[f[1]] then pcall(w[f[1]],w,f[2]) end
  end
 end
 function G.hideHub(top)
  local L=top and top.menu and top.menu.MobileMainHubLayout
  if not L then return end
  local P=L.MobilePlayPanel
  if P then hideW(P.MobilePartyWidget);hideW(P.MobilePrivateMatchLobbyButton);hideW(P.MobileMainHubCarousel) end
  -- the tabs themselves stay visible (the navigator moves GEAR UP up into the place of tabs it sees as hidden): only
  -- their contents are hidden, every tick (focus animations can bring them back), and they take no input
  local nav=findId(L.MobileMainHubBottomLeftMenuStack,'tabNavigator')
  if nav then for _,id in ipairs({'tab0','tab1','tab2'}) do local t=findId(nav,id,10)
   if t then
    if not t._wzmNoInput then t._wzmNoInput=true
     for _,f in ipairs({'SetHandleMouseTree','SetHandleTouchTree','SetHandleMouse'}) do if t[f] then pcall(t[f],t,false) end end
     if t.SetFocusable then pcall(t.SetFocusable,t,false) end
    end
    local c=t:getFirstChild() while c do G.nfHide(c,'hubtab') c=c:getNextSibling() end
   end end end
 end
 -- PC-style main menu ([game] menu_style=pc, the default; ADVANCED GRAPHICS > DISPLAY > MAIN MENU STYLE). The mobile
 -- hub's widgets are hidden and a PC-like layout is drawn instead: a tab bar on top (PLAY, WEAPONS, OPERATORS, LAN PLAY,
 -- settings on the right), the play list on the left (mode / map card, LAN PLAY, GEAR UP) and a START MATCH button at
 -- the bottom left; the operator scene stays in the middle. Every button forwards to the hidden original widget, so the
 -- game's own flows (the Lab's local play, SELECT MODE, gear up, settings) run unchanged.
 local ACCENT,DARK,PANEL,GREY=15000660,723466,1579290,10066329
 local function press(w) if w then pcall(function() w:processEvent({name='button_action',controller=0,target=w}) end) end end
 local function hideKeep(w)
  if not w then return end
  if w._wzmA0==nil and not w._wzmPin and w.GetAlpha and w:GetAlpha()~=0 then w._wzmA0=w:GetAlpha() end
  G.nfHide(w,'pchub')
  if not w._wzmNoIn then w._wzmNoIn=true
   for _,f in ipairs({'SetHandleMouseTree','SetHandleTouchTree','SetHandleMouse'}) do if w[f] then pcall(w[f],w,false) end end
   if w.SetFocusable then pcall(w.SetFocusable,w,false) end
  end
 end
 local function colored(e,c) if e and e.SetRGBFromInt then pcall(e.SetRGBFromInt,e,c) end return e end
 -- a flat clickable area (no fill of its own)
 local function hit(parent,id,x,y,w,h,action)
  local e=LUI.UIButton.new();e.id=id;e:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,x*_1080p,(x+w)*_1080p,y*_1080p,(y+h)*_1080p)
  e:registerEventHandler('button_action',function()action();return true end)
  e:registerEventHandler('button_action_disable',function()action();return true end)
  parent:addElement(e);G.navAdd(parent,id,x,y,w,h,action);return e
 end
 local function pcModeText()
  local lab=rawget(_G,'ProjectWZMLocalCustomization')
  if type(lab)~='table' then return 'SELECT MODE','' end
  local ref=lab.selectedMap or 'mp_mgl_slaughterhouse'
  local mapName,modeName,mp=ref,'',false
  for _,m in ipairs(rawget(_G,'ProjectWZMMPMaps') or {}) do if m.ref==ref then mapName=m.name;mp=true end end
  if ref=='mp_mgl_verdansk' then mapName='VERDANSK' elseif ref=='mp_mgl_escape4' then mapName='REBIRTH ISLAND' end
  local bots
  if mp then
   for _,m in ipairs(rawget(_G,'ProjectWZMMPModes') or {}) do if m.ref==lab.mpMode then modeName=m.name end end
   bots=type(lab.botsMP)=='number' and lab.botsMP or 11
  else
   modeName=({[1]='BATTLE ROYALE SOLOS',[2]='BATTLE ROYALE DUOS',[3]='BATTLE ROYALE TRIOS',[4]='BATTLE ROYALE QUADS'})[lab.squadSize or 2] or 'BATTLE ROYALE'
   bots=ref=='mp_mgl_verdansk' and lab.botsVerdansk or lab.botsRebirth
   if type(bots)~='number' then bots=31 end
  end
  return mapName,modeName..'  |  '..bots..(bots==1 and ' BOT' or ' BOTS')
 end
 -- MAP / MODE / BOTS pages of the PC main menu (game-style, offline): they edit the Lab's local-play selection
 -- (ProjectWZMLocalCustomization: selectedMap, mpMode, squadSize, botsMP / botsVerdansk / botsRebirth, botDifficulty,
 -- and for Multiplayer botsAllies / botsOpponents / botDifficultyAllies / botDifficultyOpponents, read by the Lab's
 -- match start in defaultLua.lua). Map pictures are the game's own loading images (MP.GetLobbyMapImage).
 local BRMAPS={{ref='mp_mgl_escape4',name='REBIRTH ISLAND'},{ref='mp_mgl_verdansk',name='VERDANSK'}}
 local MODEDESC={war='Two teams fight it out. First team to the score limit wins.',dom='Capture and hold the three flags to earn points.',
  koth='Capture the hardpoint and hold it while it moves around the map.',conf='Kill enemies and collect their dog tags to score.',
  dm='Everyone for themselves. First to the score limit wins.',sd='Plant or defuse the bomb. One life per round.',
  gun='Every kill gives you the next weapon. First through the list wins.',infect='Killed survivors join the infected. Survive to the end.',
  arena='Two versus two rounds with the same loadout for everyone.',ctf='Take the enemy flag and bring it home.',
  grind='Collect dog tags and bank them at the drop zones.',hq='Capture the headquarters, then defend it without respawns.',
  control='Attack or defend two zones, with a limited number of lives per team.',
  survival='Hold out against waves of enemy bots. Earn cash, buy gear between waves.'}   -- [survival]
 local DIFF={'RECRUIT','REGULAR','HARDENED','VETERAN','ELITE','REALISTIC'}   -- ELITE (4): Battle Royale only (lab_offline.c / br_director.c sharpen the bots); REALISTIC (5): Multiplayer only, VETERAN for the game plus the human-like layer (defaultLua.lua, hb_* in lab_offline.c / br_director.c)
 local function labSel() local l=rawget(_G,'ProjectWZMLocalCustomization') return type(l)=='table' and l or nil end
 local function isMPMap(ref) for _,m in ipairs(rawget(_G,'ProjectWZMMPMaps') or {}) do if m.ref==ref then return true end end return false end
 local function mapImage(parent,ref,x,y,w,h)
  local e=LUI.UIImage.new();e:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,x*_1080p,(x+w)*_1080p,y*_1080p,(y+h)*_1080p)
  local rm=rawget(_G,'ProjectWZMRealMap') if type(rm)=='function' then ref=(rm(ref)) end   -- [poi] a POI map: its big map's image
  local ok=pcall(function() e:setImage(RegisterMaterial(MP.GetLobbyMapImage(ref))) end)
  if not ok then e:SetRGBFromInt(2631720) end
  parent:addElement(e);return e
 end
 local function setMap(lab,ref)
  lab.selectedMap=ref
  if isMPMap(ref) then lab.lastMPMap=ref else lab.lastBRMap=ref end   -- [section] the map to come back to on each side
  pcall(function() local rm=rawget(_G,'ProjectWZMRealMap') lanN(Dvar,'e3cb005036e0c0f')('#x3ef237da69bb64ef6',type(rm)=='function' and (rm(ref)) or ref) end)   -- the frontend preloads the selected map ([poi] the real map)
 end
 -- [section] WARZONE / MULTIPLAYER (2026-12-07), as on the console game: picked on a start screen once per game start
 -- (cfg.boot_id, a new id each start; [game] section_boot = the start it was picked in). The main menu, the map picker and
 -- the online / LAN game lists then show only that side. [game] section: 0 not picked yet, 1 Warzone, 2 Multiplayer.
 function G.section() local v=type(G.cfg)=='table' and tonumber(G.cfg.lab_section) or 0 return (v==1 and 'wz') or (v==2 and 'mp') or nil end
 function G.secName(s) return s=='wz' and 'WARZONE' or (s=='mp' and 'MULTIPLAYER' or '') end
 -- [section] an INTERNET GAMES entry's map: the host sends the map's display name ("HARDHAT", "REBIRTH ISLAND"), an older
 -- host the map ref; G.secMapFits only knew refs, so every multiplayer game counted as Warzone and was listed there
 -- (report 2026-12-08). Names and refs of both lists are matched; an unknown map is listed on both sides.
 function G.secNetFits(map)
  local sc=G.section() map=tostring(map or '') if not sc or map=='' then return true end
  local u=map:upper() local mp
  for _,m in ipairs(rawget(_G,'ProjectWZMMPMaps') or {}) do if m.ref==map or (m.name and tostring(m.name):upper()==u) then mp=true end end
  for _,m in ipairs(BRMAPS) do if m.ref==map or m.name:upper()==u then mp=false end end
  if mp==nil then return true end
  return (sc=='mp')==mp
 end
 function G.secMapFits(ref) local sc=G.section() ref=tostring(ref or '') if not sc or ref=='' then return true end return (sc=='mp')==isMPMap(ref) end
 function G.secInfoMap(info) info=tostring(info or '') return info:match('|wzm|%d+:([^:|]*)') or info:match('|mapname|([^|]*)') end   -- a LAN game's map
 function G.secSet(sc)
  local v=sc=='wz' and 1 or 2
  if type(G.cfg)~='table' then G.cfg={} end
  G.cfg.lab_section=v;G.pending[#G.pending+1]='set:lab_section='..v
  local b=tonumber(G.cfg.boot_id) if b then G.cfg.lab_section_boot=b;G.pending[#G.pending+1]='set:lab_section_boot='..b end
  local lab=labSel()
  if lab and not (G.lobbyLab and G.lobbyLab()) then
   if sc=='wz' and isMPMap(lab.selectedMap) then setMap(lab,lab.lastBRMap or 'mp_mgl_escape4')
   elseif sc=='mp' and not isMPMap(lab.selectedMap) then local m=(rawget(_G,'ProjectWZMMPMaps') or {})[1] setMap(lab,lab.lastMPMap or (m and m.ref) or lab.selectedMap) end
   if sc=='wz' and lab.squadSize~=1 and lab.squadSize~=2 and lab.squadSize~=3 and lab.squadSize~=4 then lab.squadSize=2 end
  end
  G.log[#G.log+1]='log:section: '..G.secName(sc)
  if G.sideScene then pcall(G.sideScene) end   -- the main menu shows this side's operator (stats group 6 / 3)
  G.pcLobbySig=nil   -- the LOBBY list redraws (no SPECGRU / KORTAC tags on the WARZONE side)
 end
 local function teamBots(lab)
  local a,o=tonumber(lab.botsAllies),tonumber(lab.botsOpponents)
  if not a or not o then local b=type(lab.botsMP)=='number' and lab.botsMP or 11;a=math.floor(b/2);o=b-a end
  return a,o
 end
 -- Match rules for multiplayer modes (RULES page): engine MatchRules "commonOption" fields, saved as [rules] in the ini
 -- (gfx keys rule_*, -1 = the mode's own value). defaultLua.lua writes ProjectWZMLocalCustomization.rules into the
 -- rules right after the mode has loaded its defaults, before the match starts.
 local function mins(v) return v==0 and 'NONE' or (v<60 and v..' S' or math.floor(v/60)..' MIN') end
 local function offon(v) return v==1 and 'ON' or 'OFF' end
 G.RULES={
  {key='rule_time',field='timeLimit',label='TIME LIMIT',vals={60,120,180,300,600,900,1200,1800,0},fmt=mins},
  {key='rule_score',field='scoreLimit',label='SCORE LIMIT',vals={5,10,25,50,75,100,150,200,300,0},fmt=function(v) return v==0 and 'NONE' or tostring(v) end},
  {key='rule_wins',field='winLimit',label='ROUNDS TO WIN',vals={1,2,3,4,5,6,8,10}},
  {key='rule_lives',field='numLives',label='LIVES',vals={1,2,3,5,10,0},fmt=function(v) return v==0 and 'UNLIMITED' or tostring(v) end},
  {key='rule_health',field='maxHealth',label='MAX HEALTH',vals={30,50,100,150,200,250,300,500,1000}},
  {key='rule_respawn',field='respawnDelay',label='RESPAWN DELAY',vals={0,1,2,3,5,10},fmt=function(v) return v..' S' end},
  {key='rule_ff',field='friendlyFire',label='FRIENDLY FIRE',vals={0,1,2,3},fmt=function(v) return ({'OFF','ON','REFLECT','SHARED'})[v+1] end},
  {key='rule_hardcore',field='hardcoreModeOn',label='HARDCORE',vals={0,1},fmt=offon,bool=true},
  {key='rule_headshots',field='headshotsOnly',label='HEADSHOTS ONLY',vals={0,1},fmt=offon,bool=true},
  {key='rule_killstreaks',field='allowKillstreaks',label='KILLSTREAKS',vals={1,0},fmt=offon,bool=true},
  {key='rule_perks',field='allowPerks',label='PERKS',vals={1,0},fmt=offon,bool=true},
  {key='rule_killcam',field='showKillcam',label='KILLCAM',vals={1,0},fmt=offon,bool=true},
  {key='rule_radar',field='radarAlwaysOn',label='RADAR ALWAYS ON',vals={0,1},fmt=offon},
 }
 function G.ruleValue(r) local v=type(G.cfg)=='table' and tonumber(G.cfg[r.key]) return (v and v>=0) and v or nil end
 -- the table defaultLua.lua applies: field -> value (booleans as true / false)
 function G.rulesTable()
  local t={};local n=0
  for _,r in ipairs(G.RULES) do local v=G.ruleValue(r) if v then n=n+1;if r.bool then t[r.field]=(v==1) else t[r.field]=v end end end
  return t,n
 end
 function G.rulesSummary()
  local parts={}
  for _,r in ipairs(G.RULES) do local v=(G.ruleShown or G.ruleValue)(r)   -- [lobby] a guest: the host's
   if v then parts[#parts+1]=(r.key=='rule_time' and mins(v)) or (r.key=='rule_score' and ('SCORE '..(v==0 and 'NONE' or v))) or (r.key=='rule_health' and (v..' HP')) or (r.fmt and (r.label..' '..r.fmt(v))) or (r.label..' '..v) end end
  if #parts==0 then return 'GAME DEFAULTS' end
  local s=table.concat(parts,', ');if #s>40 then s=#parts..' CHANGED: '..s end
  return #s>44 and (s:sub(1,42)..'..') or s
 end
 function G.ruleSet(r,v)
  if type(G.cfg)~='table' then G.cfg={} end
  G.cfg[r.key]=v;G.pending[#G.pending+1]='set:'..r.key..'='..v
 end
 G.playText={}
 function G.playSummary()
  local lab=(G.lobbyLab and G.lobbyLab()) or labSel(); if not lab then return '','','' end   -- [lobby] a guest: the host's
  local ref=lab.selectedMap or 'mp_mgl_slaughterhouse'
  local mapName=ref
  for _,m in ipairs(rawget(_G,'ProjectWZMMPMaps') or {}) do if m.ref==ref then mapName=m.name end end
  for _,m in ipairs(BRMAPS) do if m.ref==ref then mapName=m.name end end
  local mode,bots
  if isMPMap(ref) then
   mode='TEAM DEATHMATCH' for _,m in ipairs(rawget(_G,'ProjectWZMMPModes') or {}) do if m.ref==lab.mpMode then mode=m.name end end
   local a,o=teamBots(lab)
   local ffa=false for _,m in ipairs(rawget(_G,'ProjectWZMMPModes') or {}) do if m.ref==lab.mpMode and m.ffa then ffa=true end end
   local d=(DIFF[(tonumber(lab.botDifficultyOpponents) or lab.botDifficulty or 0)+1] or '')
   if ffa then bots=(a+o)..' BOTS  |  '..d   -- [side] free-for-all: no sides
   elseif G.sideName then local sd=G.lobbySide and G.lobbySide() or G.side() bots=G.sideName(sd)..' '..a..'  VS  '..G.sideName(1-sd)..' '..o..'  |  '..d   -- [lobby]
   else bots=a..' + '..o..' BOTS  |  '..d end
  else
   mode=({[1]='BATTLE ROYALE SOLOS',[2]='BATTLE ROYALE DUOS',[3]='BATTLE ROYALE TRIOS',[4]='BATTLE ROYALE QUADS'})[lab.squadSize or 2] or 'BATTLE ROYALE'
   local b=ref=='mp_mgl_verdansk' and lab.botsVerdansk or lab.botsRebirth; if type(b)~='number' then b=31 end
   bots=b..' BOTS  |  '..(DIFF[(tonumber(lab.brDifficulty) or 4)+1] or '')
   if (tonumber(lab.brResurgence) or 1)==2 and ref=='mp_mgl_verdansk' and rawget(_G,'ProjectWZMRumbleTest')==true then mode=mode:gsub('BATTLE ROYALE','RUMBLE')   -- [rumble]
   elseif (tonumber(lab.brResurgence) or 1)~=0 and ((rawget(_G,'ProjectWZMBRResurgence') or {})[ref]) then mode=mode:gsub('BATTLE ROYALE','RESURGENCE') end
  end
  return mapName,mode,bots
 end
 function G.playClose() local o=G.playOverlay;G.playOverlay=nil;G.navFocus.play=nil;if o then pcall(function()o:RemoveFromParent()end) if G.pcRoot and not G.opRoot and not G.bkRoot then pcall(G.pcRoot.SetAlpha,G.pcRoot,1) end end end
 function G.playOpen(parent,kind,tab)
  G.playClose();if not parent then return end
  local lab=labSel();if not lab then return end
  -- [lobby] a guest in a lobby: the host's settings, read-only (only BACK, the tabs and the own side work)
  local ro=G.lobbyLab and G.lobbyLab() if ro then lab=ro end
  local hit,button=hit,button
  if ro then
   local h0,b0=hit,button
   local function free(id) return id=='WZMPlayBack' or id:find('^WZMPlayTab') or id:find('^WZMPlayBotsSide') end
   local function deny() G.log[#G.log+1]='log:lobby: '..tostring(kind)..' page is read-only (set by the host)' end
   hit=function(p,id,x,y,w,h,a) return h0(p,id,x,y,w,h,free(id) and a or deny) end
   button=function(p,id,v,x,y,w,h,s,a,z) return b0(p,id,v,x,y,w,h,s,free(id) and a or deny,z) end
  end
  G.playParent=parent;G.playKind=kind
  local function reopen(t) G.playOpen(parent,kind,t) end
  local o=LUI.UIButton.new();o.id='WZMPlayPage';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
  local bg=rect(o,-1600,-900,3200,1800,0,0.97)   -- whole screen; a stretched image only covered the parent's safe area (Retroid)
  rect(o,-1200,-540,2400,86,DARK,0.95);rect(o,-1200,-456,2400,4,15000660,1)
  local titles={map='SELECT MAP',mode='SELECT MODE',bots='BOT SETTINGS',rules='MATCH RULES',section='SELECT GAME'}
  colored(text(o,titles[kind] or '',G.android and -770 or -930,-517,800,40,36,true),ACCENT)
  if ro then colored(text(o,G.lobbyHostLabel()..'  |  ONLY THE HOST CAN CHANGE THIS',0,-510,930,30,22,true),ACCENT) end   -- [lobby]
  local mp=isMPMap(lab.selectedMap)
  local ownBack=false   -- [gfxui] pages drawn by G.listPage bring their own BACK
  if kind=='section' then   -- [section] the start screen: WARZONE or MULTIPLAYER
   local cur=G.section()
   local maps,modes=rawget(_G,'ProjectWZMMPMaps') or {},rawget(_G,'ProjectWZMMPModes') or {}
   local some={} for i=1,math.min(3,#modes) do some[#some+1]=modes[i].name end
   local cards={{'wz','WARZONE','BATTLE ROYALE  |  RESURGENCE  |  SOLOS TO QUADS','REBIRTH ISLAND  |  VERDANSK','mp_mgl_verdansk'},   -- Verdansk's picture: Rebirth's only streams in once Rebirth is the selected map (a white card on Android)

                {'mp','MULTIPLAYER',#modes..' MODES  |  '..#maps..' MAPS',table.concat(some,'  |  ')..(#modes>3 and '  |  MORE' or ''),maps[1] and maps[1].ref or 'mp_mgl_escape4'}}
   for i,c in ipairs(cards) do
    local x=-930+(i-1)*940;local y=-400;local w,h=920,760
    local sel=cur==c[1]
    rect(o,x-4,y-4,w+8,h+8,sel and ACCENT or 2631720,sel and 1 or 0.8)
    mapImage(o,c[5],x,y,w,h-230)
    rect(o,x,y+h-230,w,230,PANEL,0.97);rect(o,x,y+h-230,8,230,ACCENT,1)
    text(o,c[2],x+40,y+h-205,w-80,80,72,true)
    colored(text(o,c[3],x+40,y+h-110,w-80,32,26,true),GREY)
    colored(text(o,c[4],x+40,y+h-68,w-80,28,20,true),GREY)
    if sel then colored(text(o,'LAST PLAYED',x+w-280,y+24,250,32,24),ACCENT) end
    local sc=c[1];hit(o,'WZMPlaySec_'..sc,x,y,w,h,function()G.secSet(sc);G.playClose()end)
   end
  elseif kind=='map' then
   local br=(tab=='br') or (tab==nil and not mp)
   local sec=G.section() if sec then br=(sec=='wz') end   -- [section] only this side's maps
   for i,t in ipairs(sec and {} or {{'MULTIPLAYER',false},{'BATTLE ROYALE',true}}) do
    local sel=(t[2]==br)
    local tx=colored(text(o,t[1],-930+(i-1)*300,-420,280,34,26,true),sel and 16777215 or GREY)
    if sel then rect(o,-930+(i-1)*300,-382,200,5,ACCENT,1) end
    local isbr=t[2]; hit(o,'WZMPlayTab'..i,-930+(i-1)*300,-430,280,60,function()reopen(isbr and 'br' or 'mp')end)
   end
   local list=br and BRMAPS or (rawget(_G,'ProjectWZMMPMaps') or {})
   -- the grid shrinks to fit every map above the BACK button (2 rows of 3 at full size; 7..12 maps: 4 columns x 3 rows,
   -- more: 5 columns). The page has no scrolling, so a third row of full-size cards would run off the screen.
   local cols=#list<=6 and 3 or (#list<=12 and 4 or 5)
   local rows=math.max(1,math.ceil(#list/cols))
   local gw,gh=1860,770   -- x -930..930, y -330..440 (BACK is at y 470)
   local w=math.min(600,math.floor((gw-(cols-1)*20)/cols));local h=math.min(338,math.floor((gh-(rows-1)*20)/rows))
   for i,m in ipairs(list) do
    local col=(i-1)%cols;local row=math.floor((i-1)/cols)
    local x=-930+col*(w+20);local y=-330+row*(cols==3 and 390 or h+20)   -- up to 6 maps: the old 2x3 layout
    local sel=lab.selectedMap==m.ref
    rect(o,x-4,y-4,w+8,h+8,sel and ACCENT or 2631720,sel and 1 or 0.8)
    mapImage(o,m.ref,x,y,w,h)
    rect(o,x,y+h-64,w,64,0,0.75)
    text(o,m.name,x+20,y+h-52,w-40,40,34,true)
    if sel then colored(text(o,'SELECTED',x+w-200,y+h-46,180,30,22),ACCENT) end
    local ref=m.ref
    hit(o,'WZMPlayMap_'..ref,x,y,w,h,function()
     setMap(lab,ref)
     if not isMPMap(ref) and lab.squadSize~=1 and lab.squadSize~=2 and lab.squadSize~=3 and lab.squadSize~=4 then lab.squadSize=2 end
     G.playClose()
    end)
   end
  elseif kind=='mode' then
   if mp then
    for i,m in ipairs(rawget(_G,'ProjectWZMMPModes') or {}) do
     -- 13 modes: three columns of compact cards
     local x=-930+((i-1)%3)*625;local y=-400+math.floor((i-1)/3)*165;local w,h=610,150
     local sel=lab.mpMode==m.ref
     rect(o,x,y,w,h,PANEL,0.95);rect(o,x,y,8,h,sel and ACCENT or 4210752,1)
     text(o,m.name,x+30,y+22,w-60,44,38,true)
     colored(text(o,string.upper(MODEDESC[m.ref] or ''),x+30,y+82,w-60,26,16,true),GREY)
     if sel then colored(text(o,'SELECTED',x+w-180,y+12,160,26,18),ACCENT) end
     local ref=m.ref;hit(o,'WZMPlayMode_'..ref,x,y,w,h,function()lab.mpMode=ref;G.playClose()end)
    end
   else
    for i,sz in ipairs({1,2,3,4}) do   -- SOLOS (2026-12-07): four cards
     local x=-930+(i-1)*470;local y=-400;local w,h=450,260
     local sel=lab.squadSize==sz
     rect(o,x,y,w,h,PANEL,0.95);rect(o,x,y,8,h,sel and ACCENT or 4210752,1)
     text(o,({'SOLOS','DUOS','TRIOS','QUADS'})[i],x+40,y+60,w-80,60,54,true)
     colored(text(o,sz==1 and 'EVERY PLAYER ON THEIR OWN' or ('SQUADS OF '..sz),x+40,y+150,w-80,30,22,true),GREY)
     local v=sz;hit(o,'WZMPlaySquad_'..sz,x,y,w,h,function()lab.squadSize=v;G.playClose()end)
    end
   end
  elseif kind=='bots' then
   -- [gfxui] the settings page's layout (G.listPage): rows with a description and a value field
   local L={}
   local function sel(id,label,desc,values,cur,setf,fmt,free)
    local opts={} for _,v in ipairs(values) do opts[#opts+1]={v,fmt and fmt(v) or tostring(v)} end
    L[#L+1]={id=id,label=label,desc=desc,opts=opts,cur=cur,set=setf,free=free}
   end
   local title,note
   if mp then
    local a,op=teamBots(lab)
    local function setA(v) lab.botsAllies=v;lab.botsOpponents=op;lab.botsMP=math.max(1,v+op) end
    local function setO(v) lab.botsOpponents=v;lab.botsAllies=a;lab.botsMP=math.max(1,a+v) end
    local sd=G.side and G.side() or 0
    local own=sd if ro then sd=G.lobbySide() end   -- [lobby] a guest: the bots of the host's side
    local ffa=false for _,m in ipairs(rawget(_G,'ProjectWZMMPModes') or {}) do if m.ref==lab.mpMode and m.ffa then ffa=true end end
    local dfmt=function(v) return DIFF[v+1] end
    L[#L+1]={head=G.SIDES[sd]..(ro and ' BOTS  (HOST\'S SIDE)' or ' BOTS  (YOUR SIDE)')}
    sel('allies','BOTS','Bots on '..(ro and 'the host\'s' or 'your')..' side, next to you',{0,1,2,3,4,5},a,setA)
    sel('alliesDiff','DIFFICULTY','REALISTIC = VETERAN that moves, aims and shoots more like a player',{0,1,2,3,5},tonumber(lab.botDifficultyAllies) or lab.botDifficulty or 0,function(v)lab.botDifficultyAllies=v end,dfmt)
    L[#L+1]={head=G.SIDES[1-sd]..' BOTS'}
    sel('opp','BOTS','Bots on the other side',{0,1,2,3,4,5,6},op,setO)
    sel('oppDiff','DIFFICULTY','REALISTIC = VETERAN that moves, aims and shoots more like a player',{0,1,2,3,5},tonumber(lab.botDifficultyOpponents) or lab.botDifficulty or 0,function(v)lab.botDifficultyOpponents=v;lab.botDifficulty=v end,dfmt)
    -- [side] the side you play (also X / T on this page and on the main menu)
    L[#L+1]={head='YOUR SIDE'}
    sel('side','SIDE',G.android and 'X switches it here and on the main menu' or 'X / T switch it here and on the main menu',{0,1},own,function(v) if G.side()~=v then G.sideSet(v) end end,function(v) return G.SIDES[v] end,true)
    local mn='MULTIPLAYER' for _,m in ipairs(rawget(_G,'ProjectWZMMPModes') or {}) do if m.ref==lab.mpMode then mn=m.name end end
    title=mn
    note=ro and (G.lobbyHostLabel()..'. ONLY THE HOST CAN CHANGE THE BOTS.') or (ffa and ('FREE-FOR-ALL: NO SIDES, ALL '..(a+op)..' BOTS PLAY FOR THEMSELVES.') or ('12 PLAYERS AT MOST: YOU + 5 '..G.SIDES[sd]..' BOTS AGAINST 6 '..G.SIDES[1-sd]..' BOTS.'))
   else
    local key=lab.selectedMap=='mp_mgl_verdansk' and 'botsVerdansk' or 'botsRebirth'
    local max=(rawget(_G,'ProjectWZMBRBots') or {})[lab.selectedMap] or 31
    local b=type(lab[key])=='number' and lab[key] or 31
    local counts={} local seen={}
    for _,v in ipairs({1,2,4,8,12,16,20,24,28,31,36,40,44,48,52,56,60,64,max,b}) do if v>=1 and v<=max and not seen[v] then seen[v]=true;counts[#counts+1]=v end end
    table.sort(counts)
    L[#L+1]={head='BOTS'}
    sel('brBots','BOTS','Up to '..max..' on this map',counts,b,function(v) lab[key]=v end,function(v) return v..' BOTS' end)
    sel('brDiff','DIFFICULTY','ELITE = VETERAN with sharper aim and faster reactions; they hunt more',{0,1,2,3,4},tonumber(lab.brDifficulty) or 4,function(v)lab.brDifficulty=v end,function(v)return DIFF[v+1]end)
    if (rawget(_G,'ProjectWZMBRResurgence') or {})[lab.selectedMap] then
     -- [rumble] Verdansk: RUMBLE too (two teams in one area, respawns). Hidden until the bots move in it (2026-12-10: area,
     -- teams and tickets work, the bots stand still); dev: rawset(_G,'ProjectWZMRumbleTest',true) shows it.
     local vd=lab.selectedMap=='mp_mgl_verdansk' and rawget(_G,'ProjectWZMRumbleTest')==true
     local cur=tonumber(lab.brResurgence) or 1 if cur==2 and not vd then cur=1 end if cur~=2 then cur=cur~=0 and 1 or 0 end
     L[#L+1]={head='MODE'}
     sel('brMode','MODE','Resurgence: skydive back in while a squad mate lives. Classic: the gulag'..(vd and '. Rumble: two teams in one area' or ''),vd and {1,0,2} or {1,0},cur,function(v)lab.brResurgence=v end,function(v)return v==1 and 'RESURGENCE' or v==2 and 'RUMBLE' or 'CLASSIC' end)
     if vd and cur==2 then
      local AREAS={'random','storage','port','quarry','lumber','boneyard','farm','downtown','promeast'}
      local NAMES={random='RANDOM',storage='STORAGE TOWN',port='PORT',quarry='QUARRY',lumber='LUMBER',boneyard='BONEYARD',farm='FARMLAND',downtown='DOWNTOWN',promeast='PROMENADE EAST'}
      local ai=1 for i,a in ipairs(AREAS) do if a==(lab.rumbleArea or 'random') then ai=i end end
      local idx={} for i=1,#AREAS do idx[i]=i end
      sel('brArea','AREA','Where the two teams fight',idx,ai,function(v)lab.rumbleArea=AREAS[v] end,function(v)return NAMES[AREAS[v]] end)
     end
    end
    title='BATTLE ROYALE'
    note=ro and (G.lobbyHostLabel()..'. ONLY THE HOST CAN CHANGE THE BOTS.') or 'BOTS AND THEIR DIFFICULTY FOR BATTLE ROYALE ON THIS MAP.'
   end
   ownBack=true
   G.listPage(o,{kind='bots',title=title,note=note,lines=L,ro=ro and true or false,reopen=function() reopen(tab) end,
    deny=function() G.log[#G.log+1]='log:lobby: bots page is read-only (set by the host)' end,
    foot={{'WZMPlayBack','BACK',function()G.playClose()end,true}}})
  end
  if kind=='rules' then
   if not mp then
    colored(text(o,'MATCH RULES APPLY TO MULTIPLAYER MODES. BATTLE ROYALE KEEPS ITS OWN RULES.',-930,-380,1800,34,26,true),GREY)
   else
    -- [gfxui] the settings page's layout (G.listPage): rows with a description and a value field, scrolling
    ownBack=true
    local modeName='MATCH RULES' for _,m in ipairs(rawget(_G,'ProjectWZMMPModes') or {}) do if m.ref==lab.mpMode then modeName=m.name end end
    local L={} local get=G.ruleShown or G.ruleValue
    for _,r in ipairs(G.RULES) do
     if G.RULEHEADS[r.key] then L[#L+1]={head=G.RULEHEADS[r.key]} end
     local opts={{-1,'GAME'}} for _,v in ipairs(r.vals) do opts[#opts+1]={v,r.fmt and r.fmt(v) or tostring(v)} end
     local rr=r L[#L+1]={id=r.key,label=r.label,desc=G.RULEDESC[r.key],opts=opts,cur=get(r) or -1,set=function(v) G.ruleSet(rr,v) end,dim=true}
    end
    G.listPage(o,{kind='rules',title=modeName,lines=L,ro=ro and true or false,reopen=function() reopen(tab) end,
     note=ro and (G.lobbyHostLabel()..'. ONLY THE HOST CAN CHANGE THESE.') or 'GAME = THE VALUE OF THE MODE. APPLIES TO EVERY MULTIPLAYER MODE AND TO LAN MATCHES YOU HOST.',
     deny=function() G.log[#G.log+1]='log:lobby: rules page is read-only (set by the host)' end,
     foot={{'WZMPlayBack','BACK',function()G.playClose()end,true},{'WZMRuleReset','RESET ALL',function()
      if ro then return end for _,r in ipairs(G.RULES) do if G.ruleValue(r) then G.ruleSet(r,-1) end end reopen(tab) end}}})
   end
  end
  if not ownBack then button(o,'WZMPlayBack','BACK',-300,470,600,64,false,function()G.playClose()end,28) end
  o:registerEventHandler('button_secondary',function()G.playClose();return true end)
  G.playOverlay=o;G.playTop=G.topName;parent:addElement(o)
  if G.pcRoot then pcall(G.pcRoot.SetAlpha,G.pcRoot,0) end   -- the main menu is not drawn under the page
 end
 -- ===== [side] SPECGRU / KORTAC (setting [game] team_side 0 / 1; _side_work/COORD.md) =====================================
 -- The game's own "selected superfaction" (customizationSetup.selectedOperatorIndex, OPERATOR.Get/SetSelectedOperatorIndex,
 -- 0 = WEST = SpecGru, 1 = EAST = KorTac) picks which of the two equipped operators the main menu shows
 -- (OPERATOR.GetLocalPlayerCharacterData), and the party sends it to the other lobby members
 -- (alwaysLoaded.activeParty.members.<i>.selectedOperatorIndex): it is the side here. In Multiplayer team 1 = axis =
 -- KORTAC, team 2 = allies = SPECGRU (Lobby.GetSuperFactionIndexFromTeam); defaultLua.lua puts the host on that team.
 G.SIDES={[0]='SPECGRU',[1]='KORTAC'}
 G.SIDECOL={[0]=7123199,[1]=16747076}   -- the lobby tags: light blue / orange
 function G.side() local v=type(G.cfg)=='table' and tonumber(G.cfg.team_side) return (v==1) and 1 or 0 end
 function G.sideName(s) if s==nil then s=G.side() end return G.SIDES[s] or 'SPECGRU' end
 local function sideGame() local v pcall(function() v=OPERATOR.GetSelectedOperatorIndex(0) end) return tonumber(v) end
 G.sideGame=sideGame
 -- the main menu scene shows the side's operator (the game's own main menu display, as defaultLua.lua refreshes it)
 function G.sideScene()
  local m=G.pcFor
  if not m or G.opRoot or G.topName~='MainMenuMobile' then return end   -- the OPERATORS page shows its own preview
  pcall(MainMenuMobileUtils.DisplayMainOperators,m,0)
  G.pcTorsoT=4   -- the picture mode's torso cut-out follows on the next tick
 end
 function G.sideApply(s,why)
  if sideGame()~=s then
   -- written straight into the player data of the stats groups 3..7 (like the operators page does):
   -- OPERATOR.SetSelectedOperatorIndex changes nothing in the mobile build
   local n=0
   for g=3,7 do if pcall(function() local f=PLAYER_DATA.IO(0,g).customizationSetup.selectedOperatorIndex if f:get()~=s then f:set(s) end end) then n=n+1 end end
   local ok=sideGame()==s
   G.log[#G.log+1]='log:side '..G.sideName(s)..' ('..why..', '..n..' groups'..(ok and '' or ', NOT TAKEN')..')'
   if not ok then G.sideFail=(G.sideFail or 0)+1 end
  end
  G.sideScene()
 end
 function G.sideSet(s)
  s=(s==1) and 1 or 0
  if type(G.cfg)~='table' then G.cfg={} end
  G.cfg.team_side=s;G.pending[#G.pending+1]='set:team_side='..s
  G.sideFail=nil;G.sideTeamAsk=nil;G.sideTT=9
  G.sideApply(s,'switched')
  if G.pcSideUpdate then pcall(G.pcSideUpdate) end
  G.pcLobbySig=nil
 end
 function G.sideToggle() G.sideSet(1-G.side()) end
 -- every tick in the front end: the game's selected superfaction follows the setting (a new profile / Lua state starts
 -- on the stored one; the game's own screens may change it)
 -- [side] PC: the runtime keeps our lobby slot on the side's team every frame until the match starts (lab_offline.c
 -- lab_side_keep_frame, like wzm_android.js sideKeep): party_requestTeam alone is undone by the game, which puts the
 -- host's slot back to team 0 and then balances it onto the team with fewer players (KORTAC with SPECGRU picked,
 -- player report 2026-12-07). side_keep = 0 (off: in a match, not the host, no team mode) / 1 KORTAC / 2 SPECGRU.
 function G.sideKeepTick()
  if G.android then return end
  local k=0
  local ig=false pcall(function() ig=CONDITIONS.InGame() and true or false end)
  if not ig then
   local host=true pcall(function() local h=Lobby.AreWePrivatePartyHost and Lobby.AreWePrivatePartyHost() if h==false then host=false end end)
   local mine=nil pcall(function() mine=LUI.DataSourceInGlobalModel.new('alwaysLoaded.activeParty.members.0.isMyPlayer'):GetValue(0) end)
   if host and mine~=false then local ok,w=pcall(G.sideTeamWant) if ok and (w==1 or w==2) then k=w end end
  end
  G.sideKeepN=(G.sideKeepN or 0)+1
  -- sent again every 5th tick: the runtime drops the keep when it is not refreshed for 15 s (this Lua state stops
  -- ticking once the match runs)
  if k~=G.sideKeepSent or G.sideKeepN%5==0 then G.sideKeepSent=k;G.pending[#G.pending+1]='set:side_keep='..k end
 end
 function G.sideTick()
  pcall(G.sideKeepTick)
  if type(G.cfg)~='table' or G.cfg.team_side==nil or (G.sideFail or 0)>=3 then return end
  local ig=false pcall(function() ig=CONDITIONS.InGame() and true or false end)
  if ig then return end
  local g=sideGame()
  if g~=nil and g~=G.side() then G.sideApply(G.side(),'restored') end
  pcall(G.sideTeamTick)
 end
 -- In a lobby party (LAN host or guest, or the local match lobby): ask for the side's team with the game's own console
 -- command party_requestTeam <team> (the host sets it, a guest's request goes to the host). The team is party member
 -- data, so every member sees it (the LOBBY list tags) and the match puts the player on it. BR / free-for-all: team 0.
 function G.sideTeamWant()
  local lab=labSel()
  local host=true
  pcall(function() local h=Lobby.AreWePrivatePartyHost and Lobby.AreWePrivatePartyHost() if h==false then host=false end end)
  local n=0 pcall(function() n=tonumber(Lobby.GetCurrentNumLobbyMembers(0)) or 0 end)
  if host or n<=1 then
   if not lab or not isMPMap(lab.selectedMap) then return 0 end
   for _,m in ipairs(rawget(_G,'ProjectWZMMPModes') or {}) do if m.ref==lab.mpMode and m.ffa then return 0 end end
  end
  return G.side()==1 and 1 or 2
 end
 function G.sideTeamTick()
  G.sideTT=(G.sideTT or 0)+1
  if G.sideTT%10~=0 then return end   -- every 2 s
  local n=0 pcall(function() n=tonumber(Lobby.GetCurrentNumLobbyMembers(0)) or 0 end)
  if n<1 then return end
  local cur
  for i=0,math.min(n,18)-1 do
   local mine pcall(function() mine=LUI.DataSourceInGlobalModel.new('alwaysLoaded.activeParty.members.'..i..'.isMyPlayer'):GetValue(0) end)
   if mine==true then pcall(function() cur=tonumber(LUI.DataSourceInGlobalModel.new('alwaysLoaded.activeParty.members.'..i..'.team'):GetValue(0)) end) break end
  end
  if cur==nil then return end
  local want=G.sideTeamWant()
  local lk=tostring(n)..'|'..tostring(G.sc and G.sc.ph or '')
  if want~=G.sideTeamLastWant or lk~=G.sideTeamLobbyKey then G.sideTeamLastWant=want;G.sideTeamLobbyKey=lk;G.sideTeamAsk=nil end   -- a new lobby / start asks again
  if cur==want or (want==0 and cur~=1 and cur~=2) then G.sideTeamAsk=nil return end
  G.sideTeamAsk=(G.sideTeamAsk or 0)+1
  if G.sideTeamAsk>5 then return end   -- not taken (no lobby party yet, or an old host): stop asking until it changes
  local ok,err=pcall(function() for k,v in pairs(Engine) do if tostring(k):find('b81a5136c5503e4',1,true) then v('party_requestTeam '..want,0) end end end)
  G.log[#G.log+1]='log:side: lobby team '..tostring(cur)..' -> party_requestTeam '..want..(ok and '' or (' error '..tostring(err)))
 end
 -- Lobby members (right side, like the PC game): names from the party model alwaysLoaded.activeParty.members.<i>,
 -- member index 0 = the lobby host. Rebuilt when the list changes (checked about once a second).
 local function lobbyMembers()
  local n=0;pcall(function() n=tonumber(Lobby.GetCurrentNumLobbyMembers(0)) or 0 end)
  local list={}
  for i=0,math.min(n,18)-1 do
   local name,idx,xuid,team,mine
   -- [side] the member's lobby team (party data, set by party_requestTeam): 1 = KORTAC, 2 = SPECGRU, 0 = none yet
   pcall(function() team=tonumber(LUI.DataSourceInGlobalModel.new('alwaysLoaded.activeParty.members.'..i..'.team'):GetValue(0)) end)
   pcall(function() mine=LUI.DataSourceInGlobalModel.new('alwaysLoaded.activeParty.members.'..i..'.isMyPlayer'):GetValue(0) end)
   pcall(function()
    name=LUI.DataSourceInGlobalModel.new('alwaysLoaded.activeParty.members.'..i..'.gamertag'):GetValue(0)
    idx=LUI.DataSourceInGlobalModel.new('alwaysLoaded.activeParty.members.'..i..'.memberIndex'):GetValue(0)
    xuid=tonumber(LUI.DataSourceInGlobalModel.new('alwaysLoaded.activeParty.members.'..i..'.xuid'):GetValue(0))
   end)
   name=tostring(name or ''):gsub('%(.*$','')
   -- bots of the last match stay in the member list (32-bit ids): players only
   if xuid and xuid<4294967296 then name='' end
   if name~='' and not name:find('xhash',1,true) and name:sub(1,1)~='@' then
    local me=(mine==true) or (type(G.pname)=='string' and G.pname~='' and name==G.pname)
    list[#list+1]={name=name,host=(tonumber(idx)==0),me=me,side=me and G.side() or (team==1 and 1) or (team==2 and 0) or nil}
   end
  end
  if G.lobbyDeadSig and #list>1 then local keep={} for _,m in ipairs(list) do if m.me then keep[1]=m end end if #keep==1 then list=keep end end   -- [lobby] a dead lobby's old list: alone
  if #list==0 then   -- not in a party: the local player alone (Android has no launcher name: the gamertag, else YOU)
   local nm=type(G.pname)=='string' and G.pname or ''
   if nm=='' then pcall(function() local g=tostring(Lobby.GetLobbyHostGamertag(0) or '') if not g:find('xhash',1,true) and g:sub(1,1)~='@' then nm=g:gsub('%(.*$','') end end) end
   if nm=='' then nm='YOU' end
   list[1]={name=nm,host=false,me=true,side=G.side()}
  end
  return list
 end
 function G.pcLobbyUpdate(force)
  local h=G.pcLobbyHolder; if not h then return end
  G.pcLobbyN=(G.pcLobbyN or 0)+1
  if not force and G.pcLobbyN%5~=0 then return end
  local list=lobbyMembers()
  local sig=#list..':' for _,m in ipairs(list) do sig=sig..m.name..(m.host and '*' or '')..tostring(m.side)..'|' end
  if sig==G.pcLobbySig and not force then return end
  G.pcLobbySig=sig
  local c=h:getFirstChild() while c do local nx=c:getNextSibling() pcall(function()c:RemoveFromParent()end) c=nx end
  local ACC,PAN,GRY=15000660,1579290,10066329
  colored(text(h,'LOBBY',480,-297,300,30,24,true),ACC)
  colored(text(h,#list..(#list==1 and ' PLAYER' or ' PLAYERS'),630,-295,300,30,22,true),GRY)
  for i,m in ipairs(list) do
   local y=-258+(i-1)*58
   rect(h,480,y,450,52,PAN,0.88)
   if m.host and #list>1 then rect(h,480,y,6,52,ACC,1) end
   text(h,string.upper(m.name),500,y+10,235,32,26,true)
   if m.side and G.SIDES and not (G.section and G.section()=='wz') then colored(text(h,G.SIDES[m.side],740,y+14,95,26,18,true),G.SIDECOL[m.side]) end   -- [side]
   if m.host and #list>1 then colored(text(h,'HOST',830,y+14,90,26,18,true),ACC)
   elseif m.me or (type(G.pname)=='string' and m.name==G.pname) then colored(text(h,'YOU',840,y+14,80,26,18,true),GRY) end
  end
 end
 -- [side] the SIDE card's look: the chosen half yellow with dark text
 function G.pcSideUpdate()
  local el=G.pcSideEl if not el then return end
  local s=G.side()
  for k=0,1 do local e=el[k] if e then
   pcall(e.f.SetRGBFromInt,e.f,k==s and ACCENT or PANEL)
   pcall(e.t.SetRGBFromInt,e.t,k==s and DARK or GREY)
  end end
  -- [section] no SPECGRU / KORTAC on the WARZONE side: the card is hidden (one operator for every match)
  local wz=G.section and G.section()=='wz'
  for k=0,1 do local e=el[k] if e then pcall(e.f.SetAlpha,e.f,wz and 0 or 0.95) pcall(e.t.SetAlpha,e.t,wz and 0 or 1) end end
  if G.pcSideLbl then pcall(G.pcSideLbl.SetAlpha,G.pcSideLbl,wz and 0 or 1) end
  if G.pcSideHint then pcall(G.pcSideHint.SetAlpha,G.pcSideHint,wz and 0 or 1) end
  G.pcSideSec=G.section and G.section()
  local pad=type(G.cfg)=='table' and G.cfg.pad_connected
  if G.pcSideHint then pcall(function() G.pcSideHint:setText(G.android and tonumber(pad)~=1 and 'TAP TO SWITCH' or (G.android and 'X  SWITCH' or 'X / T  SWITCH')) end) end
  G.pcSideShown=s;G.pcSidePad=pad
 end
 -- ===== [lobby] (2026-12-05) LOBBY: the host's match settings on the guests' menus + a disconnect dialog ===================
 -- (_side_work/COORD.md "lobby agent"; PC and Android, LAN and internet play, PC <-> phone)
 -- Who we are in a lobby party (alwaysLoaded.activeParty.members.<i>; memberIndex 0 = the host; players have 64-bit ids,
 -- the bots of the last match 32-bit ones): G.lobbyRole() -> 'solo' | 'host' | 'guest', the players, the host's row, ours.
 -- HOST SETTINGS: the host sends its settings with lan:lobby_set=<payload>; runtime/lab_offline.c (PC) and
 -- tools/android/wzm_android.js (Android) put them into the host's LAN answer (inforesponse, key wzm). A guest asks every 2 s
 -- (lan:lobby_poll, a quiet LAN search: home network, JOIN BY IP and internet play) and reads cfg.lobby_infos
 -- {'<age s>|<hostname>|<payload>'}. Its main menu (MAP / MODE / BOTS / RULES cards and pages, LAN PLAY page) then shows the
 -- host's values read-only ("SET BY THE HOST"); its own saved settings are never written and are back once it leaves.
 -- Payload v1, ':' separated: 1:map:mode:squad:host side (0/1):host side bots:other side bots:difficulty host side:
 --   difficulty other side:BR bots:BR difficulty:13 rules (',' separated, -1 = the mode's own):host xuid
 -- DISCONNECT: a guest whose lobby is gone (the host left / closed it, connection lost; also when the host quits during a
 -- match) gets DISCONNECTED FROM LOBBY + the reason + OK on the main menu (touch, click, A / B); the game's own error popup
 -- for it is replaced. A host gets a short notice when a player leaves. Not when we leave ourselves (LEAVE LOBBY, STOP
 -- HOSTING, joining another game). The last lobby is also kept natively (lan:lobby_mem / cfg.lobby_mem): a new Lua state
 -- after the match still knows it.
 G.LOBBY_V=1
 function G.lobbyNorm(s) local t=tostring(s or ''):gsub('%(.*$','') t=t:gsub('^%s+',''):gsub('%s+$','') return string.lower(t) end
 function G.lobbyX(x) if x==nil then return '' end return (tostring(x):gsub('[^%w%.]','')) end
 function G.lobbyScan()
  local n=0 pcall(function() n=tonumber(Lobby.GetCurrentNumLobbyMembers(0)) or 0 end)
  local humans,me,host={},nil,nil
  local function v(i,f) local ok,r=pcall(function() return LUI.DataSourceInGlobalModel.new('alwaysLoaded.activeParty.members.'..i..'.'..f):GetValue(0) end) if ok then return r end end
  for i=0,math.min(n,18)-1 do
   local xuid=tonumber(v(i,'xuid'))
   if xuid and xuid>=4294967296 then
    local name=tostring(v(i,'gamertag') or ''):gsub('%(.*$','')
    if name~='' and not name:find('xhash',1,true) and name:sub(1,1)~='@' then
     local m={name=name,idx=tonumber(v(i,'memberIndex')),xuid=xuid,me=(v(i,'isMyPlayer')==true)}
     humans[#humans+1]=m
     if m.me then me=m end
     if m.idx==0 then host=m end
    end
   end
  end
  return humans,me,host
 end
 function G.lobbySig(humans) local t={} for _,m in ipairs(humans) do t[#t+1]=G.lobbyX(m.xuid) end table.sort(t) return table.concat(t,',') end
 function G.lobbyRole()
  local humans,me,host=G.lobbyScan()
  -- after a disconnect the game can keep the old member list for minutes (host gone, nobody removed it): until that list
  -- changes it counts as being alone
  if G.lobbyDeadSig and #humans>1 then
   if G.lobbySig(humans)==G.lobbyDeadSig then return 'solo',{me},me,me end
   G.lobbyDeadSig=nil
  end
  if #humans<=1 then return 'solo',humans,host,me end
  if me and host then return (me==host) and 'host' or 'guest',humans,host,me end
  if G.lan and G.lan.hosting and not G.lan.joined then return 'host',humans,host,me end   -- no isMyPlayer: our own LAN state
  return 'guest',humans,host,me
 end
 -- [kick] (2026-12-10) the lobby host's MAX PLAYERS (setting lobby_max_players, 2..12) and KICK (ONLINE page while hosting).
 -- lan:lobby_kick=<slot>:<id> runs the game's own party kick (runtime/lab_offline.c / tools/android/wzm_android.js); the
 -- guest is dropped from the lobby. Players over the limit are removed by the host, the highest slots (the last to join)
 -- first, once the limit has not been changed for 3 s (so stepping it down with < does not remove anyone on the way).
 function G.lobbyMax() local c=type(G.cfg)=='table' and tonumber(G.cfg.lobby_max_players) or 12 return math.max(2,math.min(12,math.floor(c or 12))) end
 function G.lobbyKick(m,why)
  if type(m)~='table' or not tonumber(m.idx) or m.idx<1 or m.me then return false end
  G.lobbyKicked=G.lobbyKicked or {}
  local now=os.time() local k=G.lobbyX(m.xuid)
  local last=G.lobbyKicked[k]
  if last and now-last.t<4 then return false end
  G.lobbyKicked[k]={t=now,name=m.name}
  local id='' pcall(function() id=string.format('%.17g',m.xuid) end)
  G.pending[#G.pending+1]='lan:lobby_kick='..math.floor(m.idx)..':'..id
  G.log[#G.log+1]='log:lobby: kick '..tostring(m.name)..' (slot '..tostring(m.idx)..', '..tostring(why)..')'
  return true
 end
 function G.lobbyWasKicked(nm) for _,e in pairs(G.lobbyKicked or {}) do if e.name==nm and os.time()-e.t<30 then return true end end return false end
 -- the host's settings as sent (from the Lab's local-play selection and the [rules] settings)
 function G.lobbyPayload(hostRow)
  local lab=labSel() if not lab then return '' end
  local a,o=teamBots(lab)
  local br=lab.selectedMap=='mp_mgl_verdansk' and lab.botsVerdansk or lab.botsRebirth
  local rules={} for _,r in ipairs(G.RULES) do local v=G.ruleValue(r) rules[#rules+1]=v and tostring(math.floor(v)) or '-1' end
  local function f(v) return (tostring(v==nil and '' or v):gsub('[^%w_%-%.]','')) end
  return table.concat({G.LOBBY_V,f(lab.selectedMap),f(lab.mpMode),f(lab.squadSize or 2),G.side(),f(a),f(o),
   f(tonumber(lab.botDifficultyAllies) or lab.botDifficulty or 0),f(tonumber(lab.botDifficultyOpponents) or lab.botDifficulty or 0),
   f(type(br)=='number' and br or 31),f(tonumber(lab.brDifficulty) or 4),table.concat(rules,','),G.lobbyX(hostRow and hostRow.xuid),f((tonumber(lab.brResurgence) or 1)~=0 and 1 or 0)},':')
 end
 function G.isMPMapG(ref) for _,m in ipairs(rawget(_G,'ProjectWZMMPMaps') or {}) do if m.ref==ref then return true end end return false end
 function G.lobbyParse(p)
  local t={} for v in (tostring(p)..':'):gmatch('([^:]*):') do t[#t+1]=v end
  if tonumber(t[1])~=1 or #t<13 then return nil end
  local rules={} local i=0
  for v in (t[12]..','):gmatch('([^,]*),') do i=i+1 local r=G.RULES[i] local n=tonumber(v) if r and n and n>=0 then rules[r.key]=n end end
  return {map=t[2],mode=t[3],squad=tonumber(t[4]) or 2,side=(tonumber(t[5])==1) and 1 or 0,a=tonumber(t[6]) or 0,o=tonumber(t[7]) or 0,
   da=tonumber(t[8]) or 0,dop=tonumber(t[9]) or 0,br=tonumber(t[10]) or 31,brd=tonumber(t[11]) or 4,rules=rules,x=t[13] or '',res=tonumber(t[14]) or 1,raw=tostring(p)}
 end
 -- the host's settings as a (read-only) Lab selection for the menus, or nil when we show our own
 function G.lobbyLab()
  local v=G.lobbyView if not v then return nil end
  if not v.lab then
   v.lab={selectedMap=v.map,mpMode=v.mode,squadSize=v.squad,botsAllies=v.a,botsOpponents=v.o,botsMP=math.max(1,v.a+v.o),
    botDifficultyAllies=v.da,botDifficultyOpponents=v.dop,botDifficulty=isMPMap(v.map) and v.dop or math.min(v.brd,3),brDifficulty=v.brd,brResurgence=v.res,botsVerdansk=v.br,botsRebirth=v.br}
  end
  return v.lab
 end
 function G.lobbySide() local v=G.lobbyView if v then return v.side end return G.side() end
 function G.ruleShown(r) local v=G.lobbyView if v then return v.rules[r.key] end return G.ruleValue(r) end
 function G.lobbyHostLabel() local h=G.lobbyViewHost return 'SET BY THE HOST'..((h and h~='') and (' ('..string.upper(h)..')') or '') end
 -- pages that show the settings follow a change of the host's settings (or their end)
 function G.lobbyRefresh(why)
  G.log[#G.log+1]='log:lobby: '..why
  if G.playOverlay and G.playParent and G.playKind then pcall(G.playOpen,G.playParent,G.playKind) end
  if G.lanOverlay then pcall(G.lanRefresh) end
 end
 -- the PC main menu's play cards: header "SET BY THE HOST (NAME)" while they show the host's settings
 function G.lobbyHubRefresh()
  local e=G.pcPlayHdr if not e then return end
  local v=G.lobbyView and G.lobbyHostLabel() or (G.section() and G.secName(G.section())) or 'MULTIPLAYER'
  if v~=G.pcPlayHdrV then G.pcPlayHdrV=v pcall(function() e:setText(v) end) pcall(e.SetRGBFromInt,e,ACCENT) end
 end
 -- we leave on purpose (LEAVE LOBBY, STOP HOSTING, HOST again, joining another game): no dialog, the kept lobby is dropped
 function G.lobbyLeft(why)
  -- (2026-12-05 leave lobby) xstopprivateparty alone left a guest in the host's lobby party and kept the host's lobby open:
  -- STOP HOSTING closes the lobby party (xstopprivatematchlobby: the guests are told at once and get the DISCONNECTED dialog,
  -- the host's list is a fresh solo one); LEAVE LOBBY of a guest leaves it like the game's own leave command (lan:lobby_leave,
  -- lab_offline.c / wzm_android.js: the host is told, its list drops us). HOST / joining another game from a lobby: leave first.
  if why=='lanStop' or why=='lanHost' or why=='lanJoin' then
   local role=G.lobbyNow and G.lobbyNow.role
   if why=='lanStop' and ((G.lan.hosting and not G.lan.joined) or role=='host') then
    local ok,err=pcall(lanExec,'xstopprivatematchlobby') G.log[#G.log+1]='log:lobby: lobby closed (xstopprivatematchlobby '..tostring(ok)..(ok and '' or (' '..tostring(err)))..')'
   end
   G.pending[#G.pending+1]='lan:lobby_leave'   -- native: only acts when we are a guest in a lobby
   G.lobbyDeadSig=nil
   if why=='lanStop' then G.lobbyFixPriv=os.time() end   -- then our own private party must be up again (G.lobbyTick)
  end
  G.lobbyBye=os.time() G.lobbyPrev=false G.lobbyMemSent='' G.pending[#G.pending+1]='lan:lobby_mem=' G.lobbyAnswers=nil
  if G.lobbyView then G.lobbyView=nil pcall(G.lobbyRefresh,'left the lobby ('..tostring(why)..')') end
 end
 for _,f in ipairs({'lanStop','lanJoin','lanHost'}) do local real=G[f] if type(real)=='function' then G[f]=function(...) pcall(G.lobbyLeft,f) return real(...) end end end
 -- the dialog (on top of the current menu, modal: the controller only has OK; touch / click OK, A / B / Start close it)
 function G.lobbyDlgClose(why)
  local d=G.lobbyDlg G.lobbyDlg=nil G.navFocus.lobby=nil
  if d and d.root then pcall(function() d.root:RemoveFromParent() end) end
  if d and why then G.log[#G.log+1]='log:lobby: dialog closed ('..tostring(why)..')' end
 end
 function G.lobbyDlgShow(d)
  local top=topMenu() local parent=top and top.menu
  if not parent then return false end
  if G.lobbyDlg and G.lobbyDlg.root then pcall(function() G.lobbyDlg.root:RemoveFromParent() end) end
  local o=LUI.UIButton.new();o.id='WZMLobbyDialog';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
  G.navItems[o]={}
  rect(o,-1600,-900,3200,1800,0,d.notice and 0.5 or 0.78)
  local h=d.detail and 420 or 380
  rect(o,-480,-200,960,h,DARK,0.98);rect(o,-480,-200,960,6,ACCENT,1)
  colored(text(o,d.title,-440,-168,880,50,44,true),16777215)
  colored(text(o,d.why,-440,-96,880,36,30,true),ACCENT)
  if d.sub then colored(text(o,d.sub,-440,-44,880,28,22,true),GREY) end
  if d.detail then colored(text(o,d.detail,-440,-8,880,26,20,true),GREY) end
  local by=(d.detail and 100) or 80
  button(o,'WZMLobbyOk','OK',-160,by,320,76,true,function() G.lobbyDlgClose('ok') end,32)
  colored(text(o,'A / B  OK',-440,by+86,880,24,18,false),GREY)
  o:registerEventHandler('button_secondary',function() G.lobbyDlgClose('back') return true end)
  parent:addElement(o)
  d.root=o d.top=top.name d.menuEl=parent d.shownAt=os.time() d.t=d.t or os.time()
  G.lobbyDlg=d G.navFocus.lobby='WZMLobbyOk'
  if not d.logged then d.logged=true G.log[#G.log+1]='log:lobby: dialog '..d.title..' - '..d.why..(d.detail and (' ('..d.detail..')') or '') end
  return true
 end
 -- the game's own error popups while we are (or just were) a guest in a lobby: ours instead (out of a match only)
 function G.lobbyGuestCtx()
  if G.lobbyNow and G.lobbyNow.role=='guest' then return true end
  if G.lobbyPrev and G.lobbyPrev.role=='guest' then return true end
  return G.lobbyGuestAt~=nil and os.time()-G.lobbyGuestAt<120
 end
 function G.lobbyErrHook(src,...)
  local ig=false pcall(function() ig=CONDITIONS.InGame() and true or false end)
  local parts={}
  for i=1,select('#',...) do local a=select(i,...)
   if type(a)=='string' and a~='' then
    local s=a pcall(function() local l=Engine.Localize(a) if type(l)=='string' and l~='' then s=l end end)
    parts[#parts+1]=s
   end
  end
  local msg=table.concat(parts,' / '):gsub('[%c]',' ')
  local take=(not ig) and G.lobbyGuestCtx()
  G.log[#G.log+1]='log:lobby: game error popup ('..src..', '..(take and 'replaced' or 'shown')..'): '..msg:sub(1,200)
  if take then G.lobbyErr={t=os.time(),msg=msg} end
  return take
 end
 function G.lobbyHooks()
  local FM=LUI.FlowManager
  if type(FM)=='table' and not rawget(FM,'_wzmLobbyEP') and type(FM.RequestErrorPopup)=='function' then
   local real=FM.RequestErrorPopup rawset(FM,'_wzmLobbyEP',real)
   FM.RequestErrorPopup=function(...) local g=rawget(_G,'ProjectWZMGfx') if g and g.lobbyErrHook then local ok,skip=pcall(g.lobbyErrHook,'RequestErrorPopup',...) if ok and skip then return end end return real(...) end
  end
  local P=LUI.MobileErrorMessagePopupPresenter
  if type(P)=='table' and not rawget(P,'_wzmLobbySM') and type(P.ShowMessage)=='function' then
   local real=P.ShowMessage rawset(P,'_wzmLobbySM',real)
   P.ShowMessage=function(self,...) local g=rawget(_G,'ProjectWZMGfx') if g and g.lobbyErrHook then local ok,skip=pcall(g.lobbyErrHook,'ShowMessage',...) if ok and skip then return end end return real(self,...) end
  end
  -- the dialog takes the controller while it is up (re-applied if a page block replaces G.navRoot / G.navEvent)
  if G.navRoot~=G.lobbyNavRootW then local prev=G.navRoot G.lobbyNavRootW=function(...) local d=G.lobbyDlg if d and d.root then return d.root,'lobby' end return prev(...) end G.navRoot=G.lobbyNavRootW end
  if G.navEvent~=G.lobbyNavEventW then local prev=G.navEvent G.lobbyNavEventW=function(k,...) local d=G.lobbyDlg if d and d.root then if k=='A' or k=='B' or k=='S' then G.lobbyDlgClose('controller '..tostring(k)) end return end return prev(k,...) end G.navEvent=G.lobbyNavEventW end
 end
 -- every tick (G.tick); the work about once a second
 function G.lobbyTick(cfg,name)
  G.lobbyN=(G.lobbyN or 0)+1
  pcall(G.lobbyHooks)
  local ig=false pcall(function() ig=CONDITIONS.InGame() and true or false end)
  local d=G.lobbyDlg
  if d and d.root then
   if ig then G.lobbyDlgClose(nil) G.lobbyDlgWait=d
   elseif d.notice and os.time()-d.t>=8 then G.lobbyDlgClose('timeout')
   else local t=topMenu() if d.top~=name or (t and t.menu and t.menu~=d.menuEl) then G.lobbyDlgShow(d) end end   -- the menu under it changed / was rebuilt: on the new one
  elseif G.lobbyDlgWait and name=='MainMenuMobile' and not ig then local ok,shown=pcall(G.lobbyDlgShow,G.lobbyDlgWait) if ok and shown then G.lobbyDlgWait=nil end end
  -- the game's own error popup (error_popmenu, e.g. NOTICE "Disconnected due to transmission error" / EXIT) after a lobby
  -- we were a guest in: closed, our dialog says it (once a second, out of matches)
  if not ig and G.lobbyN%5==3 and ((d and d.guest) or (G.lobbyDlgWait and G.lobbyDlgWait.guest) or G.lobbyGuestCtx()) then
   local fm=LUI.FlowManager.GetFlowManager(LUI.primaryRoot)
   for _,mi in ipairs(fm and fm.menuInfoStack or {}) do if mi.name=='error_popmenu' then
    local ok=pcall(LUI.FlowManager.RequestLeaveMenuByName,'error_popmenu')
    if not (d and d.guest) then G.lobbyErr={t=os.time(),msg=''} end
    G.log[#G.log+1]='log:lobby: the game\'s error popup (error_popmenu) closed: '..tostring(ok)..', the lobby dialog says it'
    break
   end end
  end
  if G.lobbyN%5~=1 then return end
  -- after LEAVE LOBBY / STOP HOSTING / a disconnect: the player's own private party up again (its member list = just us);
  -- an older build's xstopprivateparty had stopped it, and the menu then kept showing the old lobby
  if G.lobbyFixPriv and os.time()-G.lobbyFixPriv>=1 and type(cfg)=='table' and tonumber(cfg.lobby_act)==0 then
   if tonumber(cfg.lobby_priv)==0 then local ok=pcall(lanExec,'xstartprivateparty') G.log[#G.log+1]='log:lobby: own party started again ('..tostring(ok)..')' end
   G.lobbyFixPriv=nil
  elseif G.lobbyFixPriv and os.time()-G.lobbyFixPriv>10 then G.lobbyFixPriv=nil end
  if ig then G.lobbyMatchAt=os.time() G.lobbySilent=nil if G.lobbyViewAt then G.lobbyViewAt=os.time() end return end   -- (the match may have a Lua state of its own: nothing is decided there)
  -- [lobbykeep] (2026-12-13, user: "make online lobbys not disband after match completion or if the host goes back to the
  -- lobby") back from a match the menus have a new Lua state, and G.lan.hosting was gone: the ONLINE page offered HOST
  -- again, START MATCH took the offline start (which re-creates the party) and the internet list dropped the game. The
  -- native side keeps "we host" (lan:lobby_hosting); while the game's lobby party is still up and ours, we still host.
  if not G.lkRestored and type(cfg)=='table' then
   G.lkRestored=true
   if tonumber(cfg.lobby_hosting)==1 and not (G.lan and G.lan.hosting) then
    if tonumber(cfg.lobby_act)==1 and tonumber(cfg.lobby_host)==1 then
     G.lan.hosting=true G.lan.kept=true G.lan.joined=nil G.lan.status='HOSTING. OTHER PLAYERS CAN STILL JOIN.'
     G.log[#G.log+1]='log:lobby: still hosting after the match (the lobby is kept)'
    else
     G.pending[#G.pending+1]='lan:lobby_hosting=0'
     G.log[#G.log+1]='log:lobby: the hosted lobby is gone (party active '..tostring(cfg.lobby_act)..', ours '..tostring(cfg.lobby_host)..')'
    end
   end
  end
  -- first evaluation in this Lua state: the lobby we were in, kept natively
  if G.lobbyPrev==nil then
   G.lobbyPrev=false
   local m=type(cfg)=='table' and tostring(cfg.lobby_mem or '') or ''
   local f={} for v in (m..'|'):gmatch('([^|]*)|') do f[#f+1]=v end
   local r,h,x,names=f[1],f[2] or '',f[3] or '',f[4] or ''
   if r=='dead' then   -- a disconnect just before (the game's error popup for it resets the whole Lua): its old list and its dialog
    G.lobbyDeadHost=h G.lobbyDeadSig=x~='' and x or nil
    if names~='' then G.lobbyDlgWait={title='DISCONNECTED FROM LOBBY',why=names,sub='YOU ARE PLAYING ON YOUR OWN AGAIN, WITH YOUR OWN MATCH SETTINGS.',guest=true,t=os.time()} end
    G.log[#G.log+1]='log:lobby: kept from before: '..m
   elseif r=='guest' or r=='host' then
    G.lobbyPrev={role=r,host=h,x=x,names={}} for nm in (names..','):gmatch('([^,]*),') do if nm~='' then G.lobbyPrev.names[nm]=true end end
    -- most likely back from a match (its own Lua state): the drops counted since, and the host gets 40 s to answer again
    G.lobbyDrops=tonumber(f[5]) G.lobbyMatchAt=os.time()
    if r=='guest' and f[6]=='1' then G.lobbyAnswers=true G.lobbyViewAt=os.time() end
    G.log[#G.log+1]='log:lobby: kept from before: '..m
   end
   G.lobbyMemSent=m
  end
  local role,humans,host,me=G.lobbyRole()
  G.lobbyNow={role=role,n=#humans,host=host and host.name or nil}
  if role=='host' and name=='MainMenuMobile' and os.time()-(G.lobbyMaxAt or 0)>=3 then   -- [kick] over the limit: the last to join go
   local over=#humans-G.lobbyMax()
   if over>0 then
    local gs={} for _,m in ipairs(humans) do if not m.me and m~=host and (tonumber(m.idx) or 0)>0 then gs[#gs+1]=m end end
    table.sort(gs,function(x,y) return (x.idx or 0)>(y.idx or 0) end)
    for i=1,math.min(over,#gs) do G.lobbyKick(gs[i],'over the limit of '..G.lobbyMax()) end
   end
  end
  if role=='guest' then G.lobbyGuestAt=os.time() end
  -- HOST: our settings for the guests (also while alone, so a guest has them with its first ask)
  local hosting=(role=='host') or (role=='solo' and G.lan and G.lan.hosting and not G.lan.joined)
  local pay=''
  if hosting then local ok,p=pcall(G.lobbyPayload,host or me) if ok then pay=p elseif G.lobbyPayErr~=tostring(p) then G.lobbyPayErr=tostring(p) G.log[#G.log+1]='log:lobby: settings error '..tostring(p) end end
  if pay~=(G.lobbySent or '') then G.lobbySent=pay G.pending[#G.pending+1]='lan:lobby_set='..pay end
  -- GUEST: ask the host, show its settings
  if role=='guest' then
   if G.lobbyN%10==1 and not G.lanOverlay and not G.laRoot then G.pending[#G.pending+1]='lan:lobby_poll' end
   local hx=host and G.lobbyX(host.xuid) or nil
   local hn=host and G.lobbyNorm(host.name) or nil
   local best
   for _,e in ipairs(type(cfg)=='table' and type(cfg.lobby_infos)=='table' and cfg.lobby_infos or {}) do
    local age,hname,p=tostring(e):match('^(%d+)|(.*)|([^|]*)$')
    local v=p and G.lobbyParse(p)
    if v and tonumber(age)<=8 and ((hx and v.x~='' and v.x==hx) or (hn and hn~='' and G.lobbyNorm(hname)==hn)) then best=v end
   end
   if best then
    G.lobbyViewAt=os.time() G.lobbyAnswers=true
    if not G.lobbyView or G.lobbyView.raw~=best.raw then G.lobbyView=best G.lobbyViewHost=host and host.name pcall(G.lobbyRefresh,'host settings '..best.raw) end
   elseif G.lobbyView and os.time()-(G.lobbyViewAt or 0)>15 then G.lobbyView=nil pcall(G.lobbyRefresh,'host settings no longer coming') end
   -- (2026-12-07, DEV ERROR 6144) the BR sub-mode dvar #x37611a2790a0bf7fe (Resurgence) picks the omnvar tables the game
   -- registers for the match (0x13197b4: omnvars/mp/gametypes/br/omnvars_base + <gametype> + <gametype>_<submode>); the
   -- host sends their CRC and a guest with another set stops at 0x20db0c8 with DEV ERROR 6144 while it loads. The host's
   -- start sets the dvar; a guest kept whatever its own last start left, so it is set here from the host's settings.
   if G.lobbyView then
    local v=G.lobbyView
    local want=(not G.isMPMapG(v.map) and (tonumber(v.res) or 1)~=0 and (rawget(_G,'ProjectWZMBRResurgence') or {})[v.map]) or ''
    if want~=G.lobbySubSet or G.lobbyN%50==1 then
     local ok=false
     for k,f in pairs(Dvar or {}) do if tostring(k):find('e3cb005036e0c0f',1,true) then ok=pcall(f,'#x37611a2790a0bf7fe',want) break end end
     if want~=G.lobbySubSet then G.log[#G.log+1]='log:lobby: br sub-mode set to the host\'s: '..(want=='' and '(none)' or want)..(ok and '' or ' (dvar setter missing)') end
     G.lobbySubSet=want
    end
    -- (2026-12-07, guest could not loot) the host's BR start also sets the loot tables (defaultLua: item definitions
    -- #x3e38e16d9fbf3fc43 and zone table #x3add02e4fff48882f); a guest never runs that start, so its game had no BR loot
    -- tables for the match. Set the same two here from the host's map (BR maps only; nothing changes for MP).
    if not G.isMPMapG(v.map) and (v.map=='mp_mgl_escape4' or v.map=='mp_mgl_verdansk') then
     local zones='mp/loot/br/'..(v.map=='mp_mgl_verdansk' and 'horizontal' or 'resurgence_mgl')..'/loot_table_zones.csv'
     if zones~=G.lobbyLootSet or G.lobbyN%50==1 then
      local ok=false
      for k,f in pairs(Dvar or {}) do if tostring(k):find('e3cb005036e0c0f',1,true) then
       ok=pcall(f,'#x3e38e16d9fbf3fc43','mp/loot/br/horizontal/loot_item_defs.csv') and pcall(f,'#x3add02e4fff48882f',zones) break end end
      if zones~=G.lobbyLootSet then G.log[#G.log+1]='log:lobby: br loot tables set to the host\'s: '..zones..(ok and '' or ' (dvar setter missing)') end
      G.lobbyLootSet=zones
     end
    end
   end
   -- the host answered before and has stopped (judged on the main menu only; 40 s for it to come back after a match)
   if G.lobbyViewAt and name~='MainMenuMobile' then G.lobbyViewAt=os.time() end
   if G.lobbyViewAt and os.time()-G.lobbyViewAt>((G.lobbyMatchAt and os.time()-G.lobbyMatchAt<60) and 40 or 10) then G.lobbySilent=true end
  elseif G.lobbyView then G.lobbyView=nil pcall(G.lobbyRefresh,'not a guest any more') end
  -- DISCONNECT: decided on the main menu only, a change must hold for 2 s (party updates come in pieces)
  local names={} local list={} for _,m in ipairs(humans) do names[m.name]=true list[#list+1]=m.name end table.sort(list)
  local prev=G.lobbyPrev
  local bye=G.lobbyBye and os.time()-G.lobbyBye<20
  -- after a match the players come back to the lobby one by one: nothing is decided for 12 s (the lobby of before is
  -- kept), unless the game reported an error
  -- (the host closing its lobby: lobby error 15 at once, cfg.lobby_drop_why 2015, decided without waiting)
  local closed=type(cfg)=='table' and tonumber(cfg.lobby_drop_why)==2015 and G.lobbyDrops~=nil and (tonumber(cfg.lobby_drops) or 0)>G.lobbyDrops
  if G.lobbyMatchAt and os.time()-G.lobbyMatchAt<12 and not (G.lobbyErr and os.time()-G.lobbyErr.t<180) and not closed then G.lobbyPend=nil return end
  -- not on the main menu (a menu rebuilt after the game reset its Lua, ...): a changed lobby is decided there, keep the old one
  if name~='MainMenuMobile' and prev and not bye and prev.role~=role then G.lobbyPend=nil return end
  if name=='MainMenuMobile' and prev and not bye then
   local ev=nil
   -- a guest: the party is gone, or the game dropped us (party left with an error / lobby error, cfg.lobby_drops) while
   -- the host no longer answers (or never did: an older host), or the host stopped answering (the game keeps the member
   -- list of a dead lobby for minutes)
   local drops=type(cfg)=='table' and tonumber(cfg.lobby_drops) or 0
   local dropNew=G.lobbyDrops~=nil and drops>G.lobbyDrops
   if prev.role=='guest' and (role~='guest' or G.lobbySilent or closed or (dropNew and not (G.lobbyAnswers and G.lobbyViewAt and os.time()-G.lobbyViewAt<=4))) then
    local err=G.lobbyErr and os.time()-G.lobbyErr.t<180 and G.lobbyErr
    local hn=(prev.host~='' and (' ('..string.upper(prev.host)..')') or '')
    ev={title='DISCONNECTED FROM LOBBY',why=(closed or (role~='guest' and not err and not dropNew)) and ('THE HOST'..hn..' LEFT THE LOBBY') or ('LOST THE CONNECTION TO THE HOST'..hn),
     sub='YOU ARE PLAYING ON YOUR OWN AGAIN, WITH YOUR OWN MATCH SETTINGS.',detail=err and err.msg~='' and string.upper(err.msg):sub(1,90) or nil,guest=true}
   elseif prev.role=='host' then
    local gone={} for nm in pairs(prev.names) do if not names[nm] and not (me and nm==me.name) and not G.lobbyWasKicked(nm) then gone[#gone+1]=string.upper(nm) end end
    table.sort(gone)
    if #gone>0 then ev={title='PLAYER LEFT',why=table.concat(gone,', ')..' LEFT THE LOBBY',sub=(role=='host') and nil or 'YOUR LOBBY IS STILL OPEN FOR OTHERS TO JOIN.',notice=true} end
   end
   if ev then
    local key=ev.title..ev.why
    if G.lobbyPend~=key then G.lobbyPend=key return end   -- wait one more second: still so?
    G.lobbyPend=nil G.lobbyErr=nil
    if ev.guest then   -- home: out of the dead party, our own settings again, the old member list counts as alone
     G.log[#G.log+1]='log:lobby: disconnected (role '..role..', silent '..tostring(G.lobbySilent)..', drops '..tostring(G.lobbyDrops)..' -> '..drops..', why '..tostring(cfg.lobby_drop_why)..')'
     G.lobbyDeadHost=prev.host
     if role=='guest' then G.lobbyDeadSig=G.lobbySig(humans) G.pending[#G.pending+1]='lan:lobby_leave' end
     G.lobbyFixPriv=os.time()
     G.lan.joined=nil G.lan.hosting=false G.lobbyView=nil G.lobbyViewAt=nil G.lobbyAnswers=nil G.lobbySilent=nil
     pcall(G.lobbyRefresh,'disconnected')
     role='solo'
    end
    pcall(G.lobbyDlgShow,ev)
   else G.lobbyPend=nil end
  else G.lobbyPend=nil end
  G.lobbyDrops=type(cfg)=='table' and tonumber(cfg.lobby_drops) or G.lobbyDrops
  if role~='guest' then G.lobbySilent=nil G.lobbyViewAt=nil G.lobbyAnswers=nil end
  G.lobbyPrev=(role~='solo') and {role=role,host=host and host.name or '',x=host and G.lobbyX(host.xuid) or '',names=names} or false
  local mem
  local dw=(G.lobbyDlg and G.lobbyDlg.guest and G.lobbyDlg.why) or (G.lobbyDlgWait and G.lobbyDlgWait.guest and G.lobbyDlgWait.why) or ''
  if G.lobbyDeadSig or dw~='' then mem='dead|'..((G.lobbyDeadHost or ''):gsub('[|,]',' '))..'|'..(G.lobbyDeadSig or '')..'|'..dw:gsub('|',' ') else
  mem=(role~='solo') and (role..'|'..((host and host.name or ''):gsub('[|,]',' '))..'|'..(host and G.lobbyX(host.xuid) or '')..'|'..(table.concat(list,','):gsub('|',' '))..'|'..tostring(G.lobbyDrops or 0)..'|'..(G.lobbyAnswers and '1' or '0')) or '' end
  if mem~=G.lobbyMemSent then G.lobbyMemSent=mem G.pending[#G.pending+1]='lan:lobby_mem='..mem end
  -- [gueststats] (2026-12-10) a guest's own operator, skins and loadouts in the host's match: joining switches the game to
  -- the online profile (dvar onlinegame 1 -> stats source 0), which is never loaded offline, so a guest had no player data
  -- in the match and the host's server gave it the defaults. As a guest the stats source is kept on the offline profile
  -- (native lan:lobby_guest_stats, the game's per-controller source override); back to normal when not a guest. The
  -- switch is only changed out of matches (a match keeps what it started with).
  -- Back to normal only after 30 s as a non-guest: when the host starts a Battle Royale match its lobby is rebuilt
  -- for the bots and the guest's member list briefly stops showing a host, so the role read 'solo' ~10 s before the
  -- match loaded and the switch went back to normal just in time to cost the guest its skins (A15 log 2026-12-10,
  -- "lobby: not a guest any more" at the host's start).
  -- (2026-12-11, user: "the host sometimes can't choose a loadout either") the host too: a hosted match does not always
  -- run the offline start that puts onlinegame to 0, and then the host's own match read the empty online profile as well.
  -- So while hosting a lobby (with or without guests yet) the source is kept on the offline profile too.
  if not ig then local gs=(role=='guest' or role=='host' or (G.lan and G.lan.hosting and not G.lan.joined)) and '1' or '0'
   if gs=='1' then G.gsOffAt=nil elseif G.gsSent=='1' then
    local now=os.time() G.gsOffAt=G.gsOffAt or now
    if now-G.gsOffAt<30 then gs='1' end
   end
   if gs~=G.gsSent then G.gsSent=gs G.gsOffAt=nil G.pending[#G.pending+1]='lan:lobby_guest_stats='..gs
    G.log[#G.log+1]='log:lobby: stats source '..(gs=='1' and 'kept on the offline profile ('..role..')' or 'normal') end end
 end
 -- the equipped operator's torso picture: <skin portrait>_portrait -> _torso (e.g. jup_ui_operator_uniform_01_skin_torso), else the operator's own
 function G.pcTorsoName()
  local O=rawget(_G,'OPERATOR') if not O then return nil end
  local ok,ref=pcall(O.GetEquippedOperatorRef,0,G.side and G.side() or 0) if not ok or type(ref)~='string' or ref=='' then return nil end
  G.pcOpData=G.pcOpData or {}
  local op=G.pcOpData[ref]
  if not op then local ok2,all=pcall(O.GetAllOperatorsDataTable,0) for _,o in ipairs(ok2 and all or {}) do if o.ref==ref then op=o end end G.pcOpData[ref]=op end
  if not op then return nil end
  local sref pcall(function() sref=O.GetEquippedItemForLootType(0,ref,8) end)
  local ok3,sk=pcall(O.GetSkinsTableForOperator,op)
  for _,s in ipairs(ok3 and sk or {}) do
   if (s.ref==sref or tostring(s.lootIndex)==tostring(sref)) and type(s.lootImage)=='string' and s.lootImage:find('_portrait$') then return (s.lootImage:gsub('_portrait$','_torso')) end
  end
  return op.torsoImage
 end
 -- Android: the PC main menu only while a controller is connected. When it goes away, our pages close, the PC hub is
 -- removed and the mobile hub gets its widgets back (alpha as found, touch input on).
 function G.pcUnhub()
  for _,f in ipairs({'pkClose','loClose','gsClose','opClose','bkClose','laClose'}) do if G[f] then pcall(G[f]) end end
  local menu,o=G.pcFor,G.pcRoot
  G.pcRoot=nil;G.pcFor=nil;G.navFocus.hub=nil
  if o then pcall(function() o:RemoveFromParent() end) end
  local L=menu and menu.MobileMainHubLayout
  if L then
   local P=L.MobilePlayPanel
   local ws={P,L.MobileMainHubBottomLeftMenuStack,L.HeaderRight,L.HeaderLeft,L.TopoSeasonHeader,L.MatchSummaryBtn,L.SeasonGlow,L.Glow,L.MatchmakingBanner,menu.MobileEventCountdownPanel}
   for i=1,10 do local w=ws[i]   -- (not ipairs: a missing widget would end the list)
    if w and w._wzmNoIn then
     w._wzmNoIn=nil
     for _,f in ipairs({'SetHandleMouseTree','SetHandleTouchTree'}) do if w[f] then pcall(w[f],w,true) end end
     G.nfUnpin(w,'pchub',w._wzmA0)
     w._wzmA0=nil
    end
   end
   if menu.PleaseWait then G.nfUnpin(menu.PleaseWait,'pchub') end
  end
  G.log[#G.log+1]='log:pc main menu off (menu style mobile)'
 end
 -- the mobile hub's widgets under the PC hub (all of them: a missing one must not end the list, which ipairs did)
 function G.pcHubHide(menu)
  local L=menu and menu.MobileMainHubLayout
  if not L then return end
  local ws={L.MobilePlayPanel,L.MobileMainHubBottomLeftMenuStack,L.HeaderRight,L.HeaderLeft,L.TopoSeasonHeader,L.MatchSummaryBtn,L.SeasonGlow,L.Glow,L.MatchmakingBanner,menu.MobileEventCountdownPanel,menu.PleaseWait}
  for i=1,11 do if ws[i] then hideKeep(ws[i]) end end
 end
 -- START MATCH with the real start phases (2026-12-05, replaces the 5 s countdown of the same morning): pressing START
 -- MATCH (main menu, or the LAN PLAY page while hosting; click / tap, A on it, Start) runs the start at once. While it
 -- runs, the button is grey with CANCEL on it and a small line with what the game is doing and the time since the
 -- press, like the game's own matchmaking banner: PREPARING LOBBY 0:01 -> CREATING MATCH 0:02 -> LOADING MAP: MEAT 0:04.
 -- The phases come from the Lab's local-play state (defaultLua.lua, ProjectWZMMatchStart: phase, started, cancel).
 -- CANCEL (pressed again, or B on the main menu) calls its cancel() and gives the yellow START MATCH back. Once the map
 -- really loads (MP_COMMON.StartPrivateMatch called: started) it can't be stopped any more and CANCEL is dimmed. A LAN
 -- host's start (G.lanStart) can't be stopped at all (the guests are told at once): STARTING MATCH, then LOADING MAP.
 -- A start that fails, stalls (no new phase for 60 s, 120 s while the map loads) or goes back to idle on the main menu
 -- gives START MATCH back (log line). Opening another page or leaving the main menu cancels a start that can still be
 -- cancelled, so a match never starts later out of nowhere. In someone else's lobby START MATCH is grey with WAITING FOR
 -- HOST and does nothing (touch, click, A, Start); it is also taken out of the controller's list. The state lives in
 -- G.sc / G.scWait and the buttons are drawn from it every tick (a rebuilt page shows it too). Windows and Android alike.
 G.SC_GREY=7105644    -- 0x6C6C6C: the button while a start runs
 G.SC_WAIT=4737096    -- 0x484848: the button while waiting for the host
 G.scN=G.scN or 0     -- G.tick counter (5 a second on both platforms)
 -- seconds since the press: os.time (wall clock, whole seconds; it also runs on while loading the map holds the ticks
 -- back), the tick count if os.time is missing. There is no millisecond clock in this Lua (Engine.GetMilliseconds is
 -- missing, CoD.GetUTCMilliseconds is 0 offline, os.clock is CPU time on Android).
 local function scNow() local ok,t=pcall(os.time) if ok and type(t)=='number' then return t end end
 function G.scElapsed(sc)
  local t=scNow()
  if t and sc.t0 then return math.max(0,t-sc.t0) end
  return math.floor((G.scN-sc.n0)/5)
 end
 local function scClock(s) s=math.floor(s or 0) return string.format('%d:%02d',math.floor(s/60),s%60) end
 local function scMS() local ms=rawget(_G,'ProjectWZMMatchStart') if type(ms)=='table' then return ms end end
 local function scLanMap() local m=(rawget(_G,'ProjectWZMMPMaps') or {})[G.lan.map or 1] return m and m.name end
 -- in someone else's lobby? More than one player (the bots of the last match stay in the member list with 32-bit ids)
 -- and we are not the host (our LAN state, or the party's member 0 is us). -> true, the host's name
 function G.scGuest()
  -- the lobby agent's helper when it is there: 'solo' | 'host' | 'guest', humans, host name
  if G.lobbyRole then local ok,role,_,hn=pcall(G.lobbyRole) if ok and (role=='solo' or role=='host' or role=='guest') then return role=='guest',type(hn)=='table' and hn.name and string.upper(tostring(hn.name)) or (type(hn)=='string' and string.upper(hn)) or nil end end
  local host,members=G.lanState()
  if host or (members or 1)<=1 then return false end
  local players,hostName,meHost=0,nil,false
  for i=0,math.min(members,18)-1 do
   local x,idx,mine,nm
   pcall(function()
    local p='alwaysLoaded.activeParty.members.'..i..'.'
    x=tonumber(LUI.DataSourceInGlobalModel.new(p..'xuid'):GetValue(0))
    idx=tonumber(LUI.DataSourceInGlobalModel.new(p..'memberIndex'):GetValue(0))
    mine=LUI.DataSourceInGlobalModel.new(p..'isMyPlayer'):GetValue(0)
    nm=LUI.DataSourceInGlobalModel.new(p..'gamertag'):GetValue(0)
   end)
   if x and x>=4294967296 then
    players=players+1
    if idx==0 then
     if mine==true then meHost=true end
     nm=tostring(nm or ''):gsub('%(.*$','')
     if nm~='' and not nm:find('xhash',1,true) and nm:sub(1,1)~='@' then hostName=string.upper(nm) end
    end
   end
  end
  if players<=1 or meHost then return false end
  return true,hostName
 end
 -- Android: the launcher page (the Lua page G.lnRoot, or the start page of wzm_android.js) is open
 function G.scLnOpen() local c=G.cfg return type(c)=='table' and tonumber(c.launcher_page)==1 and tonumber(c.launcher_done)~=1 end
 -- the parts of a button() (its fill and its text) for scDraw
 function G.scEl(b) local f=b and b:getFirstChild() local t=f and f:getNextSibling() if f and t then return {f=f,t=t} end end
 -- one START MATCH button's look: yellow START MATCH, grey CANCEL with the phase and the time, or WAITING FOR HOST
 local function scLook(kind)
  local sc=G.sc
  if sc and sc.kind==kind then return G.SC_GREY,'CANCEL',sc.canCancel and 16777215 or 9211020,sc.label..'  '..scClock(G.scElapsed(sc)),14540253 end
  if kind=='hub' and G.scWait then return G.SC_WAIT,'WAITING FOR HOST',11184810,G.scWaitHost and ('HOST: '..G.scWaitHost) or 'THE HOST STARTS THE MATCH',9211020 end
 end
 local function scDraw(el,kind,sub)
  if not el then return end
  local fill,big,bigC,line,lineC=scLook(kind)
  local sig=tostring(fill)..'|'..tostring(big)..'|'..tostring(bigC)..'|'..tostring(line)
  if el.sig==sig then return end
  el.sig=sig
  pcall(el.f.SetRGBFromInt,el.f,fill or ACCENT)
  pcall(el.t.SetRGBFromInt,el.t,bigC or DARK)
  if el.s then
   pcall(function() el.t:setText(big or 'START MATCH') end)
   pcall(function() el.s:setText(line or sub or '') end)
   pcall(el.s.SetRGBFromInt,el.s,lineC or 4210752)
  else pcall(function() el.t:setText(big and (big..'   |   '..line) or 'START MATCH') end) end
 end
 function G.scRedraw()
  if G.pcStartEl and G.pcRoot then scDraw(G.pcStartEl,'hub','OFFLINE  |  WITH BOTS') end
  if G.lanStartEl then scDraw(G.lanStartEl,'lan') end   -- (also while lanOpen builds the page, before G.lanOverlay is set)
 end
 local function scEnd(sc,what,why)
  if G.sc==sc then G.sc=nil end
  if what=='finished' and sc.fin then what='screen left' end   -- 'finished' was logged when the map began to load
  G.log[#G.log+1]='log:start '..what..' ('..sc.kind..', '..tostring(why)..', after '..scClock(G.scElapsed(sc))..')'
  G.scRedraw()
 end
 -- CANCEL: stops the Lab's start while it still can (before StartPrivateMatch). true = stopped, START MATCH is back
 function G.scCancel(why)
  local sc=G.sc if not sc then return false end
  local ms=scMS()
  if sc.canCancel and not sc.lan and ms and ms.started then sc.canCancel=false end
  if not sc.canCancel then
   if not sc.toldLate then sc.toldLate=true;G.log[#G.log+1]='log:start cancel not possible any more ('..tostring(why)..', '..sc.label..')' end
   return false
  end
  local ok,r=false,false
  if ms and ms.cancel then ok,r=pcall(ms.cancel) end
  scEnd(sc,'cancelled',tostring(why)..((ok and r) and '' or ', nothing left to stop'))
  return true
 end
 -- which input pressed it (for the log): the controller letters come through G.navEvent
 do local prev=G.navEvent
  function G.navEvent(k) G.scVia='controller '..tostring(k) local ok,err=pcall(prev,k) G.scVia=nil if not ok then error(err,0) end end
 end
 -- START MATCH pressed. kind: 'hub' (main menu) or 'lan' (LAN PLAY page); root: the page; act: the start itself
 function G.scPress(kind,root,act)
  local via=G.scVia or 'touch / click'
  if G.scLastN and G.scN-G.scLastN<3 then return end   -- one press seen twice (button_action + button_action_disable, Android touch)
  G.scLastN=G.scN
  if kind=='hub' and G.scWait then
   if not G.scWaitTold then G.scWaitTold=true;G.log[#G.log+1]='log:start pressed while waiting for the host: ignored ('..via..')' end
   return
  end
  if kind=='hub' and G.android and (G.lnRoot or G.scLnOpen() or G.scN-(G.scLnN or -99)<10) then
   G.log[#G.log+1]='log:start pressed while the launcher page is open or just closed: ignored ('..via..')' return
  end
  local sc=G.sc
  if sc then if sc.kind==kind then G.scCancel('pressed again, '..via) end return end
  local host=G.lanState()
  -- (2026-12-07) hosting with a Battle Royale map: startNow runs the normal (Lab) start, so follow its phases and map
  -- name like a local start (before: "LOADING MAP: HARDHAT" from the multiplayer LAN list)
  local hbr=false
  if kind=='hub' and G.lan.hosting and host then
   local hl=rawget(_G,'ProjectWZMLocalCustomization') hbr=true
   if type(hl)=='table' then for _,m in ipairs(rawget(_G,'ProjectWZMMPMaps') or {}) do if m.ref==hl.selectedMap then hbr=false end end end
  end
  local lan=kind=='lan' or ((G.lan.hosting and host and not hbr) and true or false)
  sc={kind=kind,root=root,lan=lan,t0=scNow(),n0=G.scN,tLabel=0,canCancel=not lan,label=lan and 'STARTING MATCH' or 'PREPARING LOBBY'}
  if not lan then sc.map=(G.playSummary()) end
  local ms=scMS()
  if not lan and ms and ms.phase and ms.phase~='idle' then   -- a start runs already (e.g. stuck): show that one, start nothing
   G.sc=sc;sc.ph=nil
   G.log[#G.log+1]='log:start begun ('..kind..', a start runs already: phase '..tostring(ms.phase)..', via '..via..')'
   G.scRedraw() return
  end
  G.sc=sc
  G.log[#G.log+1]='log:start begun ('..kind..', '..(lan and 'lan host' or 'local')..', via '..via..')'
  local ok,r=pcall(act)
  if G.sc~=sc then return end
  if not ok then scEnd(sc,'failed','error '..tostring(r)) return end
  if r=='guest' then scEnd(sc,'failed','in someone else\'s lobby, the host starts the match') return end
  if lan then
   sc.map=scLanMap()
   if tostring(G.lan.status or ''):find('^COULD NOT START') then scEnd(sc,'failed',G.lan.status) return end
  else
   ms=scMS()
   if not ms or ms.phase=='idle' then scEnd(sc,'failed','the game did not begin the start: selection not valid or map not installed') return end
  end
  G.scRedraw()
 end
 -- the controller list of the main menu without START MATCH while waiting for the host (and with it again after)
 function G.scNav()
  local root=G.pcRoot if not root then return end
  G.scNavRoot=root
  local l=G.navItems[root] if not l then return end
  if G.scWait then
   for i=#l,1,-1 do if l[i].id=='WZMPcStart' then table.remove(l,i) end end
   if G.navFocus.hub==nil or G.navFocus.hub=='WZMPcStart' then G.navFocus.hub='WZMPcLan' end   -- (ONLINE, just above)
  elseif G.pcStartAct then G.navAdd(root,'WZMPcStart',-930,280,480,110,G.pcStartAct) end
 end
 -- every tick (G.tick): the guest look, then the running start's phase / time, and its end
 function G.scTick()
  G.scN=G.scN+1
  if G.android and (G.lnRoot or G.scLnOpen()) then G.scLnN=G.scN end
  -- in someone else's lobby? (about once a second while the PC main menu is up)
  if G.pcRoot and G.scN%5==0 then
   local ok,w,h=pcall(G.scGuest)
   if ok then
    w=(w and G.topName=='MainMenuMobile') and true or false
    if w~=(G.scWait==true) then G.log[#G.log+1]='log:start waiting for host '..(w and ('on (host '..tostring(h or '?')..')') or 'off') end
    if w~=(G.scWait==true) or h~=G.scWaitHost then G.scWait=w or nil;G.scWaitHost=w and h or nil;G.scWaitTold=nil;G.scNav() end
   end
  elseif not G.pcRoot and G.scWait then G.scWait=nil;G.scWaitHost=nil;G.log[#G.log+1]='log:start waiting for host off (main menu gone)' end
  if G.pcRoot and G.scNavRoot~=G.pcRoot then G.scNav() end
  local sc=G.sc
  if sc then
   local inMatch=false pcall(function() inMatch=CONDITIONS.InGame() and true or false end)
   if inMatch then scEnd(sc,'finished','in the match') G.scRedraw() return end
   -- the phase and whether it can still be cancelled
   local label,can=sc.label,sc.canCancel
   if sc.lan then
    label=G.scElapsed(sc)>=2 and ('LOADING MAP: '..tostring(sc.map or '?')) or 'STARTING MATCH';can=false
    -- (G.lanStart calls StartPrivateMatch 1.5 s after the press)
    if G.scElapsed(sc)>=2 and not sc.fin then sc.fin=true;G.log[#G.log+1]='log:start finished ('..sc.kind..', lan host, map loading handed to the game)' end
   else
    local ms=scMS() local ph=ms and ms.phase or 'idle'
    -- (the match itself runs in another Lua state: back on the main menu the Lab's state is idle again, or still
    -- loading with sawGame set until its next tick)
    if ms and (ms.sawGame or (ph=='idle' and sc.sawStarted)) then scEnd(sc,'finished','back from the match') return end
    if ph=='error' then pcall(ms.cancel) scEnd(sc,'failed','error '..tostring(ms.error)) return end
    if ph=='idle' then scEnd(sc,'failed','the start went back to idle on the main menu') return end
    if ms.started then sc.sawStarted=true end
    local key=ph..(ms.started and ' (map loading)' or '')
    if key~=sc.ph then sc.ph=key;G.log[#G.log+1]='log:start phase '..key end
    -- the map really loads now: the game takes over (the match runs in another Lua state, this one may not tick again)
    if ms.started and not sc.fin then sc.fin=true;G.log[#G.log+1]='log:start finished ('..sc.kind..', map loading handed to the game, after '..scClock(G.scElapsed(sc))..')' end
    -- hosting: the system-link lobby; create / start: the match lobby; loading: rules, bots and map set, the game's
    -- StartPrivateMatch 1.75 s later (until then CANCEL still works), then the map loads
    if ms.started then label='LOADING MAP: '..tostring(sc.map or '?');can=false
    elseif ph=='hosting' then label='PREPARING LOBBY'
    elseif ph=='loading' then label='LOADING MAP: '..tostring(sc.map or '?')
    else label='CREATING MATCH' end
   end
   if label~=sc.label then sc.label=label;sc.tLabel=G.scElapsed(sc) end
   sc.canCancel=can
   -- still where it began?
   local away=nil
   if sc.kind=='hub' then
    if G.topName~='MainMenuMobile' then away='main menu left ('..tostring(G.topName)..')'
    elseif not G.pcRoot then away='pc main menu gone'
    elseif G.overlay or G.lanOverlay or G.playOverlay or G.laRoot or G.opRoot or G.bkRoot or G.loRoot or G.pkRoot or G.gsRoot then away='another page opened'
    elseif G.android and G.lnRoot then away='launcher page open' end   -- Android: the launcher page (G.lnTick) over the main menu
    if not away and G.pcRoot~=sc.root then sc.root=G.pcRoot;G.log[#G.log+1]='log:start: main menu rebuilt, the start goes on' end
   elseif not G.lanOverlay or G.lanTop~=G.topName then away='lan page closed' end
   if away then
    if not (can and G.scCancel(away)) then scEnd(sc,'finished',away..(can and '' or ', the match start goes on')) end
    return
   end
   -- stalled? (no new phase for 60 s; 120 s while the map loads with the main menu still up)
   local limit=can and 60 or 120
   if G.scElapsed(sc)-(sc.tLabel or 0)>=limit then
    local ms=scMS()
    if can and ms and ms.cancel then pcall(ms.cancel)
    elseif ms and ms.started and ms.phase=='loading' and not ms.sawGame then ms.phase='idle';ms.started=nil end   -- no match came: START MATCH works again
    scEnd(sc,'failed','no progress for '..limit..' s in '..label) return
   end
  end
  G.scRedraw()
 end
 function G.pcHub(top)
  local menu=top and top.menu; local L=menu and menu.MobileMainHubLayout
  if not L then return end
  local P=L.MobilePlayPanel
  G.pcHubHide(menu)
  if G.pcFor==menu and G.pcRoot then
   -- the background picture (ui/menu_bg.rgba in the game texture loading_mp_generic_bg) or the 3D scene
   if G.pcBg then local a=(type(G.cfg)=='table' and tonumber(G.cfg.menu_bg)==1 and tonumber(G.cfg.menu_bg_scene)==0) and 1 or 0 if G.pcBgA~=a then G.pcBgA=a;pcall(G.pcBg.SetAlpha,G.pcBg,a);if G.pcTorso then pcall(G.pcTorso.SetAlpha,G.pcTorso,a) end end end
   -- the equipped operator in front of the picture (its skin's torso cut-out), checked about once a second
   G.pcTorsoT=(G.pcTorsoT or 0)+1
   if G.pcTorso and G.pcBgA==1 and G.pcTorsoT%5==0 then local m=G.pcTorsoName() if m and m~=G.pcTorsoM then G.pcTorsoM=m;pcall(function() G.pcTorso:setImage(RegisterMaterial(m)) end) end end
   local s1,s2,s3=G.playSummary()
   for k,v in pairs({map=s1,mode=s2,bots=s3,rules=G.rulesSummary()}) do local t=G.playText[k] if t and G['pcLast_'..k]~=v then G['pcLast_'..k]=v;t:setText(v) end end
   local lab=(G.lobbyLab and G.lobbyLab()) or labSel() local ref=lab and lab.selectedMap   -- [lobby] a guest: the host's map
   if ref and ref~=G.pcMapRef and G.pcMapImgHolder then
    G.pcMapRef=ref
    local c=G.pcMapImgHolder:getFirstChild() while c do local nx=c:getNextSibling() pcall(function()c:RemoveFromParent()end) c=nx end
    mapImage(G.pcMapImgHolder,ref,-930,-380,480,170)
   end
   if G.pcNameText and type(G.pname)=='string' and G.pname~='' and G.pname~=G.pcNameLast then G.pcNameLast=G.pname;G.pcNameText:setText(string.upper(G.pname)) end
   pcall(G.pcLobbyUpdate)
   if G.lobbyHubRefresh then pcall(G.lobbyHubRefresh) end   -- [lobby]
   do local sl=G.section() and ('WZM  |  '..G.secName(G.section())..'  >') or 'WZM  |  SELECT GAME  >'   -- [section]
      if G.pcSecText and sl~=G.pcSecLast then G.pcSecLast=sl;pcall(function() G.pcSecText:setText(sl) end) end
      local b=type(G.cfg)=='table' and tonumber(G.cfg.boot_id)
      if b and not G.secAsked and tonumber(G.cfg.lab_section_boot)~=b and not (G.overlay or G.lanOverlay or G.playOverlay or G.opRoot or G.bkRoot or G.laRoot or G.loRoot or G.lnRoot)
         and not (G.lobbyLab and G.lobbyLab()) then G.secAsked=true;G.playOpen(menu,'section') end end
   if G.pcSideShown~=G.side() or G.pcSidePad~=(type(G.cfg)=='table' and G.cfg.pad_connected) or G.pcSideSec~=(G.section and G.section()) then pcall(G.pcSideUpdate) end   -- [side]
   return
  end
  G.pcFor=menu
  local trigger=P and P.MobileGameModeSelected
  local play=P and P.MobilePlayButton
  local nav=findId(L.MobileMainHubBottomLeftMenuStack,'tabNavigator')
  local gear=nav and findId(nav,'tab3',3)
  local settings=findId(L.HeaderRight,'SettingsButton')
  local o=LUI.UIElement.new();o.id='WZMPcHub';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
  -- full-screen background picture (hidden while [ui] menu_bg=0); the OPERATORS page hides it with the hub
  do local e=LUI.UIImage.new();e:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
     pcall(function() e:setImage(RegisterMaterial('loading_mp_generic_bg')) end)
     G.pcBgA=(type(G.cfg)=='table' and tonumber(G.cfg.menu_bg)==1 and tonumber(G.cfg.menu_bg_scene)==0) and 1 or 0;e:SetAlpha(G.pcBgA);o:addElement(e);G.pcBg=e
     -- the 3D operator is behind the picture: the equipped skin's torso cut-out stands in front of it instead
     local t=LUI.UIImage.new();t:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,-380*_1080p,420*_1080p,-450*_1080p,540*_1080p)
     G.pcTorsoM=G.pcTorsoName();if G.pcTorsoM then pcall(function() t:setImage(RegisterMaterial(G.pcTorsoM)) end) end
     t:SetAlpha(G.pcBgA);o:addElement(t);G.pcTorso=t end
  -- top bar
  rect(o,-1200,-540,2400,86,DARK,0.88);rect(o,-1200,-456,2400,4,15000660,1)
  G.pcSecText=colored(text(o,'WZM',-930,-515,560,36,30,true),ACCENT);G.pcSecLast=nil   -- [section] the side; click / tap: the start screen again
  hit(o,'WZMPcSection',-930,-536,420,80,function()G.playOpen(menu,'section')end)
  local tabs={{'PLAY',nil},{'WEAPONS',function()G.loWant=true;press(gear)end},{'OPERATORS',function()G.opOpen(menu)end},{'BARRACKS',function()G.bkOpen(menu)end}}
  -- tabs centred on the screen
  local tw=0 for _,t in ipairs(tabs) do tw=tw+34+#t[1]*16 end tw=tw+18*(#tabs-1)
  local x=-math.floor(tw/2)
  for i,t in ipairs(tabs) do
   local w=34+#t[1]*16
   local tx=text(o,t[1],x,-514,w,34,28);colored(tx,i==1 and 16777215 or GREY)
   if i==1 then rect(o,x+10,-462,w-20,5,ACCENT,1) end
   if t[2] then hit(o,'WZMPcTab'..i,x,-536,w,80,t[2]) end
   x=x+w+18
  end
  G.pcTabActs={false,tabs[2][2],tabs[3][2],tabs[4][2]}   -- LB / RB switch these (G.pcSwitch)
  local name=(type(G.pname)=='string' and G.pname~='') and G.pname or ''
  if name=='' then pcall(function() local g=tostring(Lobby.GetLobbyHostGamertag(0) or '') if not g:find('xhash',1,true) and g:sub(1,1)~='@' then name=g:gsub('%(.*$','') end end) end
  -- the player's name on the right of the top bar
  G.pcNameText=text(o,string.upper(name),530,-514,400,34,26);G.pcNameLast=name
  -- SETTINGS / PC SETTINGS: bottom left, under START MATCH
  rect(o,-930,400,236,70,PANEL,0.92);text(o,'SETTINGS',-930,418,236,32,26)
  hit(o,'WZMPcSettings',-930,400,236,70,function()press(settings)end)
  rect(o,-686,400,236,70,PANEL,0.92);text(o,G.android and 'GRAPHICS' or 'PC SETTINGS',-686,410,236,30,24);colored(text(o,G.android and '' or 'F10',-686,440,236,22,17),GREY)
  hit(o,'WZMPcGraphics',-686,400,236,70,function()G.open(menu)end)
  -- play list (left): MAP (with the map picture), MODE, BOTS, then LAN PLAY and GEAR UP
  G.pcPlayHdr=colored(text(o,'MULTIPLAYER',-930,-418,480,30,26,true),ACCENT);G.pcPlayHdrV=nil   -- [lobby] 'SET BY THE HOST' for guests
  local m1,m2,m3=G.playSummary()
  rect(o,-930,-380,480,170,PANEL,0.95)   -- behind the map picture (shown until it is in)
  G.pcMapImgHolder=LUI.UIElement.new();G.pcMapImgHolder:SetAnchorsAndPosition(0,0,0,0,0,0,0,0);o:addElement(G.pcMapImgHolder)
  G.pcMapRef=nil
  rect(o,-930,-262,480,52,0,0.7);rect(o,-930,-380,6,170,ACCENT,1)
  colored(text(o,'MAP',-905,-372,200,24,18,true),14540253)
  G.playText.map=text(o,m1,-905,-256,440,44,40,true)
  hit(o,'WZMPcMap',-930,-380,480,170,function()G.playOpen(menu,'map')end)
  rect(o,-930,-200,480,80,PANEL,0.92)
  colored(text(o,'MODE',-905,-192,200,22,18,true),GREY)
  G.playText.mode=text(o,m2,-905,-166,440,36,30,true)
  hit(o,'WZMPcModeSel',-930,-200,480,80,function()G.playOpen(menu,'mode')end)
  rect(o,-930,-110,480,80,PANEL,0.92)
  colored(text(o,'BOTS',-905,-102,200,22,18,true),GREY)
  G.playText.bots=text(o,m3,-905,-74,440,32,24,true)
  hit(o,'WZMPcBots',-930,-110,480,80,function()G.playOpen(menu,'bots')end)
  rect(o,-930,-20,480,80,PANEL,0.92)
  colored(text(o,'RULES',-905,-12,200,22,18,true),GREY)
  G.playText.rules=text(o,G.rulesSummary(),-905,14,440,30,24,true)
  hit(o,'WZMPcRules',-930,-20,480,80,function()G.playOpen(menu,'rules')end)
  rect(o,-930,70,480,80,PANEL,0.92)
  text(o,'GEAR UP',-905,78,440,36,30,true);colored(text(o,'LOADOUTS, WEAPONS AND OPERATORS',-905,118,440,22,17,true),GREY)
  hit(o,'WZMPcGear',-930,70,480,80,function()press(gear)end)
  -- ONLINE (bottom left, above START MATCH): HOST or JOIN BY IP, home network or internet
  rect(o,-930,190,480,80,PANEL,0.92);rect(o,-930,190,6,80,ACCENT,1)
  text(o,'ONLINE',-905,198,440,36,30,true);colored(text(o,'HOST, OR JOIN A GAME BY IP ADDRESS',-905,238,440,22,17,true),GREY)
  hit(o,'WZMPcLan',-930,190,480,80,function()G.la.mode='ask';G.la.status=nil;G.laOpen(menu)end)
  -- start (bottom left): a local match, or the LAN match while hosting; a player in someone else's lobby waits for the host
  -- (2026-12-05) pressing it runs startNow at once and shows the start's phase and time (G.scPress, CANCEL); in someone
  -- else's lobby it is grey with WAITING FOR HOST and does nothing (G.scWait)
  G.pcStartEl={f=rect(o,-930,280,480,110,ACCENT,1),t=colored(text(o,'START MATCH',-930,298,480,50,46),DARK),s=colored(text(o,'OFFLINE  |  WITH BOTS',-930,352,480,26,20),4210752)}
  local function startNow()
   local host,members=G.lanState()
   -- (2026-12-07) hosting with a Battle Royale map (Rebirth / Verdansk) selected: the LAN start below only knows the
   -- multiplayer maps, so it kept the last MP map index and loaded e.g. Hardhat TDM while the guests were told Rebirth
   -- (Z Flip 7 log: "lan: start mp_mgl_hardhat war" after "host settings ... mp_mgl_escape4", then the game died while
   -- loading). The Lab's own start handles BR and starts on the existing lobby when guests are in it (lan-lobby-start).
   local hlab=rawget(_G,'ProjectWZMLocalCustomization')
   local hmp=false
   if type(hlab)=='table' then for _,m in ipairs(rawget(_G,'ProjectWZMMPMaps') or {}) do if m.ref==hlab.selectedMap then hmp=true end end end
   if G.lan.hosting and host and not hmp then
    G.log[#G.log+1]='log:online: host start with '..tostring(type(hlab)=='table' and hlab.selectedMap)..' (battle royale): the normal match start, on the hosted lobby'
    press(play)
   elseif G.lan.hosting and host and G.lan.kept and G.lobbyNow and G.lobbyNow.role=='host' then
    -- [lobbykeep] the lobby kept from the last match, with guests: the Lab's start on that lobby (lan-lobby-start), as
    -- before (G.lanStart's StartPrivateMatch did not load the map on a lobby that has had a match: LOADING MAP forever)
    G.log[#G.log+1]='log:online: host start on the lobby kept from the last match (with guests)'
    press(play)
   elseif G.lan.hosting and host then
    -- [lobbykeep] alone in the lobby kept from the last match: host it again first (what HOST does), then the LAN start
    if G.lan.kept then G.lan.kept=nil G.log[#G.log+1]='log:online: host start alone on the lobby kept from the last match: hosting it again first' pcall(G.lanHost) end
    local lab=rawget(_G,'ProjectWZMLocalCustomization')
    G.lanFrom(lab,rawget(_G,'ProjectWZMMPMaps'),rawget(_G,'ProjectWZMMPModes'))
    if type(lab)=='table' then
     local a,o=tonumber(lab.botsAllies),tonumber(lab.botsOpponents)
     if a and o then G.lan.allies=a;G.lan.opp=o;G.lan.bots=a+o   -- per team (0 + 0 = no bots)
     else G.lan.allies=nil;G.lan.opp=nil;G.lan.bots=type(lab.botsMP)=='number' and lab.botsMP or 0 end
    end
    G.lanStart()
   elseif G.scGuest() then
    G.log[#G.log+1]='log:online: start pressed in a joined lobby (hosting '..tostring(G.lan.hosting)..', joined '..tostring(G.lan.joined)..', members '..tostring(members)..'), the host starts the match'
    return 'guest'
   else press(play) end
  end
  G.pcStartAct=function() G.scPress('hub',o,startNow) end
  hit(o,'WZMPcStart',-930,280,480,110,G.pcStartAct)
  -- [side] SIDE card (top right): SPECGRU | KORTAC, click / tap a half, X on the controller, T on the keyboard
  G.pcSideLbl=colored(text(o,'YOUR SIDE',480,-422,250,28,24,true),ACCENT)
  G.pcSideHint=colored(text(o,'',650,-420,280,26,18,true),GREY)
  G.pcSideEl={}
  for s=0,1 do
   local x=480+s*227
   local f=rect(o,x,-390,223,66,PANEL,0.95)
   local t=text(o,G.SIDES[s],x,-374,223,36,30)
   G.pcSideEl[s]={f=f,t=t}
   local ss=s hit(o,'WZMPcSide'..s,x,-390,223,66,function() if G.section and G.section()=='wz' then return end if G.side()~=ss then G.sideSet(ss) end end)
  end
  G.pcSideShown=nil
  G.pcLobbyHolder=LUI.UIElement.new();G.pcLobbyHolder:SetAnchorsAndPosition(0,0,0,0,0,0,0,0);o:addElement(G.pcLobbyHolder);G.pcLobbySig=nil
  pcall(G.pcLobbyUpdate,true)
  G.pcRoot=o;G.pcEver=true;menu:addElement(o)
  G.log[#G.log+1]='log:pc main menu built (gear '..tostring(gear~=nil)..', settings '..tostring(settings~=nil)..', play '..tostring(play~=nil)..', mode '..tostring(trigger~=nil)..')'
 end
 -- LAN party guards (joining a lobby rebuilds the main menu):
 -- 1. the main menu's boot fences (sign-in, online services, ...) stay off: the Lab removes FenceGroups.MainMenuMobile at
 --    start, but the join brought it back and its online-services fence waited for ever ("Signing into online platform").
 -- 2. after the join the party UI root (MAIN_MENU) stays marked dirty because the automatic navigation fails part way,
 --    so the whole menu was rebuilt every frame (flicker, ~8 fps). Clear it once it has stayed dirty with the main menu
 --    already up.
 function G.lanGuards()
  -- only once our main menu has been up (the boot runs these fences to build the main menu in the first place)
  if not G.pcEver then return end
  local fg=rawget(_G,'FenceGroups')
  if type(fg)=='table' then
   if rawget(fg,'MainMenuMobile')~=nil then rawset(fg,'MainMenuMobile',nil);G.log[#G.log+1]='log:lan: main menu boot fences removed again' end
   if not getmetatable(fg) then setmetatable(fg,{__newindex=function(t,k,v) if k=='MainMenuMobile' then return end rawset(t,k,v) end}) end
  end
  local fm=LUI.FlowManager.GetFlowManager(LUI.primaryRoot)
  if fm and fm.isPartyUIRootDirty and not fm.isGameModeUIRootDirty and rawget(_G,'PartyUIRoot') then
   local root;pcall(function() root=LUI.DataSourceInGlobalModel.new('frontEnd.lobby.partyUIRoot'):GetValue(0) end)
   local onMain=false
   for _,mi in ipairs(fm.menuInfoStack or {}) do if mi.name=='MainMenuMobile' then onMain=true end end
   if root==PartyUIRoot.MAIN_MENU and onMain then
    G.dirtyTicks=(G.dirtyTicks or 0)+1
    if G.dirtyTicks>=3 then fm.isPartyUIRootDirty=false;G.dirtyTicks=0;G.log[#G.log+1]='log:lan: stuck party menu navigation cleared' end
   else G.dirtyTicks=0 end
  else G.dirtyTicks=0 end
 end
 -- In-match HUD ([game] hud_style, default console): the build still has the game's console HUD (LUI.MPHUD / BRHUD:
 -- minimap, compass, weapon + ammo, perks, health bar ...; its widgets load on demand). LUI.HudManager.CreateHud picks the
 -- touch HUD (MobileVirtualGamepad) while CONDITIONS.IsTouchEnabled() is true, so CreateHud is wrapped to see "no touch"
 -- only while it builds the HUD (menus keep touch / mouse input), and the HUD of a match is rebuilt once.
 -- Battle Royale with [game] hud_style=console: the game has no console BR HUD (LUI.BRHUD), so the mobile BR HUD is laid
 -- out like the console one instead: minimap top left (zone timer under it), match status (squads / players / kills)
 -- next to it, the squad list under the minimap, the kill feed lower left, own health / plates bottom left; compass,
 -- weapon / ammo / equipment stay where they are. The microphone and pause touch buttons are hidden (Esc / Start pause).
 -- Positions are in 1080p units from the top left; re-applied whenever the game moves a widget back.
 -- {widget, left, top (of the shrunk widget; nil = stays where it is), scale}
 G.BR_LAYOUT={{'BRMinimapWrapper',18,14,0.75},{'BRMatchStatusInfoWrapper',330,18,0.8},{'MissionTrackerWrapper',330,58,0.8},
  {'TeamHealthBarContainerWrapper',14,330,0.8},{'ObituaryWrapper',14,610,0.8},{'ArmorHealthWrapper',18,1046,0.7},
  {'CompassWrapper',nil,nil,0.8},{'EquipmentAreaWrapper',nil,nil,0.85},{'AmmoCounterWrapper',nil,nil,0.85}}
 G.BR_HIDE={'MicrophoneButtonWrapper','PauseButtonWrapper'}
 function G.brHudLayout(root)
  local fs=root and root.static and root.static.fullscreen
  if not fs then local function f(e,id,d) if d>3 then return end if tostring(e.id)==id then return e end local c=e:getFirstChild() while c do local r=f(c,id,d+1) if r then return r end c=c:getNextSibling() end end fs=root and f(root,'fullscreen',0) end
  if not fs then return false end
  local kids={} local c=fs:getFirstChild() while c do kids[tostring(c.id)]=kids[tostring(c.id)] or c c=c:getNextSibling() end
  if not kids.BRMinimapWrapper then return false end   -- not the BR HUD
  local ok,_,_,RW,RH=pcall(function() return LUI.primaryRoot:getRect() end)
  if not ok or not RH or RH<=0 then return false end
  local k=RH/1080;local vw=RW/k
  for _,p in ipairs(G.BR_LAYOUT) do local e=kids[p[1]]
   if e then
    local sc=p[4] or 1
    if e._wzmScale~=sc and e.SetScale then pcall(e.SetScale,e,sc-1);e._wzmScale=sc end   -- SetScale(d): 1+d, around the centre
    if p[2] then
     local ok2,x1,y1,x2,y2=pcall(function() return e:getRect() end)   -- getRect is the unscaled box
     if ok2 and x1 then
      local w,h=(x2-x1)/k,(y2-y1)/k
      local wl,wt=p[2]+w*sc/2-w/2,p[3]+h*sc/2-h/2   -- box position that puts the shrunk widget's corner at (left, top)
      if math.abs(x1/k-wl)>2 or math.abs(y1/k-wt)>2 then
       local l,t=wl-vw/2,wt-540
       pcall(function() e:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,l*_1080p,(l+w)*_1080p,t*_1080p,(t+h)*_1080p) end)
      end
     end
    end
   end
  end
  for _,id in ipairs(G.BR_HIDE) do local e=kids[id] if e then G.nfHide(e,'brhud') end end
  return true
 end
 function G.hudTick(cfg)
  local want=not (type(cfg)=='table' and cfg.hud_style=='mobile')
  local HM=LUI.HudManager; if not HM or not HM.CreateHud then return end
  if not rawget(HM,'_wzmCreate') then
   local orig=HM.CreateHud;rawset(HM,'_wzmCreate',orig)
   HM.CreateHud=function(...)
    local G2=rawget(_G,'ProjectWZMGfx')
    if not (G2 and G2.hudConsole) or not CONDITIONS or not CONDITIONS.IsTouchEnabled then return orig(...) end
    local t=CONDITIONS.IsTouchEnabled;CONDITIONS.IsTouchEnabled=function() return false end
    local r={pcall(orig,...)};CONDITIONS.IsTouchEnabled=t
    if not r[1] then   -- no console HUD for this mode (e.g. BR: LUI.BRHUD missing): the touch HUD instead
     -- (2026-12-13) but "currentWeapon" nil (HUD.lua:85) only means the player is not in yet (a guest joining a host's
     -- match got there every time): the touch HUD for now, and hudTick tries the console HUD again (G.hudSoon)
     if tostring(r[2]):find('currentWeapon',1,true) then G2.hudSoon=tostring(r[2]) else G2.hudNoConsole=tostring(r[2]) end
     return orig(...)
    end
    return select(2,unpack(r))
   end
  end
  G.hudConsole=want
  local inGame=false;pcall(function() inGame=CONDITIONS.InGame() and true or false end)
  if not inGame then G.hudBuilt=nil;G.hudSoonN=nil;return end
  if want then pcall(function() local hm=HM.GetInstance() local r=hm and (hm.activeHud or hm.activeHUD) if r and tostring(r.id)=='MobileVirtualGamepad' then if G.brHudLayout(r) and not G.brLayoutLogged then G.brLayoutLogged=true;G.log[#G.log+1]='log:in-match hud: BR console layout applied' end end end) end
  -- rebuild once per match (and when the setting changes): the match built its HUD before this ran
  -- (only once the player is in: during loadout selection the console HUD fails, HUD.lua "currentWeapon" nil; wait for
  -- no menu on top for about a second)
  if G.topName~=nil then G.hudCalm=0 return end
  G.hudCalm=(G.hudCalm or 0)+1
  if G.hudCalm<5 then return end
  local hm;pcall(function() hm=HM.GetInstance() end)
  -- [hudtouch] (2026-12-14) the touch HUD (hud_style mobile, the Android default) is the one the game builds itself: no
  -- rebuild unless the console HUD was used before in this session. The rebuild ran while the player was not in yet
  -- (Rebirth helicopter): CreateHud failed (HUD.lua:85 "currentWeapon" nil) 21 times within 5 s, hudTick gave up with
  -- the HUD closed, and the player had no HUD and a black screen after the drop (Galaxy S21 FE without a controller).
  if want then G.hudWasConsole=true elseif hm and not G.hudWasConsole and G.hudBuilt==nil then G.hudBuilt=tostring(want)..tostring(hm) end
  if G.hudNoConsole then G.log[#G.log+1]='log:in-match hud: no console HUD here, touch HUD kept ('..G.hudNoConsole..')';G.hudNoConsole=nil;G.hudBuilt=tostring(want)..tostring(hm or '') end
  if hm and G.hudBuilt~=tostring(want)..tostring(hm) then
   G.hudSoon=nil
   local ok,err=pcall(function() hm:CloseHud();hm:CreateHud() end)
   if ok and G.hudSoon then   -- touch HUD for now: try again about once a second until the player is in (up to ~2 min)
    G.hudSoon=nil G.hudCalm=0 G.hudSoonN=(G.hudSoonN or 0)+1
    if G.hudSoonN==1 then G.log[#G.log+1]='log:in-match hud: player not in yet, console HUD again in a moment' end
    if G.hudSoonN<120 then return end
   end
   if ok then G.hudBuilt=tostring(want)..tostring(hm)
   else G.hudFails=(G.hudFails or 0)+1;if G.hudFails>20 then G.hudBuilt=tostring(want)..tostring(hm) end end
   if ok or G.hudFails==1 or G.hudFails==21 then G.log[#G.log+1]='log:in-match hud '..(want and 'console' or 'touch')..(ok and '' or (' failed: '..tostring(err))) end
  end
 end
 -- PC-style Gunsmith ([game] menu_style=pc): the mobile Gunsmith (MobileGunsmithTabsMenu, ATTACHMENTS tab) and its
 -- attachment picker (MobileAttachmentSelect) keep running underneath for the 3D weapon, the stats and the equip logic;
 -- their touch widgets are hidden and a PC-like list is drawn instead: the attachment slots as a column on the left
 -- (category + equipped attachment), the picker as a scrolling list on the right. Everything works with the d-pad
 -- (A select / equip, B back, X remove all, Y stats, RB appearance) and with the mouse. The game's own console Gunsmith
 -- can't be used: it needs the console frontend's weapon scene (progress-2026-11-30-console-menus.md).
 do
  local ACC,DRK,PNL,GRY,WHT=15000660,723466,1579290,10066329,16777215
  local function F() return FONTS.GetFont(FONTS.PrimaryBold.File) end
  local function R(p,x,y,w,h,c,a) local e=LUI.UIImage.new();e:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,x*_1080p,(x+w)*_1080p,y*_1080p,(y+h)*_1080p);e:SetRGBFromInt(c);e:SetAlpha(a or 1);p:addElement(e);return e end
  local function T(p,v,x,y,w,h,s,left,c) local e=LUI.UIText.new();e:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,x*_1080p,(x+w)*_1080p,y*_1080p,(y+h)*_1080p);e:SetFont(F());e:SetFontSize(s*_1080p);e:SetAlignment(left and LUI.Alignment.Left or LUI.Alignment.Center);e:setText(v);if c then e:SetRGBFromInt(c) end;p:addElement(e);return e end
  local function H(p,id,x,y,w,h,act) local e=LUI.UIButton.new();e.id=id;e:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,x*_1080p,(x+w)*_1080p,y*_1080p,(y+h)*_1080p)
   e:registerEventHandler('button_action',function()act();return true end);e:registerEventHandler('button_action_disable',function()act();return true end)
   p:addElement(e);G.navAdd(p,id,x,y,w,h,act);return e end
  local function find(e,id,d) d=d or 0 if not e or d>14 then return nil end if tostring(e.id)==id then return e end local c=e:getFirstChild() while c do local r=find(c,id,d+1) if r then return r end c=c:getNextSibling() end end
  local function txt(e) if not e then return '' end local ok,v=pcall(function() return e:getText() end) v=ok and v or '' v=tostring(v or '') if v:find('xhash',1,true) or v:sub(1,1)=='@' then return '' end return v end
  local function press(w) if w then pcall(function() w:processEvent({name='button_action',controller=0,target=w}) end) end end
  local function hide(w)
   if not w then return end
   G.nfHide(w,'gs')
   if not w._wzmGsHid then w._wzmGsHid=true
    for _,f in ipairs({'SetHandleMouseTree','SetHandleTouchTree','SetHandleMouse'}) do if w[f] then pcall(w[f],w,false) end end
    if w.SetFocusable then pcall(w.SetFocusable,w,false) end
   end
  end
  local function unhide(w)
   if not w or not w._wzmGsHid then return end
   w._wzmGsHid=nil;if w._wzmPin=='gs' then G.nfUnpin(w,'gs',1) else pcall(w.SetAlpha,w,1) end
   for _,f in ipairs({'SetHandleMouseTree','SetHandleTouchTree','SetHandleMouse'}) do if w[f] then pcall(w[f],w,true) end end
  end
  -- a tap at an element's centre through the runtime (the game's tabs only take touch)
  local function tap(e)
   local ok,x1,y1,x2,y2=pcall(function() return e:getRect() end)
   local rok,_,_,RW,RH=pcall(function() return LUI.primaryRoot:getRect() end)
   if ok and rok and x1 and RW and RW>0 then G.pending[#G.pending+1]=string.format('set:pad_touch=tap,%.4f,%.4f',(x1+x2)/2/RW,(y1+y2)/2/RH) end
  end
  local function setT(e,v) if e and e._wzmT~=v then e._wzmT=v;pcall(function() e:setText(v) end) end end
  local function setC(e,c) if e and e._wzmC~=c then e._wzmC=c;pcall(function() e:SetRGBFromInt(c) end) end end
  local function loc(n) local ok,s=pcall(LocalizeString,n) s=ok and tostring(s or '') or '' if s=='' or s:find('xhash',1,true) then return '?' end return s end
  local function IMG(p,x,y,w,h) local e=LUI.UIImage.new();e:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,x*_1080p,(x+w)*_1080p,y*_1080p,(y+h)*_1080p);e:SetAlpha(0);p:addElement(e);return e end
  local function setI(e,mat)
   if not e or e._wzmImg==mat then return end
   e._wzmImg=mat
   local ok=type(mat)=='string' and mat~='' and mat~='ui_shared_transparent' and pcall(function() e:setImage(RegisterMaterial(mat)) end)
   pcall(e.SetAlpha,e,ok and 1 or 0)
  end
  -- attachment icons of the weapon on the Gunsmith (the menu's scopedData.attachmentData): category -> NAME -> icon
  local function gsIcons(menu)
   local r={}
   pcall(function()
    for _,m in ipairs(LUI.FlowManager.GetFlowManager(LUI.primaryRoot).menuInfoStack or {}) do
     if m.menu==menu and type(m.scopedData)=='table' then
      local sd=m.scopedData
      local w=sd.attachmentData[tostring(sd.currentWeaponRef)..'_mp']
      local refs={} r._refs=refs r._lo=sd.loadoutIndex r._slot=sd.weaponSlot
      for cat,list in pairs(w and w.attachments or {}) do
       local t={} r[cat]=t
       for _,a in ipairs(list) do local nm=G['gsName_'..tostring(a.ref)] or loc(a.name) G['gsName_'..tostring(a.ref)]=nm t[string.upper(nm)]=a.image
        refs[tostring(a.ref)]={cat=cat,name=string.upper(nm),image=a.image} end
      end
     end
    end
   end)
   return r
  end
  function G.gsClose() local o=G.gsRoot;G.gsRoot=nil;G.gsFor=nil;G.gsKind=nil;G.gsEquip=nil;if o then pcall(function() o:RemoveFromParent() end) end end
  -- the Gunsmith's own header: a bar with the title and two tabs, ATTACHMENTS (the slot page) and CUSTOMIZE (camos), like
  -- the main menu's tab bar (tap a tab, or LB / RB). The game's title and back arrow underneath are hidden.
  local GSTABS={'ATTACHMENTS','CUSTOMIZE','BLUEPRINTS'}
  local function gsTitle(menu)
   local ref,nm
   pcall(function() for _,m in ipairs(LUI.FlowManager.GetFlowManager(LUI.primaryRoot).menuInfoStack or {}) do if m.menu==menu and type(m.scopedData)=='table' then ref=m.scopedData.currentWeaponRef end end end)
   if type(ref)=='string' then local ok,v=pcall(WEAPON.GetName,ref) if ok then local ok2,l=pcall(LocalizeString,v) v=(ok2 and type(l)=='string' and l~='') and l or v end v=tostring(v or '') if v~='' and not v:find('xhash',1,true) then nm=v end end
   return string.upper((nm or 'WEAPON')..'  GUNSMITH')
  end
  local function gsHideTitle(menu)
   local l={}
   local function w(e,d) if not e or d>8 then return end local ok,v=pcall(function() return e:getText() end)
    if ok and type(v)=='string' and v:upper():find('GUNSMITH',1,true) and not tostring(e.id):find('WZM',1,true) then hide(e);l[#l+1]=e end
    local c=e:getFirstChild() while c do if not tostring(c.id):find('WZM',1,true) then w(c,d+1) end c=c:getNextSibling() end end
   w(menu,0)
   local b=find(menu,'MobileBackButton',4) if b then hide(b);l[#l+1]=b end
   -- the whole title bar of the menu (back arrow + title), a direct child of the menu
   local c=menu:getFirstChild() while c do if tostring(c.id)=='MenuTitle' then hide(c);l[#l+1]=c end c=c:getNextSibling() end
   G.gsTitleEls=l
  end
  -- the game's own APPEARANCE page needs its title and back arrow again
  local function gsShowTitle() for _,e in ipairs(G.gsTitleEls or {}) do unhide(e) end G.gsTitleEls=nil end
  local function gsHeader(o,menu,cur)
   R(o,-1200,-540,2400,86,DRK,0.95);R(o,-1200,-456,2400,4,15000660,1)
   T(o,gsTitle(menu),-930,-515,560,36,30,true,ACC)
   local tw=0 for _,t in ipairs(GSTABS) do tw=tw+34+#t*16 end tw=tw+18*(#GSTABS-1)
   local x=-math.floor(tw/2)
   for i,t in ipairs(GSTABS) do
    local w=34+#t*16
    T(o,t,x,-514,w,34,28,false,i==cur and WHT or GRY)
    if i==cur then R(o,x+10,-462,w-20,5,ACC,1)
    else local n=i H(o,'WZMGsTab'..i,x,-536,w,80,function() G.gsSetTab(({'att','cust','bp'})[n]) end) end
    x=x+w+18
   end
   T(o,'LB / RB  TABS',560,-510,370,30,20,false,GRY)
   gsHideTitle(menu)
  end
  function G.gsSetTab(t)
   if G.gsTab==t then return end
   G.gsTab=t;G.gsTabSet=true
   local m=G.gsFor G.gsClose() if m then G.gsFor=nil end
  end
  -- CUSTOMIZE: the weapon's camos in our own lists (categories on the left, the category's camos on the right), from the
  -- same data the game's camo pages use (WEAPON.GetCamoDefsForWeaponChallenge: WEAPON MASTERY = the weapon's own and the
  -- completionist camos, then every camo category). A / tap equips through WEAPON.SetEquippedCamo on the loadout's weapon
  -- (what the game's SELECT CAMO does; the equipment store saves it) and the 3D weapon shows it at once. X removes the
  -- camo, Y opens the game's own APPEARANCE page (stickers, charms, gun screens).
  local CROWS,KROWS=13,12
  local function gsCamoData(menu)
   local sd
   pcall(function() for _,m in ipairs(LUI.FlowManager.GetFlowManager(LUI.primaryRoot).menuInfoStack or {}) do if m.menu==menu and type(m.scopedData)=='table' then sd=m.scopedData end end end)
   if not sd or type(sd.currentWeaponRef)~='string' then return nil end
   local w=sd.currentWeaponRef
   local ok,d=pcall(WEAPON.GetCamoDefsForWeaponChallenge,0,w)
   if not ok or type(d)~='table' then return nil end
   local cats={}
   local function add(name,list) if type(list)=='table' and #list>0 then cats[#cats+1]={name=name,list=list} end end
   local wn=gsTitle(menu):gsub('%s+GUNSMITH$','')
   add(wn..' CAMOS',d.uniqueTable);add('COMPLETIONIST',d.completionistTable)
   -- the categories' display names, as the game's CAMO CATEGORIES page builds them
   local names={}
   local ok3,all=pcall(GUNSMITH.GetAllCamoCategoriesData,d.categoryTable,d.camoTable,d.unlockedCategoryTable,d.unlockedCamoTable)
   if ok3 and type(all)=='table' then for _,e in ipairs(all) do if type(e)=='table' and type(e.ref)=='string' then
    local ok4,l=pcall(LocalizeString,e.name) if ok4 and type(l)=='string' and l~='' and not l:find('xhash',1,true) and l:sub(1,1)~='@' then names[e.ref]=l end end end end
   for _,c in ipairs(d.categoryTable or {}) do
    local ref,nm
    for _,v in pairs(c) do if type(v)=='string' and type(d.camoTable)=='table' and d.camoTable[v] then ref=v end end
    for _,v in pairs(c) do if v~=ref and type(v)~='userdata' and type(v)~='table' and type(v)~='boolean' and type(v)~='number' then
     local ok2,l=pcall(LocalizeString,v) if ok2 and type(l)=='string' and l~='' and not l:find('xhash',1,true) and l:sub(1,1)~='@' then nm=l end end end
    if ref then add(string.upper(names[ref] or nm or (ref:gsub('_',' '))),d.camoTable[ref]) end
   end
   return {w=w,lo=sd.loadoutIndex,slot=sd.weaponSlot,cats=cats}
  end
  local function gsWs(cd) local ws pcall(function() ws=LOADOUT.GetLoadoutPlayerData(0,cd.lo).weaponSetups[cd.slot] end) return ws end
  local function camoName(ref) local k='gcName_'..tostring(ref) local n=G[k] if not n then local ok,v=pcall(WEAPON.GetCamoName,ref) local ok2,l=pcall(LocalizeString,v) n=(ok and ok2 and type(l)=='string' and l~='' and not l:find('xhash',1,true)) and string.upper(l) or string.upper(tostring(ref)) G[k]=n end return n end
  local function camoImg(ref) local ok,v=pcall(WEAPON.GetCamoImage,ref) return ok and type(v)=='string' and v or nil end
  local function gcEquipped(cd) local ws=gsWs(cd) local r if ws then pcall(function() r=WEAPON.GetEquippedCamo(ws) end) end return tostring(r or 'none') end
  function G.gcEquip(ref)
   local cd=G.gcData if not cd then return end
   local ws=gsWs(cd) if not ws then return end
   local ok,err=pcall(WEAPON.SetEquippedCamo,ws,ref or 'none')
   -- the 3D weapon takes the new camo (what the game's camo grid does on focus)
   if ok and G.gsFor then pcall(GUNSMITH.PreviewCustomizationItem,G.gsFor,0,{ref=ref or 'none',gridType=12,weaponPlayerData=ws}) end
   G.log[#G.log+1]='log:pc gunsmith camo '..tostring(ref or 'none')..' on '..tostring(cd.w)..(ok and '' or (' error '..tostring(err)))
  end
  local function gcFocusIds()
   local st=G.gc
   if st.col=='camo' then G.navFocus.gs='WZMGcCamo'..(st.idx-st.top+1) else G.navFocus.gs='WZMGcCat'..(st.cat-st.ctop+1) end
  end
  local function gcClamp()
   local st=G.gc local cats=G.gcData and G.gcData.cats or {}
   st.cat=math.max(1,math.min(st.cat or 1,math.max(#cats,1)))
   if st.cat<st.ctop then st.ctop=st.cat elseif st.cat>st.ctop+KROWS-1 then st.ctop=st.cat-KROWS+1 end
   st.ctop=math.max(1,math.min(st.ctop,math.max(1,#cats-KROWS+1)))
   local L=cats[st.cat] and cats[st.cat].list or {}
   st.idx=math.max(1,math.min(st.idx or 1,math.max(#L,1)))
   if st.idx<st.top then st.top=st.idx elseif st.idx>st.top+CROWS-1 then st.top=st.idx-CROWS+1 end
   st.top=math.max(1,math.min(st.top,math.max(1,#L-CROWS+1)))
  end
  local function gcPickCat(i,toCamo)
   local st=G.gc local cats=G.gcData and G.gcData.cats or {}
   if not cats[i] then return end
   if st.cat~=i then st.cat=i;st.idx=1;st.top=1
    local eq=gcEquipped(G.gcData) for j,c in ipairs(cats[i].list) do if c.ref==eq then st.idx=j end end
   end
   if toCamo then st.col='camo' else st.col='cat' end
   gcClamp();gcFocusIds()
  end
  local function gsCustUpdate()
   local cd=G.gcData local st=G.gc if not cd or not G.gsRows then return end
   gcClamp()
   local cats=cd.cats local eq=gcEquipped(cd)
   for k=1,KROWS do local r=G.gcCats[k] local c=cats[st.ctop+k-1]
    if c then local has=false for _,x in ipairs(c.list) do if x.ref==eq then has=true end end
     local sel=(st.ctop+k-1==st.cat)
     setT(r.name,c.name);setT(r.cnt,tostring(#c.list));setC(r.name,sel and WHT or GRY)
     pcall(r.bg.SetAlpha,r.bg,0.92);pcall(r.bar.SetAlpha,r.bar,(sel or has) and 1 or 0);setC(r.bar,sel and ACC or 4210752)
    else setT(r.name,'');setT(r.cnt,'');pcall(r.bg.SetAlpha,r.bg,0);pcall(r.bar.SetAlpha,r.bar,0) end
   end
   local L=cats[st.cat] and cats[st.cat].list or {}
   setT(G.gsCount,(cats[st.cat] and cats[st.cat].name or '')..'   '..(#L>0 and (st.idx..' / '..#L) or ''))
   for k=1,CROWS do local r=G.gsRows[k] local v=L[st.top+k-1]
    if v then
     local isEq=(v.ref==eq) local lock=(v.isUnlocked==false)
     setT(r.name,camoName(v.ref));setI(r.icon,camoImg(v.ref))
     setT(r.tag,isEq and 'EQUIPPED' or (lock and 'LOCKED' or ''));setC(r.tag,isEq and ACC or GRY);setC(r.name,lock and GRY or WHT)
     pcall(r.bg.SetAlpha,r.bg,0.92);pcall(r.bar.SetAlpha,r.bar,isEq and 1 or 0)
    else setT(r.name,'');setT(r.tag,'');setI(r.icon,nil);pcall(r.bg.SetAlpha,r.bg,0);pcall(r.bar.SetAlpha,r.bar,0) end
   end
   setT(G.gcEqText,eq~='none' and camoName(eq) or 'NO CAMO')
   -- focus targets: only rows with something in them
   local l=G.navItems[G.gsRoot] if l then for k=#l,1,-1 do local id=l[k].id
    local a=tonumber(id:match('^WZMGcCamo(%d+)$')) local b=tonumber(id:match('^WZMGcCat(%d+)$'))
    if (a and not L[st.top+a-1]) or (b and not cats[st.ctop+b-1]) then table.remove(l,k) end end end
  end
  local function gsCust(menu,appearance)
   if G.gsFor==menu and G.gsKind=='cust' and G.gsRoot then gsCustUpdate() return end
   G.gsClose()
   local cd=gsCamoData(menu)
   G.gcData=cd
   if G.gcFor~=menu then G.gcFor=menu;G.gc={cat=1,ctop=1,idx=1,top=1,col='cat'}
    -- start on the category of the equipped camo
    if cd then local eq=gcEquipped(cd) for i,c in ipairs(cd.cats) do for j,x in ipairs(c.list) do if x.ref==eq then G.gc.cat=i;G.gc.idx=j end end end end
   end
   local o=LUI.UIElement.new();o.id='WZMGunsmithCust';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
   gsHeader(o,menu,2)
   G.gcCats={}
   R(o,-940,-430,480,800,DRK,0.6)
   T(o,'CATEGORIES',-920,-424,300,30,26,true,ACC)
   for k=1,KROWS do
    local y=-386+(k-1)*62
    local bg=R(o,-930,y,460,56,PNL,0.92)
    local bar=R(o,-930,y,6,56,ACC,0)
    local nm=T(o,'',-910,y+14,330,30,26,true,WHT)
    local cnt=T(o,'',-570,y+18,90,22,18,false,GRY)
    G.gcCats[k]={bg=bg,bar=bar,name=nm,cnt=cnt}
    H(o,'WZMGcCat'..k,-930,y,460,56,function() local i=G.gc.ctop+k-1 if G.gc.cat==i and G.gc.col=='cat' then gcPickCat(i,true) else gcPickCat(i,false) end gsCustUpdate() end)
   end
   local acts={{'REMOVE CAMO','X',function() G.gcEquip('none');gsCustUpdate() end},{'STICKERS & CHARMS','Y',appearance}}
   G.gcActs=acts
   for k,a in ipairs(acts) do local x=-930+(k-1)*235
    R(o,x,382,225,56,PNL,0.9);T(o,a[1],x+12,398,170,26,20,true,WHT);T(o,a[2],x+180,400,36,22,18,false,ACC)
    H(o,'WZMGcAct'..k,x,382,225,56,a[3])
   end
   -- the equipped camo, above the weapon
   T(o,'EQUIPPED CAMO',-440,-432,800,28,24,false,ACC)
   G.gcEqText=T(o,'',-440,-402,800,44,38,false,WHT)
   R(o,380,-420,550,880,DRK,0.7)
   G.gsCount=T(o,'',390,-414,530,30,22,false,GRY)
   G.gsRows={}
   for k=1,CROWS do
    local y=-375+(k-1)*62
    local bg=R(o,390,y,530,56,PNL,0.92)
    local bar=R(o,390,y,6,56,ACC,0)
    local icon=IMG(o,404,y+4,48,48)
    local nm=T(o,'',464,y+14,330,30,26,true,WHT)
    local tag=T(o,'',800,y+18,110,22,18,false,ACC)
    G.gsRows[k]={bg=bg,bar=bar,name=nm,tag=tag,icon=icon}
    H(o,'WZMGcCamo'..k,390,y,530,56,function() local st=G.gc local L=G.gcData and G.gcData.cats[st.cat] and G.gcData.cats[st.cat].list or {} local v=L[st.top+k-1]
     if v then st.idx=st.top+k-1;st.col='camo';gcFocusIds();G.gcEquip(v.ref);gsCustUpdate() end end)
   end
   G.tsAdd(o,-930,-386,460,KROWS*62,62,false,function(d)
    local st=G.gc local cats=G.gcData and G.gcData.cats or {} local nt=math.max(1,math.min(math.max(1,#cats-KROWS+1),st.ctop+d)) local r=nt-st.ctop
    if r~=0 then st.ctop=nt;gcPickCat(math.max(1,math.min(#cats,st.cat+r)),false);gsCustUpdate() end end)
   G.tsAdd(o,390,-375,530,CROWS*62,62,false,function(d)
    local st=G.gc local cats=G.gcData and G.gcData.cats or {} local L=cats[st.cat] and cats[st.cat].list or {} local r
    st.top,st.idx,r=G.tsMove(st.top,st.idx,d,1,math.max(1,#L-CROWS+1),1,#L) if r~=0 then gcFocusIds();gsCustUpdate() end end)
   R(o,-960,488,1920,52,DRK,0.85)
   T(o,'A  SELECT / EQUIP        X  REMOVE CAMO        Y  STICKERS & CHARMS        LB / RB  TABS        B  BACK',-660,500,1600,28,22,true,14540253)
   local back=find(menu,'MobileBackButton',4)
   G.gsBack=function() press(back) if not back then pcall(LUI.FlowManager.RequestLeaveMenu,menu) end end
   -- BACK (touch / mouse) leaves the Gunsmith; B on the controller goes from the camo list to the categories first
   button(o,'WZMBack','BACK',-930,470,240,60,false,function() if G.gsBack then G.gsBack() end end,28)
   G.gsRoot=o;G.gsFor=menu;G.gsKind='cust'
   menu:addElement(o)
   gcClamp();gcFocusIds();gsCustUpdate()
   G.log[#G.log+1]='log:pc gunsmith customize built ('..tostring(cd and cd.w)..', '..(cd and #cd.cats or 0)..' camo categories)'
  end
  function G.gcEvent(k)
   local st=G.gc local cd=G.gcData if not st or not cd then if k=='B' and G.gsBack then G.gsBack() end return end
   local cats=cd.cats
   if k=='B' then if st.col=='camo' then st.col='cat';gcFocusIds();gsCustUpdate() else G.gsBack() end return end
   if k=='X' then G.gcActs[1][3]() return end
   if k=='Y' then G.gcActs[2][3]() return end
   if k=='L' then G.gsSetTab('att') return end
   if k=='R' then G.gsSetTab('bp') return end
   if st.col=='cat' then
    if k=='A' or k=='>' then gcPickCat(st.cat,true);gsCustUpdate() return end
    local d=(k=='U' and -1) or (k=='D' and 1) or 0
    if d~=0 then gcPickCat(math.max(1,math.min(#cats,st.cat+d)),false);gsCustUpdate() end
    return
   end
   local L=cats[st.cat] and cats[st.cat].list or {}
   if k=='<' then st.col='cat';gcFocusIds();gsCustUpdate() return end
   if k=='A' then if L[st.idx] then G.gcEquip(L[st.idx].ref) end gsCustUpdate() return end
   local d=(k=='U' and -1) or (k=='D' and 1) or (k=='l' and -CROWS) or (k=='r' and CROWS) or 0
   if d~=0 and #L>0 then st.idx=math.max(1,math.min(#L,st.idx+d));gcClamp();gcFocusIds();gsCustUpdate() end
  end
  -- BLUEPRINTS: the weapon's blueprints (WEAPON.allLootMods[weapon]: its variants with variantID ~= 0 that defaultLua
  -- unlocks), icon + name on the right (13 rows, scrolling), the focused one's picture and parts on the left. A / a tap on
  -- the focused row equips it the way the game's armory does (WEAPON.EquipModification with the blueprint's weapon table
  -- from WEAPON.GenerateWeaponTableFromID: weapon, lootItemID, variantID and the blueprint's attachments; the equipment
  -- store saves them), the first tap on another row only focuses it. X goes back to the plain weapon
  -- (WEAPON.EquipBaseWeapon, what our weapon picker does). The 3D weapon and the game's title show the new one at once.
  do
   local BROWS=13
   local function bpList(w)
    G.bpCache=G.bpCache or {}
    if G.bpCache[w] then return G.bpCache[w] end
    if type(WEAPON.allLootMods)~='table' or next(WEAPON.allLootMods)==nil then pcall(WEAPON.PopulateLootMods) end
    local lab=rawget(_G,'ProjectWZMLocalCustomization')
    local set=lab and lab.blueprintIdSet and lab.blueprintIdSet()
    if type(set)=='table' and next(set)==nil then set=nil end
    local l={}
    for _,m in ipairs(type(WEAPON.allLootMods)=='table' and type(WEAPON.allLootMods[w])=='table' and WEAPON.allLootMods[w] or {}) do
     local wd=type(m)=='table' and type(m.weaponData)=='table' and m.weaponData
     local id=wd and tonumber(wd.lootID)
     local v=wd and type(m.variantData)=='table' and tonumber(m.variantData.variantID) or 0
     if id and v~=0 and ((set and set[id]) or (not set and wd.isAvailableforProject)) then
      local ref=LOOT.GetItemRefFromID(id)
      local ok,n=pcall(WEAPON.GetLootWeaponName,0,id)
      n=(ok and type(n)=='string' and n~='' and not n:find('xhash',1,true) and n:sub(1,1)~='@') and string.upper(n) or string.upper(tostring(ref))
      local ok2,img=pcall(WEAPON.GetLootVariantImageByID,id)
      if not ok2 or type(img)~='string' or img=='' or img:find('xhash',1,true) or img:sub(1,1)=='@' then img=nil end
      local parts=0 if type(m.variantData.attachments)=='table' then for _ in pairs(m.variantData.attachments) do parts=parts+1 end end
      l[#l+1]={id=id,v=v,ref=ref,name=n,img=img,parts=parts}
     end
    end
    table.sort(l,function(a,b) if a.name~=b.name then return a.name<b.name end return a.id<b.id end)
    if #l>0 then G.bpCache[w]=l end
    return l
   end
   local function bpEquipped(d) local ws=gsWs(d) local id if ws then pcall(function() id=tonumber(ws.lootItemID:get()) end) end return id end
   local function bpUpdate()
    local d=G.bpData local st=G.bp if not d or not st or not G.bpRows then return end
    local L=d.list
    st.idx=math.max(1,math.min(st.idx or 1,math.max(#L,1)))
    if st.idx<st.top then st.top=st.idx elseif st.idx>st.top+BROWS-1 then st.top=st.idx-BROWS+1 end
    st.top=math.max(1,math.min(st.top,math.max(1,#L-BROWS+1)))
    local eq=bpEquipped(d)
    setT(G.bpCount,#L>0 and ('BLUEPRINTS   '..st.idx..' / '..#L) or 'NO BLUEPRINTS FOR THIS WEAPON')
    for k=1,BROWS do local r=G.bpRows[k] local v=L[st.top+k-1]
     if v then local isEq=(v.id==eq) local foc=(st.top+k-1==st.idx)
      -- long names (EVERY-BUNNY WANTS TO RULE THE WORLD) would wrap into a second line: shortened
      setT(r.name,#v.name>24 and (v.name:sub(1,22)..'..') or v.name);setI(r.icon,v.img);setT(r.tag,isEq and 'EQUIPPED' or '')
      -- the bar: yellow = equipped, grey = the focused row (shown on the left; a second tap equips it)
      pcall(r.bg.SetAlpha,r.bg,0.92);pcall(r.bar.SetAlpha,r.bar,(isEq or foc) and 1 or 0);setC(r.bar,isEq and ACC or 8421504)
     else setT(r.name,'');setT(r.tag,'');setI(r.icon,nil);pcall(r.bg.SetAlpha,r.bg,0);pcall(r.bar.SetAlpha,r.bar,0) end
    end
    local f=L[st.idx]
    setI(G.bpBig,f and f.img or nil);setT(G.bpName,f and f.name or '')
    setT(G.bpParts,f and (f.parts==1 and '1 ATTACHMENT' or (f.parts..' ATTACHMENTS')) or '')
    setT(G.bpState,f and (f.id==eq and 'EQUIPPED' or 'A  EQUIP') or '');setC(G.bpState,(f and f.id==eq) and ACC or GRY)
    local en='NO BLUEPRINT' for _,v in ipairs(L) do if v.id==eq then en=v.name end end
    setT(G.bpEqText,en)
    -- focus targets: only rows with a blueprint in them
    local l=G.navItems[G.gsRoot] if l then for k=#l,1,-1 do local a=tonumber(l[k].id:match('^WZMBpRow(%d+)$')) if a and not L[st.top+a-1] then table.remove(l,k) end end end
    if #L>0 then G.navFocus.gs='WZMBpRow'..(st.idx-st.top+1) end
   end
   function G.bpEquip(it)
    local d=G.bpData if not d then return end
    local ws=gsWs(d) if not ws then return end
    local ok,err
    if it then ok,err=pcall(function()
      local wt=WEAPON.GenerateWeaponTableFromID(0,it.id)
      if type(wt)~='table' then error('no weapon table for '..tostring(it.id)) end
      return WEAPON.EquipModification(ws,wt,0) end)
    else ok,err=pcall(WEAPON.EquipBaseWeapon,ws,d.w) end
    if ok and G.gsFor then
     local camo='none' pcall(function() camo=WEAPON.GetEquippedCamo(ws) or 'none' end)
     -- the 3D weapon (built from the loadout's weapon setup, like the camo preview)
     pcall(GUNSMITH.PreviewCustomizationItem,G.gsFor,0,{ref=camo,gridType=12,weaponPlayerData=ws})
     -- the game's weapon title (shown on ATTACHMENTS) still names the old one: blueprint name + blueprint mark
     local ti=find(G.gsFor,'ItemTitleIcon',6)
     if ti then
      local t=find(ti,'Title',1) if t then pcall(function() t:setText(it and it.name or (gsTitle(G.gsFor):gsub('%s+GUNSMITH$',''))) end) end
      local ic=find(ti,'Icon',1) if ic then pcall(ic.SetAlpha,ic,it and 1 or 0) end
     end
    end
    G.log[#G.log+1]='log:pc gunsmith blueprint '..(it and (tostring(it.ref)..' ('..tostring(it.id)..')') or 'none')..' on '..tostring(d.w)..(ok and '' or (' error '..tostring(err)))
   end
   function G.gsBp(menu)
    if G.gsFor==menu and G.gsKind=='bp' and G.gsRoot then bpUpdate() return end
    G.gsClose()
    local sd
    pcall(function() for _,m in ipairs(LUI.FlowManager.GetFlowManager(LUI.primaryRoot).menuInfoStack or {}) do if m.menu==menu and type(m.scopedData)=='table' then sd=m.scopedData end end end)
    local d
    if sd and type(sd.currentWeaponRef)=='string' then d={w=sd.currentWeaponRef,lo=sd.loadoutIndex,slot=sd.weaponSlot} d.list=bpList(d.w) end
    G.bpData=d
    if G.bpFor~=menu then G.bpFor=menu;G.bp={idx=1,top=1}
     -- start on the equipped blueprint
     if d then local eq=bpEquipped(d) for i,v in ipairs(d.list) do if v.id==eq then G.bp.idx=i end end G.bp.top=math.max(1,G.bp.idx-math.floor(BROWS/2)) end
    end
    local o=LUI.UIElement.new();o.id='WZMGunsmithBp';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
    gsHeader(o,menu,3)
    -- left: the focused blueprint
    R(o,-940,-430,480,800,DRK,0.6)
    T(o,'BLUEPRINT',-920,-424,300,30,26,true,ACC)
    R(o,-930,-384,460,238,PNL,0.92)
    G.bpBig=IMG(o,-926,-380,452,226)
    -- (a long name takes two lines: the lines under it leave room for that)
    G.bpName=T(o,'',-920,-130,440,40,34,true,WHT)
    G.bpParts=T(o,'',-920,-38,440,26,22,true,GRY)
    G.bpState=T(o,'',-920,-2,440,28,24,true,ACC)
    local acts={{'NO BLUEPRINT','X',function() G.bpEquip(nil);bpUpdate() end}}
    G.bpActs=acts
    for k,a in ipairs(acts) do local x=-930+(k-1)*235
     R(o,x,382,225,56,PNL,0.9);T(o,a[1],x+12,398,170,26,20,true,WHT);T(o,a[2],x+180,400,36,22,18,false,ACC)
     H(o,'WZMBpAct'..k,x,382,225,56,a[3])
    end
    -- the equipped blueprint, above the weapon
    T(o,'EQUIPPED BLUEPRINT',-440,-432,800,28,24,false,ACC)
    G.bpEqText=T(o,'',-440,-402,800,44,38,false,WHT)
    -- right: the weapon's blueprints
    R(o,380,-420,550,880,DRK,0.7)
    G.bpCount=T(o,'',390,-414,530,30,22,false,GRY)
    G.bpRows={}
    for k=1,BROWS do
     local y=-375+(k-1)*62
     local bg=R(o,390,y,530,56,PNL,0.92)
     local bar=R(o,390,y,6,56,ACC,0)
     local icon=IMG(o,402,y+4,96,48)
     local nm=T(o,'',508,y+14,290,30,24,true,WHT)
     local tag=T(o,'',800,y+18,110,22,18,false,ACC)
     G.bpRows[k]={bg=bg,bar=bar,name=nm,tag=tag,icon=icon}
     H(o,'WZMBpRow'..k,390,y,530,56,function()
      local st=G.bp local L=G.bpData and G.bpData.list or {} local i=st and st.top+k-1
      if not i or not L[i] then return end
      if st.idx==i then G.bpEquip(L[i]) else st.idx=i end
      bpUpdate() end)
    end
    G.tsAdd(o,390,-375,530,BROWS*62,62,false,function(d)
     local st=G.bp local L=G.bpData and G.bpData.list or {} local r
     st.top,st.idx,r=G.tsMove(st.top,st.idx,d,1,math.max(1,#L-BROWS+1),1,#L) if r~=0 then bpUpdate() end end)
    R(o,-960,488,1920,52,DRK,0.85)
    T(o,'A  EQUIP        X  NO BLUEPRINT        LT / RT  PAGE        LB / RB  TABS        B  BACK',-660,500,1600,28,22,true,14540253)
    local back=find(menu,'MobileBackButton',4)
    G.gsBack=function() press(back) if not back then pcall(LUI.FlowManager.RequestLeaveMenu,menu) end end
    button(o,'WZMBack','BACK',-930,470,240,60,false,function() if G.gsBack then G.gsBack() end end,28)
    G.gsRoot=o;G.gsFor=menu;G.gsKind='bp'
    menu:addElement(o)
    bpUpdate()
    G.log[#G.log+1]='log:pc gunsmith blueprints built ('..tostring(d and d.w)..', '..(d and #d.list or 0)..' blueprints)'
   end
   function G.bpEvent(k)
    local st=G.bp local d=G.bpData
    if k=='B' then if G.gsBack then G.gsBack() end return end
    if k=='L' then G.gsSetTab('cust') return end
    if k=='R' or not st or not d then return end
    if k=='X' then G.bpActs[1][3]() return end
    local L=d.list
    if k=='A' then if L[st.idx] then G.bpEquip(L[st.idx]) end bpUpdate() return end
    local dd=(k=='U' and -1) or (k=='D' and 1) or ((k=='l' or k=='<') and -BROWS) or ((k=='r' or k=='>') and BROWS) or 0
    if dd~=0 and #L>0 then st.idx=math.max(1,math.min(#L,st.idx+dd));bpUpdate() end
   end
  end
  -- the slot page
  local function gsMain(menu)
   local mg=find(menu,'MobileGunsmith',4)
   local slots={}
   if mg then for i=1,14 do local b=find(mg,'GLGunsmithButton'..i,1) if b then slots[#slots+1]={i=i,b=b} end end end
   if #slots==0 then G.gsClose();gsShowTitle();unhide(menu.Tabs);unhide(menu.MobileSidebar);hide(menu.Header) return end   -- APPEARANCE tab (or still building): the game's own page
   if G.gsHold and G.gsHold>0 then G.gsHold=G.gsHold-1 return end   -- switching to APPEARANCE
   for _,s in ipairs(slots) do hide(s.b) end
   hide(menu.MobileSidebar);hide(menu.Tabs);hide(menu.Header)   -- Header: CP, social, inbox, settings, sub-nav icons
   -- a new Gunsmith starts on ATTACHMENTS
   if G.gsTabFor~=menu then G.gsTabFor=menu;if not G.gsTabSet then G.gsTab='att' end end
   G.gsTabSet=nil
   local tab1=find(menu,'tab1',6)
   local function appearance() G.gsClose();gsShowTitle();unhide(find(menu,'ItemDetailsContainer',3));G.gsHold=15;unhide(menu.Tabs);unhide(menu.MobileSidebar) if tab1 then tap(tab1) end end
   -- the weapon's name / level block of the game shows through the CUSTOMIZE lists: hidden there
   local det=find(menu,'ItemDetailsContainer',3)
   if G.gsTab=='cust' then hide(det);gsCust(menu,appearance) return end
   if G.gsTab=='bp' then hide(det);G.gsBp(menu) return end
   unhide(det)
   if G.gsFor==menu and G.gsKind=='main' and G.gsRoot then
    local n=0
    -- the equipped attachments from the loadout data (the hidden buttons' labels lag behind REMOVE ALL)
    local byCat
    local im=G.gsIconMap
    if im and im._refs and im._lo and im._slot then pcall(function()
     local ws=LOADOUT.GetLoadoutPlayerData(0,im._lo).weaponSetups[im._slot]
     local t={}
     for i=0,(GUNSMITH.maxMods or 5)-1 do local ref=tostring(ws.attachmentSetup[i].attachment:get()) local a=im._refs[ref] if a then t[a.cat]=a.name end end
     byCat=t
    end) end
    for k,s in ipairs(slots) do local r=G.gsRows[k] if r then
     local cat=txt(find(s.b,'CategoryName',2)) local nm=txt(find(s.b,'AttachmentName',2))
     if byCat then nm=byCat[tostring(s.b._category)] or '' end
     if nm~='' then n=n+1 end
     setT(r.cat,string.upper(cat));setT(r.name,nm~='' and string.upper(nm) or 'NONE');setC(r.name,nm~='' and WHT or GRY);setC(r.bar,nm~='' and ACC or 4210752)
     local ic=G.gsIconMap and G.gsIconMap[tostring(s.b._category)]
     setI(r.icon,nm~='' and ic and ic[string.upper(nm)] or nil)
    end end
    setT(G.gsModsText,'ATTACHMENTS  '..n)
    return
   end
   G.gsClose()
   local o=LUI.UIElement.new();o.id='WZMGunsmith';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
   local back=find(menu,'MobileBackButton',4)
   G.gsRows={}
   local y0=-215 local h=math.min(66,math.floor(690/#slots)-8)
   G.gsModsText=nil
   for k,s in ipairs(slots) do
    local y=y0+(k-1)*(h+8)
    R(o,-930,y,460,h,PNL,0.9)
    local bar=R(o,-930,y,6,h,4210752,1)
    local iw=math.floor((h-10)*2)
    local cat=T(o,'',-910,y+5,430-iw-10,22,19,true,GRY)
    local nm=T(o,'',-910,y+h-38,430-iw-10,32,30,true,WHT)
    local icon=IMG(o,-930+460-iw-10,y+5,iw,h-10)
    G.gsRows[k]={cat=cat,name=nm,bar=bar,icon=icon}
    H(o,'WZMGsSlot'..k,-930,y,460,h,function() G.navFocus.gs='WZMGsSlot'..k;G.gsMainFocus='WZMGsSlot'..k;press(s.b) end)
   end
   local side=find(menu,'MobileSidebar',2)
   local function sideBtn(word) if not side then return nil end local c=side:getFirstChild() while c do if txt(find(c,'Text',2)):upper():find(word,1,true) then return c end c=c:getNextSibling() end end
   local acts={{'STATS','Y',function() press(sideBtn('STATS')) end},{'REMOVE ALL','X',function() press(sideBtn('REMOVE ALL')) end},
    {'CUSTOMIZE','RB',function() G.gsSetTab('cust') end}}
   G.gsActs=acts
   for k,a in ipairs(acts) do
    local x=480 local y=150+(k-1)*84
    R(o,x,y,450,72,PNL,0.9);T(o,a[1],x+20,y+20,300,34,28,true,WHT);T(o,a[2],x+340,y+24,90,28,22,false,ACC)
    H(o,'WZMGsAct'..k,x,y,450,72,a[3])
   end
   R(o,-960,488,1920,52,DRK,0.85)
   T(o,'A  SELECT        X  REMOVE ALL        Y  STATS        LB / RB  TABS        B  BACK',-660,500,1600,28,22,true,14540253)
   gsHeader(o,menu,1)
   G.gsBack=function() press(back) if not back then pcall(LUI.FlowManager.RequestLeaveMenu,menu) end end
   backButton(o)
   G.gsRoot=o;G.gsFor=menu;G.gsKind='main'
   G.gsIconMap=gsIcons(menu)
   G.navFocus.gs=G.gsMainFocus or 'WZMGsSlot1'
   menu:addElement(o)
   gsMain(menu)
   G.log[#G.log+1]='log:pc gunsmith built ('..#slots..' slots)'
  end
  -- the attachment picker
  local ROWS=13
  local function gsSel(menu)
   local g=find(menu,'AttachmentGrid',3)
   if not g then G.gsClose() return end
   local ok,md=pcall(CONTENT_GRIDS.GetMetaDataTable,g)
   local L=ok and type(md)=='table' and type(md.allAttachments)=='table' and md.allAttachments[md.category]
   if type(L)~='table' or #L==0 then return end
   hide(g);hide(find(menu,'HorizontalScrollbar',2));hide(menu.Header);hide(menu.MobileGenericHeader)   -- the top-right icons (CP, social, inbox, settings)
   local eq={} for _,r in pairs(md.equippedItemsRefs or {}) do eq[tostring(r)]=true end
   if not (G.gsFor==menu and G.gsKind=='sel' and G.gsRoot) then
    G.gsClose()
    local o=LUI.UIElement.new();o.id='WZMGunsmithSel';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
    R(o,380,-420,550,880,DRK,0.7)
    G.gsCount=T(o,'',380,-414,550,30,24,false,GRY)
    G.gsRows={}
    for k=1,ROWS do
     local y=-375+(k-1)*62
     local bg=R(o,390,y,530,56,PNL,0.92)
     local bar=R(o,390,y,6,56,ACC,0)
     local icon=IMG(o,404,y+6,88,44)
     local nm=T(o,'',502,y+14,296,30,26,true,WHT)
     local tag=T(o,'',800,y+18,110,22,18,false,ACC)
     G.gsRows[k]={bg=bg,bar=bar,name=nm,tag=tag,icon=icon}
     H(o,'WZMGsRow'..k,390,y,530,56,function() local i=(G.gsTop or 1)+k-1 G.gsIdx=i;G.navFocus.gs='WZMGsRow'..k;G.gsEquipStart(i) end)
    end
    G.tsAdd(o,390,-375,530,ROWS*62,62,false,function(d)
     local L=G.gsList or {} local r
     G.gsTop,G.gsIdx,r=G.tsMove(G.gsTop or 1,G.gsIdx or 1,d,1,math.max(1,#L-ROWS+1),1,#L)
     if r~=0 then G.navFocus.gs='WZMGsRow'..(G.gsIdx-G.gsTop+1) if G.gsFor then pcall(gsSel,G.gsFor) end end end)
    R(o,-960,488,1920,52,DRK,0.85)
    T(o,'A  EQUIP        B  BACK',-660,500,1600,28,22,true,14540253)
    local back=find(menu,'MobileBackButton',4)
    G.gsBack=function() press(back) if not back then pcall(LUI.FlowManager.RequestLeaveMenu,menu) end end
    backButton(o)
    G.gsRoot=o;G.gsFor=menu;G.gsKind='sel';G.gsList=L;G.gsPrevIdx=nil;G.gsPrevTries=0
    G.gsIdx=1 for i,v in ipairs(L) do if eq[tostring(v.ref)] then G.gsIdx=i end end
    G.gsTop=math.max(1,math.min(G.gsIdx-math.floor(ROWS/2),#L-ROWS+1))
    G.navFocus.gs='WZMGsRow'..(G.gsIdx-G.gsTop+1)
    menu:addElement(o)
    G.log[#G.log+1]='log:pc gunsmith picker built ('..tostring(md.category)..', '..#L..' items)'
   end
   G.gsList=L
   local top=G.gsTop or 1
   setT(G.gsCount,G.gsIdx..' / '..#L)
   for k=1,ROWS do local r=G.gsRows[k] local v=L[top+k-1]
    if v then
     local nm=G['gsName_'..tostring(v.ref)] or loc(v.name) G['gsName_'..tostring(v.ref)]=nm
     if v.ref=='none' then nm='NONE' end
     setT(r.name,string.upper(nm));setI(r.icon,v.ref~='none' and v.image or nil)
     local lock=(v.unlocked==false) or v.isBlocked or v.isVisuallyLocked
     setT(r.tag,eq[tostring(v.ref)] and 'EQUIPPED' or (lock and 'LOCKED' or ''))
     setC(r.tag,eq[tostring(v.ref)] and ACC or GRY);setC(r.name,lock and GRY or WHT)
     pcall(r.bg.SetAlpha,r.bg,0.92);pcall(r.bar.SetAlpha,r.bar,eq[tostring(v.ref)] and 1 or 0)
    else setT(r.name,'');setT(r.tag,'');setI(r.icon,nil);pcall(r.bg.SetAlpha,r.bg,0);pcall(r.bar.SetAlpha,r.bar,0) end
   end
   -- preview: the focused row's attachment goes on the gun and into the game's STATS chart (gain_focus on the hidden
   -- grid item, like the touch grid's focus); retried until the grid item for that row is in (it scrolls)
   if not G.gsEquip and L[G.gsIdx or 1] and G.gsPrevIdx~=G.gsIdx then
    G.gsPrevTries=(G.gsPrevTries or 0)+1
    local col=(G.gsIdx or 1)-1
    pcall(function() g:SetTargetColumn(col,true,true) end)
    local ok2,el=pcall(function() return g:GetElementAtPosition(col,0) end)
    local v=L[G.gsIdx or 1]
    local want=string.upper(v.ref=='none' and '' or (G['gsName_'..tostring(v.ref)] or loc(v.name)))
    local got=ok2 and el and string.upper(txt(find(el,'PrimaryLabel',6))) or nil
    if el and (got==want or v.ref=='none' or G.gsPrevTries>=6) then
     G.gsPrevIdx=G.gsIdx;G.gsPrevTries=0
     pcall(function() el:processEvent({name='gain_focus',controller=0,target=el,focusType=1}) end)
    end
   end
   -- the visible rows' focus targets: only rows with an item
   local l=G.navItems[G.gsRoot] if l then for k=#l,1,-1 do local id=l[k].id local n=tonumber(id:match('WZMGsRow(%d+)')) if n and not L[top+n-1] then table.remove(l,k) end end end
   -- equip: scroll the hidden grid to the item, then the game's own button for it (by its label)
   local e=G.gsEquip
   if e then
    e.tries=e.tries+1
    local col=e.i-1
    pcall(function() g:SetTargetColumn(col,true,true) end)
    local ok2,el=pcall(function() return g:GetElementAtPosition(col,0) end)
    local want=string.upper(L[e.i] and (L[e.i].ref=='none' and '' or loc(L[e.i].name)) or '')
    local got=ok2 and el and string.upper(txt(find(el,'PrimaryLabel',6))) or nil
    if el and (got==want or (want=='' and e.i==1) or e.tries>=6) then G.gsEquip=nil;press(el)
     G.log[#G.log+1]='log:pc gunsmith equip '..tostring(L[e.i] and L[e.i].ref)..(got==want and '' or ' (label '..tostring(got)..')')
    elseif e.tries>=10 then G.gsEquip=nil end
   end
  end
  function G.gsEquipStart(i) G.gsEquip={i=i,tries=0} end
  function G.gsTick(top,name)
   if type(G.cfg)=='table' and G.cfg.menu_style=='mobile' then if G.gsRoot then G.gsClose();G.nfUnpinTag('gs') end return end
   local menu=top and top.menu
   if G.gsRoot and G.gsFor~=menu then
    local still=false
    pcall(function() for _,m in ipairs(LUI.FlowManager.GetFlowManager(LUI.primaryRoot).menuInfoStack or {}) do if m.menu==G.gsFor then still=true end end end)
    if still then return end   -- a popup over our page (remove all, ...): the game's navigation has it
    G.gsClose()
   end
   if not menu then return end
   if name=='MobileGunsmithTabsMenu' then gsMain(menu) elseif name=='MobileAttachmentSelect' then gsSel(menu) end
  end
  -- controller: our page takes it while it is on top of its menu
  local gsNavRoot=G.gsNavRootPrev or G.navRoot;G.gsNavRootPrev=gsNavRoot
  function G.navRoot()
   G.gsPopup=nil
   if G.gsRoot and G.gsFor and not (G.overlay or G.lanOverlay or G.playOverlay) then
    local fm=LUI.FlowManager.GetFlowManager(LUI.primaryRoot)
    if LUI.FlowManager.GetStackTop(fm).menu==G.gsFor then
     local s=fm.menuInfoStack local l=s and s[#s]
     if l and l.menu and l.menu~=G.gsFor then G.gsPopup=l.menu end   -- e.g. the weapon stats popup
     if G.navRingFor and G.navRingFor~=G.gsRoot then local r=G.navRingEl;G.navRingFor=nil;G.navRingEl=nil;if r then pcall(function() r:RemoveFromParent() end) end end
     return G.gsRoot,'gs'
    end
   end
   return gsNavRoot()
  end
  local gsNavEvent=G.gsNavEventPrev or G.navEvent;G.gsNavEventPrev=gsNavEvent
  function G.navEvent(k)
   local root,kind=G.navRoot()
   if kind~='gs' then return gsNavEvent(k) end
   if k=='w' then k='U' elseif k=='W' then k='D' end   -- the mouse wheel (PC)
   G.navShown=true
   if G.gsPopup then if k=='A' or k=='B' then pcall(LUI.FlowManager.RequestLeaveMenu,G.gsPopup) end return end
   if G.gsKind=='cust' then return G.gcEvent(k) end
   if G.gsKind=='bp' then return G.bpEvent(k) end
   if k=='B' then if G.gsBack then G.gsBack() end return end
   if G.gsKind=='main' then
    local a=G.gsActs or {}
    if k=='L' then return end
    if k=='Y' and a[1] then a[1][3]() return end
    if k=='X' and a[2] then a[2][3]() return end
    if k=='R' and a[3] then a[3][3]() return end
    return G.gnOursEvent(k)
   end
   -- picker: up / down through the whole list (the 13 rows scroll), A equips
   local n=#(G.gsList or {}) if n==0 then return end
   if k=='A' then G.gsEquipStart(G.gsIdx or 1) return end
   local d=(k=='U' and -1) or (k=='D' and 1) or (k=='<' and -ROWS) or (k=='>' and ROWS) or 0
   if d==0 then return end
   local i=math.max(1,math.min(n,(G.gsIdx or 1)+d))
   G.gsIdx=i
   local t=G.gsTop or 1
   if i<t then t=i elseif i>t+ROWS-1 then t=i-ROWS+1 end
   G.gsTop=t;G.navFocus.gs='WZMGsRow'..(i-t+1)
   if G.gsFor then pcall(gsSel,G.gsFor) end
  end
 end
 -- PC-style OPERATORS and LOADOUTS pages ([game] menu_style=pc), separate like on PC: the main menu's OPERATORS tab
 -- opens our operator page (faction tabs, operator grid with the game's portraits, the operator's skins on the right;
 -- A equips the operator, then its skins), the WEAPONS tab opens Gear Up with our LOADOUTS page on top (MULTIPLAYER /
 -- BATTLE ROYALE tabs, the 10 custom loadouts on the left, the chosen loadout's slots on the right). The slots forward to
 -- the hidden mobile Gear Up buttons, so the game's own pickers (weapons, Gunsmith, perks, equipment, field upgrades,
 -- killstreaks) edit the loadout and the equipment store saves it. The GEAR UP card keeps the mobile Gear Up (finishing
 -- moves, emblem, calling card, vehicles). Operators: OPERATOR.SetEquippedOperatorRef (groups 3/4, also written to 6/7);
 -- skins are written as their lootIndex straight into customizationSetup.operatorCustomization[op].skin (groups
 -- 3/4/6/7): OPERATOR.SetEquippedItemForLootType stores the ref string in the numeric field and breaks the skin.
 do
  local ACC,DRK,PNL,GRY,WHT=15000660,723466,1579290,10066329,16777215
  local function F() return FONTS.GetFont(FONTS.PrimaryBold.File) end
  local function pos(e,x,y,w,h) e:SetAnchorsAndPosition(0.5,0.5,0.5,0.5,x*_1080p,(x+w)*_1080p,y*_1080p,(y+h)*_1080p) end
  local function R(p,x,y,w,h,c,a) local e=LUI.UIImage.new();pos(e,x,y,w,h);e:SetRGBFromInt(c);e:SetAlpha(a or 1);p:addElement(e);return e end
  local function T(p,v,x,y,w,h,s,left,c) local e=LUI.UIText.new();pos(e,x,y,w,h);e:SetFont(F());e:SetFontSize(s*_1080p);e:SetAlignment(left and LUI.Alignment.Left or LUI.Alignment.Center);e:setText(v or '');if c then e:SetRGBFromInt(c) end;p:addElement(e);return e end
  local function I(p,mat,x,y,w,h)
   local e=LUI.UIImage.new();pos(e,x,y,w,h)
   local ok=type(mat)=='string' and mat~='' and pcall(function() e:setImage(RegisterMaterial(mat)) end)
   if not ok then e:SetAlpha(0) end
   e._wzmImg=ok and mat or nil;p:addElement(e);return e
  end
  local function setImg(e,mat)
   if not e or e._wzmImg==mat then return end
   e._wzmImg=mat
   local ok=type(mat)=='string' and mat~='' and pcall(function() e:setImage(RegisterMaterial(mat)) end)
   pcall(e.SetAlpha,e,ok and 1 or 0)
  end
  local function H(p,root,id,x,y,w,h,act) local e=LUI.UIButton.new();e.id=id;pos(e,x,y,w,h)
   e:registerEventHandler('button_action',function()act();return true end);e:registerEventHandler('button_action_disable',function()act();return true end)
   p:addElement(e);G.navAdd(root,id,x,y,w,h,act);return e end
  local function find(e,id,d) d=d or 0 if not e or d>16 then return nil end if tostring(e.id)==id then return e end local c=e:getFirstChild() while c do local r=find(c,id,d+1) if r then return r end c=c:getNextSibling() end end
  local function clean(v) v=tostring(v or '') if v:find('xhash',1,true) or v:sub(1,1)=='@' then return '' end return v end
  local function texts(e) local t={} local function w(x,d) if not x or d>7 then return end local ok,v=pcall(function() return x:getText() end) if ok and v then v=clean(v) if v:match('%S') then t[#t+1]=(v:gsub('^%s+',''):gsub('%s+$','')) end end local c=x:getFirstChild() while c do w(c,d+1) c=c:getNextSibling() end end w(e,0) return t end
  local function press(w) if w then pcall(function() w:processEvent({name='button_action',controller=0,target=w}) end) end end
  local function hide(w,tag)
   if not w then return end
   G.nfHide(w,tag or 'lo')
   if not w._wzmLoHid then w._wzmLoHid=true
    for _,f in ipairs({'SetHandleMouseTree','SetHandleTouchTree','SetHandleMouse'}) do if w[f] then pcall(w[f],w,false) end end
    if w.SetFocusable then pcall(w.SetFocusable,w,false) end
   end
  end
  -- Gear Up's own widgets under our LOADOUTS page (also every frame from G.fsKeepHidden: Gear Up adds some later)
  function G.loHideRest(menu) local c=menu:getFirstChild() while c do if c~=G.loRoot and c~=G.pkRoot then hide(c) end c=c:getNextSibling() end end
  local function setT(e,v) v=v or '' if e and e._wzmT~=v then e._wzmT=v;pcall(function() e:setText(v) end) end end
  local function setC(e,c) if e and e._wzmC~=c then e._wzmC=c;pcall(function() e:SetRGBFromInt(c) end) end end
  local function setA(e,a) if e and e._wzmA~=a then e._wzmA=a;pcall(function() e:SetAlpha(a) end) end end
  -- a display name: localized when it is a string key, '' when it is a hash
  local function L(s)
   s=clean(s) if s=='' then return '' end
   if s:find('/',1,true) or (s:find('_',1,true) and not s:find(' ',1,true)) then local ok,v=pcall(LocalizeString,s) v=ok and clean(v) or '' if v~='' then s=v end end
   return s
  end
  local function U(s) return string.upper(s or '') end
  -- the main menu's top bar (tabs PLAY / WEAPONS / OPERATORS / BARRACKS) on the WEAPONS, OPERATORS and BARRACKS pages:
  -- the hub (and its bar) is hidden under them, so they draw the same bar with their own tab marked
  local PCTABS={'PLAY','WEAPONS','OPERATORS','BARRACKS'}
  local function tabBar(o,cur)
   R(o,-1200,-540,2400,86,DRK,0.95);R(o,-1200,-456,2400,4,15000660,1)
   T(o,'WZM  PC',-930,-515,420,36,30,true,ACC)
   local tw=0 for _,t in ipairs(PCTABS) do tw=tw+34+#t*16 end tw=tw+18*(#PCTABS-1)
   local x=-math.floor(tw/2)
   for i,t in ipairs(PCTABS) do
    local w=34+#t*16
    T(o,t,x,-514,w,34,28,false,i==cur and WHT or GRY)
    if i==cur then R(o,x+10,-462,w-20,5,ACC,1)
    else local n=i H(o,o,'WZMPcTab'..i,x,-536,w,80,function() G.pcGoTab(n,cur) end) end
    x=x+w+18
   end
   T(o,U(type(G.pname)=='string' and G.pname or ''),530,-514,400,34,26,true,WHT)
  end
  -- compare labels by their letters and digits only (the game's texts carry non-breaking spaces)
  local function K(s) return (string.upper(s or ''):gsub('[^%w]','')) end
  local function stackHas(menu) local r=false pcall(function() for _,m in ipairs(LUI.FlowManager.GetFlowManager(LUI.primaryRoot).menuInfoStack or {}) do if m.menu==menu then r=true end end end) return r end

  ------------------------------------------------------------------------------------------------ OPERATORS
  local OC,OR,SR=6,3,8          -- grid columns / rows, skin rows
  local CW,CH=176,226
  G.op=G.op or {side=0,idx=1,top=0,mode='grid',sidx=1,stop=1}
  local function opAll()
   if not G.opAllT then local ok,t=pcall(OPERATOR.GetAllOperatorsDataTable,0) if ok and type(t)=='table' and #t>0 then G.opAllT=t end end
   return G.opAllT or {}
  end
  -- [section] WARZONE side: one list of every operator (side 2), no factions; equipping writes the operator into both
  -- faction slots of the Warzone stats groups 6 / 7 only (the Multiplayer ones, 3 / 4, keep their SpecGru / KorTac pair)
  local function wzSide() return G.section and G.section()=='wz' end
  local function opGroups() local sc=G.section and G.section() if sc=='wz' then return {6,7} elseif sc=='mp' then return {3,4} end return {3,4,6,7} end
  local opList
  local function opList2(side)
   if side==2 then G.opLists=G.opLists or {} if not G.opLists[2] then local l={} for s2=0,1 do for _,x in ipairs(opList(s2)) do l[#l+1]=x end end if #l>0 then G.opLists[2]=l end return l end return G.opLists[2] end
  end
  function opList(side)
   if side==2 then return opList2(2) end
   G.opLists=G.opLists or {}
   if not G.opLists[side] then local l={} for _,o in ipairs(opAll()) do if tonumber(o.superfaction)==side then l[#l+1]=o end end if #l>0 then G.opLists[side]=l end return l end
   return G.opLists[side]
  end
  local function opSkins(o)
   G.opSkinT=G.opSkinT or {}
   local s=G.opSkinT[o.ref]
   if not s then local ok,v=pcall(OPERATOR.GetSkinsTableForOperator,o) s=ok and type(v)=='table' and v or {} G.opSkinT[o.ref]=s end
   return s
  end
  local function opDefSkin(o) for _,x in ipairs(opSkins(o)) do if x.ref==o.defaultSkin then return x end end end
  local function opNames0(o) local ok,v=pcall(function() return LocalizeString(OPERATOR.GetName(o.ref)) end) return U(ok and clean(v) or '') end
  local function opName(o)
   G.opNames=G.opNames or {}
   local n=G.opNames[o.ref]
   if not n then local ok,v=pcall(function() return LocalizeString(OPERATOR.GetName(o.ref)) end) n=ok and clean(v) or '' if n=='' then n=L(o.codeName) end if n=='' then n=tostring(o.ref) end n=U(n)
    -- jup_mp_india's own name is the placeholder "BLUEPRINT" (with a control character in front) and its portrait does not load (a white card): the name and
    -- picture of its default skin (Potshot) stand in for it
    if K(n)=='BLUEPRINT' then local d=opDefSkin(o) if d then local dn=U(L(d.name)) if dn~='' then n=dn end end end
    G.opNames[o.ref]=n end
   return n
  end
  local function opCardImg(o)
   if K(opNames0(o))=='BLUEPRINT' then local d=opDefSkin(o) if d and d.lootImageLg then return d.lootImageLg end end
   return o.iconLarge
  end
  local function skinName(s) G.opSkinN=G.opSkinN or {} local k=tostring(s.ref) local n=G.opSkinN[k] if not n then n=U(L(s.name)) if n=='' then n=U(tostring(s.ref)) end G.opSkinN[k]=n end return n end
  local function eqOp(side)
   if side==2 then side=(G.side and G.side()) or 0 end   -- [section] both slots hold the same Warzone operator
   local r
   pcall(function() r=OPERATOR.GetEquippedOperatorRef(0,side) end)
   if type(r)~='string' or r=='' then pcall(function() r=PLAYER_DATA.IO(0,3).customizationSetup.operators[side]:get() end) end
   return r
  end
  local function eqSkin(o) local r pcall(function() r=OPERATOR.GetEquippedItemForLootType(0,o.ref,8) end) return r end
  local function equipOp(o)
   if wzSide() then   -- [section]
    local n=0
    for _,g in ipairs({6,7}) do if pcall(function() local c=PLAYER_DATA.IO(0,g).customizationSetup for s2=0,1 do if c.operators[s2]:get()~=o.ref then c.operators[s2]:set(o.ref) end end end) then n=n+1 end end
    G.log[#G.log+1]='log:operators: equipped '..tostring(o.ref)..' (warzone, '..n..' groups)'
    pcall(G.sideScene)
    return
   end
   local other={} if G.section and G.section()=='mp' then for _,g in ipairs({6,7}) do pcall(function() local c=PLAYER_DATA.IO(0,g).customizationSetup other[g]={c.operators[0]:get(),c.operators[1]:get()} end) end end
   local side=tonumber(o.superfaction) or 0
   -- [side] the mobile build's setter writes the operator into BOTH faction slots (one operator for everything): the
   -- other side's operator is kept, so SPECGRU and KORTAC each have their own (the main menu shows the side's one)
   local keep={} for _,g in ipairs({3,4,6,7}) do pcall(function() keep[g]=PLAYER_DATA.IO(0,g).customizationSetup.operators[1-side]:get() end) end
   local ok,err=pcall(OPERATOR.SetEquippedOperatorRef,0,side,o.ref)
   for _,g in ipairs({3,4,6,7}) do pcall(function() local c=PLAYER_DATA.IO(0,g).customizationSetup local n=c.operators[side] if n:get()~=o.ref then n:set(o.ref) end
    local k,m=keep[g],c.operators[1-side] if type(k)=='string' and k~='' and m:get()~=k then m:set(k) end end) end
   -- [section] MULTIPLAYER side: the Warzone groups keep their operator
   for g,v in pairs(other) do pcall(function() local c=PLAYER_DATA.IO(0,g).customizationSetup for s2=0,1 do if type(v[s2+1])=='string' and v[s2+1]~='' and c.operators[s2]:get()~=v[s2+1] then c.operators[s2]:set(v[s2+1]) end end end) end
   G.log[#G.log+1]='log:operators: equipped '..tostring(o.ref)..' ('..(side==0 and 'SpecGru' or 'KorTac')..')'..(ok and '' or ' error '..tostring(err))
  end
  local function equipSkin(o,s)
   if eqOp(wzSide() and 2 or (tonumber(o.superfaction) or 0))~=o.ref then equipOp(o) end
   local n=0
   for _,g in ipairs(opGroups()) do if pcall(function() PLAYER_DATA.IO(0,g).customizationSetup.operatorCustomization[o.ref].skin:set(tonumber(s.lootIndex) or s.lootIndex) end) then n=n+1 end end
   G.log[#G.log+1]='log:operators: '..tostring(o.ref)..' skin '..tostring(s.ref)..' ('..tostring(s.lootIndex)..', '..n..' groups)'
  end
  -- The page: the focused operator (or skin) stands in the middle of the main menu scene (OPERATOR.ShowPlayerCharacters
  -- with the skin's body / head models on character 0, as the main menu shows the equipped one); one row of operator
  -- cards at the bottom that scrolls left / right; the operator's skins on the right. Closing shows the equipped one again.
  local OV=8                    -- cards visible in the row
  local OCW,OCH=200,226
  local OPOSE='mgl_fe_squad_lobby_wpn_plr01'
  local function opShow(menu,head,body)
   local ok,m=pcall(OPERATOR.GetLocalPlayerCharacterModels,0,0)
   if not ok or type(m)~='table' then return end
   if head and body then m.headModel=head;m.bodyModel=body end
   pcall(OPERATOR.ShowPlayerCharacters,menu,0,{{characterModels=m,pose=OPOSE,index=0}})
  end
  -- (scrolling fast through the operators loaded a new 3D model on every step: the model is now only shown once the
  -- focus has stayed on an operator / skin for 8 ticks, G.opPrevTick from G.loTick)
  local function opPreview(op,sk)
   if not op or not sk or not sk.bodyModel or not G.opFor then return end
   local key=tostring(op.ref)..'|'..tostring(sk.ref)
   if G.opPrevKey==key then G.opPrevWant=nil return end
   if not G.opPrevWant or G.opPrevWant.key~=key then G.opPrevWant={key=key,head=sk.headModel,body=sk.bodyModel,n=0} end
  end
  function G.opPrevTick()
   local w=G.opPrevWant if not w then return end
   if not G.opRoot or not G.opFor then G.opPrevWant=nil return end
   w.n=w.n+1
   if w.n>=8 then G.opPrevWant=nil;G.opPrevKey=w.key;opShow(G.opFor,w.head,w.body) end
  end
  function G.opClose()
   local o=G.opRoot;G.opRoot=nil;G.navFocus.op=nil;if o then pcall(function() o:RemoveFromParent() end) end
   if G.pcRoot then pcall(G.pcRoot.SetAlpha,G.pcRoot,1) end
   if G.opPrevKey and G.opFor then opShow(G.opFor) end
   if G.opFor then local pw=G.opFor.PleaseWait if pw then if pw._wzmPin=='op' then G.nfUnpin(pw,'op',G.opPwA) elseif G.opPwA~=nil and not pw._wzmPin then pcall(pw.SetAlpha,pw,G.opPwA) end end end G.opPwA=nil
   G.opPrevKey=nil;G.opFor=nil;G.opPrevWant=nil
  end
  -- the page's full-screen root is a button: a tap on an empty spot of it (or where a button was a moment ago, e.g. the
  -- > arrow that goes away at the end of the row while it is tapped fast) went to the root, and LUI then ran the
  -- page's first button = the PLAY tab: the page closed by itself. The root now swallows those taps.
  local function opSwallow(o)
   o:registerEventHandler('button_action',function() return true end)
   o:registerEventHandler('button_action_disable',function() return true end)
  end
  local function opBuild()
   local menu=G.opFor if not menu then return end
   local old=G.opRoot;G.opRoot=nil
   if old then pcall(function() old:RemoveFromParent() end) end
   local st=G.op local list=opList(st.side) local n=#list
   st.idx=math.max(1,math.min(st.idx,math.max(n,1)))
   if st.mode=='fin' and list[st.idx] then return G.opFinBuild(menu,list[st.idx]) end
   local o=LUI.UIButton.new();o.id='WZMOperators';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
   opSwallow(o)
   G.navItems[o]={}
   tabBar(o,3)
   R(o,-960,-452,620,90,0,0.45)
   if st.side==2 then T(o,'WARZONE OPERATORS',-930,-420,600,34,26,true,WHT) R(o,-930,-382,170,5,ACC,1) end   -- [section] no factions
   for i,t in ipairs(st.side==2 and {} or {'SPECGRU','KORTAC'}) do
    local sel=(i-1)==st.side
    T(o,t,-930+(i-1)*260,-420,240,34,26,true,sel and WHT or GRY)
    if sel then R(o,-930+(i-1)*260,-382,170,5,ACC,1) end
    local side=i-1
    H(o,o,'WZMOpTab'..i,-930+(i-1)*260,-430,240,60,function() if st.side~=side then st.side=side;st.idx=1;st.left=0;st.mode='grid';st.sidx=nil;opBuild() end end)
   end
   local eq=eqOp(st.side)
   local op=list[st.idx]
   -- the focused operator's name
   if op then
    -- above the row of cards, on the left
    R(o,-960,58,700,146,0,0.6)
    T(o,opName(op),-930,70,660,64,58,true,WHT)
    T(o,U(L(op.factionRef)),-930,140,400,28,22,true,GRY)
    if op.ref==eq then T(o,'EQUIPPED',-930,172,300,26,20,true,ACC) end
    -- the operator's finishing moves (FINISHERS page)
    R(o,-500,140,220,52,PNL,0.95);R(o,-500,140,6,52,ACC,1)
    T(o,'FINISHERS',-484,152,150,28,24,true,WHT);T(o,'Y',-330,154,40,26,22,false,ACC)
    H(o,o,'WZMOpFinBtn',-500,140,220,52,function() G.opFinOpen() end)
   end
   -- skins (right)
   local sk=op and opSkins(op) or {} local cur=op and eqSkin(op)
   if op then
    if not st.sidx then st.sidx=1 for j,s in ipairs(sk) do if s.ref==cur then st.sidx=j end end end
    st.sidx=math.max(1,math.min(st.sidx,math.max(#sk,1)))
    local SV=6 local stop=st.stop or 1
    if st.sidx<stop then stop=st.sidx elseif st.sidx>stop+SV-1 then stop=st.sidx-SV+1 end
    stop=math.max(1,math.min(stop,math.max(1,#sk-SV+1)));st.stop=stop
    R(o,560,-430,380,600,0,0.55)
    T(o,'SKINS',580,-420,200,30,24,true,st.mode=='skin' and WHT or GRY)
    T(o,#sk>0 and (st.sidx..' / '..#sk) or '',760,-418,160,28,20,false,GRY)
    for k=1,SV do
     local j=stop+k-1 local s=sk[j]
     if s then
      local y=-380+(k-1)*90 local isEq=(s.ref==cur) local foc=(st.mode=='skin' and j==st.sidx)
      R(o,575,y,350,82,foc and 2631720 or PNL,0.95)
      R(o,575,y,6,82,ACC,(isEq or foc) and 1 or 0)
      I(o,s.lootImageLg,589,y+5,72,72)
      T(o,skinName(s),672,y+14,245,28,20,true,(s.isUnlocked==false) and GRY or WHT)
      T(o,isEq and 'EQUIPPED' or ((s.isUnlocked==false) and 'LOCKED' or ''),672,y+46,245,22,16,true,isEq and ACC or GRY)
      local jj=j
      H(o,o,'WZMOpSkin'..k,575,y,350,82,function() if st.mode=='skin' and st.sidx==jj then equipSkin(op,sk[jj]) else st.mode='skin';st.sidx=jj end opBuild() end)
     end
    end
    if #sk==0 then T(o,'NO OTHER SKINS',580,-370,340,28,22,true,GRY) end
    G.tsAdd(o,575,-380,350,SV*90,90,false,function(d)
     local r st.stop,st.sidx,r=G.tsMove(st.stop or 1,st.sidx or 1,d,1,math.max(1,#sk-SV+1),1,#sk) if r~=0 then opBuild() end end)
   end
   -- the row of operators (bottom)
   st.left=st.left or 0
   if st.idx-1<st.left then st.left=st.idx-1 elseif st.idx>st.left+OV then st.left=st.idx-OV end
   st.left=math.max(0,math.min(st.left,math.max(0,n-OV)))
   local rx=-OV*(OCW+12)/2+6 local ry=232
   R(o,-1200,ry-16,2400,OCH+40,0,0.55)
   for k=1,OV do
    local i=st.left+k local p=list[i]
    if p then
     local x=rx+(k-1)*(OCW+12)
     local isEq=(p.ref==eq) local foc=(i==st.idx)
     R(o,x-3,ry-3,OCW+6,OCH+6,foc and WHT or (isEq and ACC or 2631720),1)
     R(o,x,ry,OCW,OCH,PNL,1)
     I(o,opCardImg(p),x,ry,OCW,OCH-40)
     R(o,x,ry+OCH-40,OCW,40,0,0.8)
     T(o,opName(p),x+4,ry+OCH-34,OCW-8,26,20,false,WHT)
     if isEq then R(o,x,ry,OCW,24,ACC,1);T(o,'EQUIPPED',x,ry+3,OCW,20,16,false,DRK) end
     local ii=i
     H(o,o,'WZMOpCell'..k,x,ry,OCW,OCH,function() if st.mode=='grid' and st.idx==ii then equipOp(list[ii]) else st.idx=ii;st.mode='grid';st.sidx=nil;st.stop=1 end opBuild() end)
    end
   end
   -- drag the row left / right (touch scrolling)
   G.tsAdd(o,rx,ry,OV*(OCW+12),OCH,OCW+12,true,function(d)
    local nl=math.max(0,math.min(math.max(0,n-OV),st.left+d)) if nl==st.left then return end
    st.left=nl if st.idx<=st.left then st.idx=st.left+1 elseif st.idx>st.left+OV then st.idx=st.left+OV end
    st.sidx=nil;st.stop=1;opBuild() end)
   -- the arrows stay (dimmed, doing nothing) at the ends of the row: fast taps there must not land on what is under them
   H(o,o,'WZMOpLeft',-960,ry,60,OCH,function() if st.left>0 then st.left=st.left-1;if st.idx>st.left+OV then st.idx=st.left+OV end;st.sidx=nil;opBuild() end end);T(o,'<',-960,ry+OCH/2-24,60,48,44,false,st.left>0 and WHT or 4210752)
   H(o,o,'WZMOpRight',900,ry,60,OCH,function() if st.left<n-OV then st.left=st.left+1;if st.idx<=st.left then st.idx=st.left+1 end;st.sidx=nil;opBuild() end end);T(o,'>',900,ry+OCH/2-24,60,48,44,false,st.left<n-OV and WHT or 4210752)
   T(o,n>0 and (st.idx..' / '..n) or 'NO OPERATORS',-200,ry-46,400,26,20,false,GRY)
   R(o,-1200,488,2400,52,DRK,0.85)
   T(o,st.mode=='skin' and 'A  EQUIP SKIN        UP / DOWN  SKINS        Y  FINISHERS        B  OPERATORS' or (st.side==2 and 'A  EQUIP        LEFT / RIGHT  OPERATORS        UP  SKINS        Y  FINISHERS        LB / RB  TABS        B  BACK' or 'A  EQUIP        LEFT / RIGHT  OPERATORS        UP  SKINS        Y  FINISHERS        LT / RT  FACTION        LB / RB  TABS        B  BACK'),-660,500,1600,28,22,true,14540253)
   if st.mode=='skin' and op then G.navFocus.op='WZMOpSkin'..(st.sidx-(st.stop or 1)+1) else G.navFocus.op='WZMOpCell'..(st.idx-st.left) end
   backButton(o)
   G.opRoot=o;menu:addElement(o)
   if G.pcRoot then pcall(G.pcRoot.SetAlpha,G.pcRoot,0) end
   -- the model in the middle: the focused skin, else the operator's equipped (or first) skin
   if op then
    local s=(st.mode=='skin') and sk[st.sidx] or nil
    if not s then for _,x in ipairs(sk) do if x.ref==cur then s=x end end end
    opPreview(op,s or sk[1])
   end
  end
  function G.opOpen(menu)
   if not menu then return end
   pcall(G.playClose);pcall(G.lanClose)
   G.opFor=menu;G.opPrevKey=nil
   local st=G.op st.mode='grid';st.sidx=nil;st.left=nil
   if G.side then st.side=G.side() end   -- [side] start on the side you play
   if wzSide() then st.side=2 end   -- [section] Warzone: every operator in one list
   -- start on the equipped operator of the current faction
   local eq=eqOp(st.side) for i,o in ipairs(opList(st.side)) do if o.ref==eq then st.idx=i end end
   opBuild()
   G.log[#G.log+1]='log:operators page ('..#opList(0)..' + '..#opList(1)..' operators)'
  end
  -- FINISHERS: the focused operator's finishing moves (executions) as a grid of cards; A / tap equips (written as the
  -- execution's lootIndex into customizationSetup.operatorCustomization[op].execution of groups 3/4/6/7, as the game's
  -- own FINISH MOVE page does; the equipment store saves it). Every finishing move is unlocked for the local profile
  -- (defaultLua.lua: loot category "executions").
  local FC,FR,FW,FH=7,3,246,180
  local function opExecs(op)
   G.opExecT=G.opExecT or {}
   local l=G.opExecT[op.ref]
   -- finishing moves without UI data (name = execution_001's "PUNCTUAL PUNCTURE", picture icon_execution_base, e.g.
   -- jup_mp_execution_dill_01, jup_mp_takedown_strawberry_*) are left out: they showed as copies with a white picture
   if not l then local ok,v=pcall(OPERATOR.GetExecutionsForOperator,op.ref,0) l={}
    for _,e in ipairs(ok and type(v)=='table' and v or {}) do if not (type(e)=='table' and e.icon=='icon_execution_base' and e.ref~='execution_001') then l[#l+1]=e end end
    if #l>0 then G.opExecT[op.ref]=l end end
   return l
  end
  local function execName(e) G.opExecN=G.opExecN or {} local k=tostring(e.ref) local n=G.opExecN[k] if not n then n=U(L(e.name)) if n=='' then n=U(tostring(e.ref)) end G.opExecN[k]=n end return n end
  local function eqExec(op) local r pcall(function() r=OPERATOR.GetEquippedExecutionDetailsByOperatorRef(0,op.ref) end) return type(r)=='table' and r.ref or nil end
  local function equipExec(op,e)
   local v=tonumber(e.lootIndex) or e.lootIndex local n=0
   for _,g in ipairs(opGroups()) do if pcall(function() PLAYER_DATA.IO(0,g).customizationSetup.operatorCustomization[op.ref].execution:set(v) end) then n=n+1 end end
   G.log[#G.log+1]='log:operators: '..tostring(op.ref)..' finisher '..tostring(e.ref)..' ('..tostring(v)..', '..n..' groups)'
  end
  function G.opFinOpen()
   local st=G.op local op=opList(st.side)[st.idx] if not op then return end
   local l=opExecs(op) local eq=eqExec(op)
   st.mode='fin';st.fi=1;st.ftop=0
   for i,e in ipairs(l) do if e.ref==eq then st.fi=i end end
   opBuild()
  end
  function G.opFinBuild(menu,op)
   local st=G.op
   local l=opExecs(op) local n=#l local eq=eqExec(op)
   st.fi=math.max(1,math.min(st.fi or 1,math.max(n,1)))
   local row=math.floor((st.fi-1)/FC)
   st.ftop=st.ftop or 0
   if row<st.ftop then st.ftop=row elseif row>st.ftop+FR-1 then st.ftop=row-FR+1 end
   local o=LUI.UIButton.new();o.id='WZMOperators';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
   opSwallow(o)
   G.navItems[o]={}
   tabBar(o,3)
   -- sub tabs: OPERATORS / FINISHERS
   R(o,-960,-452,620,90,0,0.45)
   for i,t in ipairs({'OPERATORS','FINISHERS'}) do
    local sel=(i==2)
    T(o,t,-930+(i-1)*260,-420,240,34,26,true,sel and WHT or GRY)
    if sel then R(o,-930+(i-1)*260,-382,190,5,ACC,1)
    else H(o,o,'WZMOpFinTab1',-930,-430,240,60,function() st.mode='grid';st.sidx=nil;opBuild() end) end
   end
   local e=l[st.fi]
   R(o,-960,-350,1250,130,0,0.6)
   T(o,opName(op),-930,-340,800,30,24,true,GRY)
   T(o,e and execName(e) or 'NO FINISHERS',-930,-306,1100,60,54,true,WHT)
   if e then T(o,e.ref==eq and 'EQUIPPED' or 'A  EQUIP',-930,-246,400,24,20,true,e.ref==eq and ACC or GRY) end
   T(o,n>0 and (st.fi..' / '..n) or '',700,-250,230,26,22,false,GRY)
   if e then I(o,e.lootImage or e.image,600,-440,330,186) end
   local gx=-math.floor((FC*(FW+12)-12)/2) local gy=-200
   R(o,-1200,gy-14,2400,FR*(FH+12)+16,0,0.55)
   for r=0,FR-1 do for c=0,FC-1 do
    local i=(st.ftop+r)*FC+c+1 local x=l[i]
    if x then
     local px=gx+c*(FW+12) local py=gy+r*(FH+12)
     local isEq=(x.ref==eq) local foc=(i==st.fi)
     R(o,px-3,py-3,FW+6,FH+6,foc and WHT or (isEq and ACC or 2631720),1)
     R(o,px,py,FW,FH,PNL,1)
     I(o,x.lootImage or x.image,px+8,py+4,FW-16,FH-44)
     R(o,px,py+FH-38,FW,38,0,0.8)
     T(o,execName(x),px+4,py+FH-32,FW-8,24,18,false,(x.isUnlocked==false) and GRY or WHT)
     if isEq then R(o,px,py,FW,24,ACC,1);T(o,'EQUIPPED',px,py+3,FW,20,16,false,DRK) end
     local ii=i
     H(o,o,'WZMOpFin'..(r*FC+c+1),px,py,FW,FH,function() if st.fi==ii then equipExec(op,l[ii]) else st.fi=ii end opBuild() end)
    end
   end end
   G.tsAdd(o,gx,gy,FC*(FW+12),FR*(FH+12),FH+12,false,function(d)
    local r st.ftop,st.fi,r=G.tsMove(st.ftop,st.fi,d,0,math.max(0,math.ceil(n/FC)-FR),FC,n) if r~=0 then opBuild() end end)
   if st.ftop>0 then H(o,o,'WZMOpFinUp',880,gy-14,80,60,function() st.ftop=st.ftop-1;st.fi=math.max(1,st.fi-FC);opBuild() end);T(o,'^',880,gy-10,80,48,40,false,WHT) end
   if (st.ftop+FR)*FC<n then H(o,o,'WZMOpFinDown',880,gy+FR*(FH+12)-50,80,60,function() st.ftop=st.ftop+1;st.fi=math.min(n,st.fi+FC);opBuild() end);T(o,'v',880,gy+FR*(FH+12)-46,80,48,40,false,WHT) end
   R(o,-1200,488,2400,52,DRK,0.85)
   T(o,'A  EQUIP        ARROWS  FINISHERS        B  OPERATORS        LB / RB  TABS',-660,500,1600,28,22,true,14540253)
   G.navFocus.op='WZMOpFin'..(st.fi-st.ftop*FC)
   backButton(o)
   G.opRoot=o;menu:addElement(o)
   if G.pcRoot then pcall(G.pcRoot.SetAlpha,G.pcRoot,0) end
   local sk=opSkins(op) local cur=eqSkin(op) local s for _,x in ipairs(sk) do if x.ref==cur then s=x end end
   opPreview(op,s or sk[1])
  end
  local function opEvent(k)
   local st=G.op local list=opList(st.side) local n=#list
   -- the mouse wheel (w = up, W = down): the operator row left / right, the skins and finisher rows up / down
   if k=='w' or k=='W' then
    if st.mode=='grid' then k=(k=='w') and '<' or '>' else k=(k=='w') and 'U' or 'D' end
    if st.mode=='skin' and k=='D' then local op=list[st.idx] if op and (st.sidx or 1)>=#opSkins(op) then return end end
   end
   G.navShown=true
   if st.mode=='fin' then
    local op=list[st.idx] local l=op and opExecs(op) or {}
    if k=='B' or k=='Y' then st.mode='grid';st.sidx=nil;opBuild() return end
    if k=='A' then if op and l[st.fi] then equipExec(op,l[st.fi]) end opBuild() return end
    if k=='l' or k=='r' then return end
    local d=(k=='<' and -1) or (k=='>' and 1) or (k=='U' and -FC) or (k=='D' and FC) or 0
    if d~=0 and #l>0 then local i=st.fi+d if i>=1 and i<=#l then st.fi=i;opBuild() end end
    return
   end
   if k=='Y' and list[st.idx] then G.opFinOpen() return end
   if (k=='l' or k=='r') and st.side==2 then return end
   if k=='l' or k=='r' then local s=(k=='l') and 0 or 1 if s~=st.side then st.side=s;st.idx=1;st.left=0;st.mode='grid';st.sidx=nil;opBuild() end return end
   if st.mode=='skin' then
    local op=list[st.idx] local sk=op and opSkins(op) or {}
    if k=='B' then st.mode='grid';st.sidx=nil;opBuild() return end
    if k=='A' then if sk[st.sidx] then equipSkin(op,sk[st.sidx]) end opBuild() return end
    if k=='D' and (st.sidx or 1)>=#sk then st.mode='grid';st.sidx=nil;opBuild() return end
    local d=(k=='U' and -1) or (k=='D' and 1) or 0
    if d~=0 and #sk>0 then st.sidx=math.max(1,math.min(#sk,(st.sidx or 1)+d));opBuild() end
    return
   end
   if k=='B' then G.opClose() return end
   if k=='A' then if list[st.idx] then equipOp(list[st.idx]);opBuild() end return end
   if k=='U' then if list[st.idx] and #opSkins(list[st.idx])>0 then st.mode='skin';opBuild() end return end
   local d=(k=='<' and -1) or (k=='>' and 1) or 0
   if d==0 or n==0 then return end
   local i=st.idx+d
   if i<1 or i>n then return end
   st.idx=i;st.sidx=nil;st.stop=1;opBuild()
  end

  ------------------------------------------------------------------------------------------------ LOADOUTS
  local NLO=10
  function G.nowMs() local ok,v=pcall(function() return Engine.GetMilliseconds() end) return ok and tonumber(v) or 0 end
  local function loData(i) local ok,v=pcall(LOADOUT.GetLoadoutPlayerData,0,i-1) return ok and v or nil end
  local function get(fn) local ok,v=pcall(fn) if ok then return v end end
  local function loName(lo,i) local n=lo and clean(get(function() return lo.name:get() end)) or '' if n=='' then n='CUSTOM LOADOUT '..i end return U(n) end
  local function wName(lo,s) return (U(clean(get(function() return WEAPON.GetWeaponNameFromWeaponSetup(lo.weaponSetups[s]) end))):gsub('^%s+',''):gsub('%s+$','')) end
  -- a weapon's picture: the colour side view (progression image), else the HUD silhouette
  local function wImg(lo,s)
   local ref=get(function() return lo.weaponSetups[s].weapon:get() end)
   if type(ref)~='string' or ref=='' or ref=='none' then return nil end
   local key='wImg_'..ref local m=G[key]
   if m==nil then
    m=get(function() return WEAPON.GetProgressionImage(ref) end)
    if type(m)~='string' or m=='' or m=='ui_shared_transparent' or m=='white' then m=get(function() return WEAPON.GetImage(ref) end) end
    if type(m)~='string' or m=='white' or m=='ui_shared_transparent' then m=false end
    G[key]=m
   end
   return m or nil
  end
  local function eqRef(lo,s) return get(function() return lo.equipmentSetups[s].equipment:get() end) end
  local function isBR() return get(function() return LOADOUT.GetLoadoutStatsGroup() end)==6 end
  -- [section] the side picked on the start screen fixes the loadout mode: WARZONE = battle royale loadouts only,
  -- MULTIPLAYER = multiplayer loadouts only (nil: no side picked, both as before)
  local function secBR() local sc=G.section and G.section() if sc=='wz' then return true elseif sc=='mp' then return false end return nil end
  local function none(r) return r==nil or r=='' or r=='none' or r=='specialty_null' end
  local function eqInfo(r) if none(r) then return 'NONE',nil end return U(L(get(function() return EQUIPMENT.GetName(r) end))),get(function() return EQUIPMENT.GetImage(r) end) end
  local function perkInfo(r) if none(r) then return 'NONE',nil end return U(L(get(function() return PERK.GetNameByRef(r) end))),get(function() return PERK.GetIconByRef(r) end) end
  local function superInfo(r) if none(r) then return 'NONE',nil end local n=U(L(get(function() return SUPER.GetName(r) end))) if n=='' then n=U(tostring(r)) end return n end
  local function streakInfo(r) if none(r) then return 'NONE',nil end local b=get(function() return STREAK.GetBundleByRef(r) end) if not b then return U(tostring(r)),nil end return U(L(get(function() return STREAK.GetName(b) end))),get(function() return STREAK.GetIcon(b) end) end
  local function dropdowns(menu)
   local mode,lo
   local function w(e,d) if not e or d>18 then return end if e._typeName=='MobileGenericDropdownButton' then local t=U(table.concat(texts(e),' ')) if t:find('MULTIPLAYER',1,true) or t:find('WARZONE',1,true) or t:find('BATTLE ROYALE',1,true) then mode=e else lo=lo or e end end local c=e:getFirstChild() while c do w(c,d+1) c=c:getNextSibling() end end
   w(menu,0) return mode,lo
  end
  -- every dropdown list button in the tree (the mode and the loadout dropdowns have a list each)
  local function listButton(match)
   local hit
   local function w(e,d) if hit or not e or d>30 then return end
    if tostring(e.id):find('MobileGenericDropdownListButton',1,true) then local t=U(table.concat(texts(e),' ')) if t~='' and match(t) then hit=e return end end
    local c=e:getFirstChild() while c do w(c,d+1) c=c:getNextSibling() end end
   w(LUI.primaryRoot,0) return hit
  end
  -- which custom loadout the hidden Gear Up shows (its dropdown text)
  local function hubIdx(menu)
   local _,lo=dropdowns(menu) if not lo then return nil end
   local t=U(table.concat(texts(lo),' '))
   for i=1,NLO do if K(t)==K(loName(loData(i),i)) then return i end end
   local n=tonumber(K(t):match('^CUSTOMLOADOUT(%d+)$')) return n
  end
  function G.loClose()
   pcall(G.pkClose)
   local o=G.loRoot;G.loRoot=nil;G.loFor=nil;G.loAct=nil;G.navFocus.lo=nil
   if o then pcall(function() o:RemoveFromParent() end) end
  end
  local function slot(menu,cont,id) local c=cont and find(menu,cont,0) or menu return c and find(c,id,0) end
  local function loBuild(menu)
   G.loClose()
   local o=LUI.UIElement.new();o.id='WZMLoadouts';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
   G.navItems[o]={}
   local W={}
   R(o,-1200,-540,2400,1080,0,0.86)
   tabBar(o,2)
   W.tab={} G.loSecN=0
   local sb=secBR() W.sb=sb
   if sb~=nil then T(o,sb and 'WARZONE LOADOUTS' or 'MULTIPLAYER LOADOUTS',-930,-422,900,34,28,true,ACC) R(o,-930,-382,200,5,ACC,1) end
   for i,t in ipairs(sb==nil and {'MULTIPLAYER','BATTLE ROYALE'} or {}) do
    W.tab[i]={t=T(o,t,-930+(i-1)*300,-420,280,34,26,true,GRY),u=R(o,-930+(i-1)*300,-382,200,5,ACC,0)}
    local br=(i==2)
    H(o,o,'WZMLoTab'..i,-930+(i-1)*300,-430,280,60,function() if isBR()~=br then G.loKeepBR=br;G.loKeep=1;G.navFocus.lo='WZMLoRow1';G.loAct={kind='mode',br=br,step=0} end end)
   end
   W.rows={}
   for i=1,NLO do
    local y=-360+(i-1)*76
    local bg=R(o,-930,y,420,68,PNL,0.95)
    local bar=R(o,-930,y,6,68,ACC,0)
    W.rows[i]={bg=bg,bar=bar,name=T(o,'',-910,y+6,280,30,26,true,WHT),sub=T(o,'',-910,y+40,280,22,18,true,GRY),icon=I(o,nil,-640,y+9,120,50)}
    local ii=i
    H(o,o,'WZMLoRow'..i,-930,y,420,68,function() G.navFocus.lo='WZMLoRow'..ii;G.loKeep=ii;if G.loCur~=ii then G.loAct={kind='lo',i=ii,step=0};G.loCur=ii end end)
   end
   -- the chosen loadout
   local function card(id,x,y,w,h,label,act)
    R(o,x,y,w,h,PNL,0.95)
    T(o,label,x+20,y+8,w-40,22,18,true,GRY)
    H(o,o,id,x,y,w,h,act)
   end
   local function fwd(cont,id) return function() if G.loAct then return end G.navFocus.lo=G.navFocus.lo press(slot(menu,cont,id)) end end
   for s=1,2 do
    local y=-360+(s-1)*145
    local ws=s-1
    card('WZMLoWeapon'..s,-470,y,890,130,s==1 and 'PRIMARY' or 'SECONDARY',function() G.pkOpen('weapon',ws,'WZMLoWeapon'..s) end)
    W['w'..s]=T(o,'',-450,y+36,560,46,42,true,WHT)
    W['wsub'..s]=T(o,'',-450,y+90,560,26,20,true,GRY)
    W['wi'..s]=I(o,nil,120,y+12,290,106)
    R(o,440,y,490,130,PNL,0.95);R(o,440,y,6,130,ACC,1)
    T(o,'GUNSMITH',460,y+40,450,40,34,true,WHT);T(o,'ATTACHMENTS AND APPEARANCE',460,y+86,450,24,18,true,GRY)
    H(o,o,'WZMLoGunsmith'..s,440,y,490,130,fwd(s==1 and 'PrimaryWeapon' or 'SecondaryWeapon','GunsmithButton'))
   end
   local eqs={{'WZMLoTactical','TACTICAL','equip',-470,450,1},{'WZMLoLethal','LETHAL','equip',-5,450,0},{'WZMLoField','FIELD UPGRADE','field',460,470,0}}
   for k,e in ipairs(eqs) do
    card(e[1],e[4],-70,e[5],120,e[2],function() G.pkOpen(e[3],e[6],e[1]) end)
    W['ei'..k]=I(o,nil,e[4]+20,-38,76,76)
    W['e'..k]=T(o,'',e[4]+110,-20,e[5]-130,36,30,true,WHT)
   end
   -- perks: one tile per slot (2 base, bonus, ultimate, 2 extra)
   R(o,-470,65,890,170,PNL,0.95)
   W.pi={} W.p={} W.pt={}
   local PTL={'BASE PERK','BASE PERK','BONUS PERK','ULTIMATE PERK'}
   for k=1,4 do
    local x=-470+((k-1)%2)*445 local y=65+math.floor((k-1)/2)*85
    R(o,x+2,y+2,441,81,2631720,0.6)
    W.pi[k]=I(o,nil,x+12,y+12,60,60)
    W.pt[k]=T(o,PTL[k],x+86,y+10,330,20,15,true,GRY)
    W.p[k]=T(o,'',x+86,y+34,340,30,22,true,WHT)
    local kk=k
    H(o,o,'WZMLoPerk'..k,x,y,445,85,function() G.pkOpen('perk',kk,'WZMLoPerk'..kk) end)
   end
   R(o,440,65,490,170,PNL,0.95)
   T(o,'KILLSTREAKS',460,73,450,22,18,true,GRY)
   W.ki={} W.k={}
   for k=1,3 do
    local y=98+(k-1)*45 W.ki[k]=I(o,nil,460,y,40,40);W.k[k]=T(o,'',512,y+8,400,28,22,true,WHT)
    local kk=k
    H(o,o,'WZMLoStreak'..k,440,y-2,490,45,function() G.pkOpen('streak',kk,'WZMLoStreak'..kk) end)
   end
   W.kx=T(o,'',460,140,450,26,20,true,GRY)
   W.msg=T(o,'',-930,446,1860,30,22,false,15000660)   -- [perkfree] perk set message
   R(o,-1200,488,2400,52,DRK,0.85)
   T(o,sb==nil and 'A  SELECT        LT / RT  MULTIPLAYER / BATTLE ROYALE        LB / RB  TABS        B  BACK' or 'A  SELECT        LB / RB  TABS        B  BACK',sb==nil and -660 or -330,500,1600,28,22,true,14540253)
   backButton(o)
   G.loW=W;G.loRoot=o;G.loFor=menu
   G.loCur=hubIdx(menu) or 1
   G.navFocus.lo='WZMLoRow'..G.loCur
   menu:addElement(o)
   G.log[#G.log+1]='log:loadouts page built ('..(isBR() and 'battle royale' or 'multiplayer')..', loadout '..G.loCur..')'
  end
  local function loUpdate(menu)
   local W=G.loW if not W then return end
   if secBR()~=W.sb and not G.loAct then loBuild(menu) W=G.loW if not W then return end end   -- [section] side changed: new header
   local br=isBR()
   for i=1,#W.tab do local sel=(i==2)==br setC(W.tab[i].t,sel and WHT or GRY);setA(W.tab[i].u,sel and 1 or 0) end
   do local want=secBR()   -- [section] wrong mode (e.g. the side was switched): switch the hidden Gear Up over
    if want~=nil and br~=want and not G.loAct and (G.loSecN or 0)<4 then G.loSecN=(G.loSecN or 0)+1
     G.loKeepBR=want;G.loKeep=1;G.navFocus.lo='WZMLoRow1';G.loAct={kind='mode',br=want,step=0}
     G.log[#G.log+1]='log:loadouts: side '..(want and 'warzone' or 'multiplayer')..', switching the loadout mode' end end
   if not G.loAct then local h=hubIdx(menu) if h then G.loCur=h end end
   local cur=G.loCur or 1
   for i=1,NLO do local lo=loData(i) local r=W.rows[i]
    setT(r.name,loName(lo,i));setT(r.sub,lo and (wName(lo,0)..'  |  '..wName(lo,1)) or '')
    setA(r.bar,i==cur and 1 or 0);setC(r.bg,i==cur and 2631720 or PNL);setImg(r.icon,lo and wImg(lo,0) or nil)
   end
   local lo=loData(cur) if not lo then return end
   for s=1,2 do
    setT(W['w'..s],wName(lo,s-1));setImg(W['wi'..s],wImg(lo,s-1))
    local t=texts(slot(menu,s==1 and 'PrimaryWeapon' or 'SecondaryWeapon','WeaponButton'))
    local sub={} for _,v in ipairs(t) do if U(v)~=wName(lo,s-1) then sub[#sub+1]=U(v) end end
    setT(W['wsub'..s],G.loAct and '' or table.concat(sub,'   |   '))
   end
   local n,i=eqInfo(eqRef(lo,1)) setT(W.e1,n);setImg(W.ei1,i)
   n,i=eqInfo(eqRef(lo,0)) setT(W.e2,n);setImg(W.ei2,i)
   do local r=get(function() return lo.fieldUpgrades[0]:get() end) setT(W.e3,superInfo(r));setImg(W.ei3,(not none(r)) and get(function() return SUPER.GetImage(r) end) or nil) end
   do local pp=G.loPerks and G.loPerks(lo) or {} for k=1,4 do local pn,pi=perkInfo(pp[k]) setT(W.p[k],pn);setImg(W.pi[k],pi) end end
   if W.msg then local m=G.loMsg local on=false
    if m then m.n=(m.n or 0)+1 if (m.at or 0)>0 then on=(G.nowMs()-m.at)<12000 else on=m.n<60 end end
    setT(W.msg,on and m.t or '') if m and not on then G.loMsg=nil end end
   if br then
    for k=1,3 do setT(W.k[k],'');setImg(W.ki[k],nil) end
    setT(W.kx,'NOT USED IN BATTLE ROYALE')
   else
    setT(W.kx,'')
    for k=1,3 do local sn,si=streakInfo(get(function() return PLAYER_DATA.IO(0,LOADOUT.GetLoadoutStatsGroup()).squadMembers.killstreakSetups[k-1].killstreak:get() end)) setT(W.k[k],sn);setImg(W.ki[k],si) end
   end
   -- the hub's own widgets stay hidden (it re-shows some of them when it refreshes)
   if not G.loAct then local c=menu:getFirstChild() while c do if c~=G.loRoot and c~=G.pkRoot then hide(c) end c=c:getNextSibling() end end
  end
  -- switch the hidden Gear Up (mode / loadout dropdowns): open the dropdown, next tick press the list entry
  local function loActTick(menu)
   local a=G.loAct if not a then return end
   a.tries=(a.tries or 0)+1
   if a.tries>15 then G.loAct=nil;G.log[#G.log+1]='log:loadouts: switch gave up ('..a.kind..')' return end
   local mode,lo=dropdowns(menu)
   if a.step==0 then
    -- the dropdown only opens while it takes input: give it back to the dropdown and its containers (hidden again after)
    local dd=(a.kind=='mode') and mode or lo
    local e=dd while e and e~=menu do
     if e._wzmLoHid then e._wzmLoHid=nil for _,f in ipairs({'SetHandleMouseTree','SetHandleTouchTree','SetHandleMouse'}) do if e[f] then pcall(e[f],e,true) end end if e.SetFocusable then pcall(e.SetFocusable,e,true) end end
     e=e:getParent() end
    press(dd);a.step=1 return
   end
   local b
   if a.kind=='mode' then b=listButton(function(t) if a.br then return t:find('WARZONE',1,true) or t:find('BATTLE ROYALE',1,true) end return t:find('MULTIPLAYER',1,true) end)
   else local want=K(loName(loData(a.i),a.i)) b=listButton(function(t) return K(t)==want end) end
   if b then press(b);G.loAct=nil
    if a.kind=='mode' then G.loCur=1 if G.loKeep and G.loKeep~=1 then G.loAct={kind='lo',i=G.loKeep,step=0};G.loCur=G.loKeep end end
    G.log[#G.log+1]='log:loadouts: '..(a.kind=='mode' and (a.br and 'battle royale' or 'multiplayer') or ('loadout '..a.i))
   end
  end
  ------------------------------------------------------------------------------------------------ OUR PICKERS
  -- Every LOADOUTS slot opens our own picker on top of the page (no mobile menu): weapons by class (WEAPON.EquipBaseWeapon,
  -- the same call the game's variant menu makes: it resets the setup with the default parts), tactical / lethal
  -- (EQUIPMENT.SetEquippedEquipment), field upgrade, perks and killstreaks (written straight into the loadout's player
  -- data; the equipment store saves them). Perks: free choice for each slot (2 base, bonus, ultimate) plus 2 extra slots
  -- (extraPerks[1..2], the game keeps them in every loadout but the mobile menu never fills them).
  local PC,PR=5,4
  local PCW,PCH=356,152
  G.pk=G.pk or {}
  local WCLS={{'ar','ASSAULT RIFLES'},{'sm','SMGS'},{'sh','SHOTGUNS'},{'lm','LMGS'},{'br','BATTLE RIFLES'},{'dm','MARKSMAN'},{'sn','SNIPERS'},{'pi','PISTOLS'},{'la','LAUNCHERS'},{'me','MELEE'}}
  local function wList()
   if G.pkW then return G.pkW end
   local rank={} for i,c in ipairs(WCLS) do rank[c[1]]=i end
   local l,seen={},{}
   local ok,all=pcall(WEAPON.GetAllWeapons,0)
   for _,v in ipairs(ok and type(all)=='table' and all or {}) do
    local base
    pcall(function() for _,b in pairs(v.bundleData) do if type(b)=='string' and b~='' and not b:find('_mp$') then base=b end end end)
    local cls=base and base:match('_(%a%a)_%w+$')
    if base and cls and rank[cls] and not seen[base] then
     seen[base]=true
     local n=U(clean(get(function() return WEAPON.GetName(base) end))) if n=='' then n=U(base) end
     local m=get(function() return WEAPON.GetProgressionImage(base) end)
     if type(m)~='string' or m=='' or m=='white' or m=='ui_shared_transparent' then m=get(function() return WEAPON.GetImage(base) end) end
     if m=='white' then m=nil end
     l[#l+1]={ref=base,name=n,img=m,cls=cls,wide=true}
    end
   end
   table.sort(l,function(a,b) if a.cls~=b.cls then return rank[a.cls]<rank[b.cls] end return a.name<b.name end)
   if #l>0 then G.pkW=l end
   return l
  end
  local function eqList(slot)
   G.pkE=G.pkE or {}
   if G.pkE[slot] then return G.pkE[slot] end
   local prev=get(function() return EQUIPMENT.GetEquipmentIndex(0) end)
   pcall(EQUIPMENT.SetEquipmentIndex,0,slot)
   local ok,d=pcall(EQUIPMENT.GetEquipmentsData,0)
   if prev~=nil then pcall(EQUIPMENT.SetEquipmentIndex,0,prev) end
   local l={}
   for _,v in ipairs(ok and type(d)=='table' and d or {}) do local n,i=eqInfo(v.ref) l[#l+1]={ref=v.ref,name=n,img=v.image or i} end
   if #l==0 then
    -- EQUIPMENT.GetEquipmentsData needs the game's equipment menu; outside it: the loot definitions (type 5)
    local ORDER={[0]={'equip_frag','equip_semtex','equip_molotov','equip_thermite','equip_c4','equip_claymore','equip_at_mine','equip_bunkerbuster','equip_throwing_knife'},
                 [1]={'equip_flash','equip_concussion','equip_smoke','equip_shockstick','equip_decoy','equip_binoculars','equip_adrenaline','equip_hb_sensor','equip_snapshot_grenade','equip_gas_grenade'}}
    local have={} local ok2,defs=pcall(LOOT.GetItemsDefsForType,5)
    for _,v in ipairs(ok2 and type(defs)=='table' and defs or {}) do if v.ref and v.isUnlocked~=false then have[v.ref]=clean(v.localizedName) end end
    for _,r in ipairs(ORDER[slot] or {}) do if have[r] then local n,i=eqInfo(r) if n=='' or n=='NONE' then n=U(have[r]) end l[#l+1]={ref=r,name=n,img=i} end end
   end
   if #l>0 then G.pkE[slot]=l end
   return l
  end
  local function fuList()
   if G.pkF then return G.pkF end
   local ok,d=pcall(SUPER.GetAllFieldUpgrades,0) local l={}
   for _,v in ipairs(ok and type(d)=='table' and d or {}) do l[#l+1]={ref=v.ref,name=superInfo(v.ref),img=get(function() return SUPER.GetImage(v.ref) end)} end
   if #l>0 then G.pkF=l end
   return l
  end
  local function perkAll()
   if G.pkP then return G.pkP end
   local l,seen={},{}
   for i=0,250 do
    local ok,r=pcall(PERK.GetBundleRefForIndex,i)
    if not ok or r==nil then if i>40 then break end
    elseif type(r)=='string' and not none(r) and not seen[r] then
     seen[r]=true
     local ic=get(function() return PERK.GetIconByRef(r) end) local ty=tonumber(get(function() return PERK.GetTypeByRef(r) end))
     if type(ic)=='string' and ic:find('mgl_ui_icon_perks',1,true) and ty and ty>=1 and ty<=3 then
      local n=perkInfo(r) l[#l+1]={ref=r,name=n,img=ic,ty=ty}
     end
    end
   end
   table.sort(l,function(a,b) if a.ty~=b.ty then return a.ty<b.ty end return a.name<b.name end)
   if #l>0 then G.pkP=l end
   return l
  end
  -- Perks are perk packages: loadouts[i].equippedPerkPackageIndex 0..4 = the game's default packages, 5..9 = the 5
  -- custom packages (customPerkPackage[0..4].perks[0..3] + name, per stats group). In a match only the package counts
  -- (loadoutPerks / extraPerks are ignored). A perk change: the loadout gets the package that holds exactly its 4 perks
  -- (a default one, or a custom one with the same perks), else its own custom package (when no other loadout uses it),
  -- else a free custom package.
  local function pkgIdx(lo) return tonumber(get(function() return lo.equippedPerkPackageIndex:get() end)) or 0 end
  local function pkgPerks(idx)
   -- (PERK.GetPerkPackageData answers with a default package for a custom index on mobile: read custom ones directly)
   local t={} local ok,d
   if idx>=5 then ok,d=pcall(PERK.GetPerkPackageDataFromPlayerData,0,idx-5) else ok,d=pcall(PERK.GetPerkPackageData,0,idx) end
   if ok and type(d)=='table' and type(d.perks)=='table' then for k=1,4 do t[k]=d.perks[k] end end
   return t
  end
  -- [perkshare] (#0073, 2026-12-16) 10 loadouts, 5 custom packages: when all 5 are taken the last one (index 9, named
  -- 'SHARED') serves every loadout that has no package of its own. Such a loadout's perks are kept in the loadout itself
  -- (loadoutPerks[0..2] + extraPerks[0]); the one selected on the loadouts page is written into the package (G.perkSync).
  -- Not in a match: the server keeps the packages it read at the match start (tested: 12 switches with the package
  -- rewritten just before gave other loadouts' perks), so there every loadout on the shared package has the perks of the
  -- one selected before the match, and the in-match page shows exactly that.
  local SHI=9
  local function perkPd() return PLAYER_DATA.IO(0,get(function() return LOADOUT.GetLoadoutStatsGroup() end) or 3) end
  local function perkShared() return get(function() return perkPd().customPerkPackage[SHI-5].name:get() end)=='SHARED' end
  local function recNode(lo,q) if q<=3 then return lo.loadoutPerks[q-1] end return lo.extraPerks[0] end
  local function recGet(lo) local t={} for q=1,4 do t[q]=get(function() return recNode(lo,q):get() end) end return t end
  local function recSet(lo,t) for q=1,4 do pcall(function() local n,v=recNode(lo,q),t[q] or 'specialty_null' if n:get()~=v then n:set(v) end end) end end
  local function loPerks(lo) local x=pkgIdx(lo) if x==SHI and perkShared() then return recGet(lo) end return pkgPerks(x) end
  -- the shared package gets this loadout's perks (nothing to do for a loadout with its own / a default package)
  function G.perkMat(i)
   local lo=i and loData(i) if not lo or pkgIdx(lo)~=SHI or not perkShared() then return false end
   local t,pk,n=recGet(lo),perkPd().customPerkPackage[SHI-5].perks,0
   for q=1,4 do pcall(function() local v=t[q] or 'specialty_null' if pk[q-1]:get()~=v then pk[q-1]:set(v);n=n+1 end end) end
   if n>0 then G.log[#G.log+1]='log:loadouts: shared perk set = loadout '..i..' ('..table.concat({tostring(t[1]),tostring(t[2]),tostring(t[3]),tostring(t[4])},' ')..')' end
   return true
  end
  G.pkgPerks=pkgPerks;G.pkgIdx=pkgIdx;G.loPerks=loPerks
  local function perkSet(lo,k,ref)
   local grp=get(function() return LOADOUT.GetLoadoutStatsGroup() end) or 3
   local pd=PLAYER_DATA.IO(0,grp)
   local want=loPerks(lo) want[k]=ref
   local sh=perkShared() local last=sh and 3 or 4   -- [perkshare] the shared package belongs to no loadout
   local function same(t) for j=1,4 do if t[j]~=want[j] then return false end end return true end
   local function cust(j) local t={} for q=1,4 do t[q]=get(function() return pd.customPerkPackage[j].perks[q-1]:get() end) end return t end
   local mine=pkgIdx(lo)
   -- [perkfree] (#0073) the other loadouts are told apart by their number: loData() hands out a new object per call,
   -- so `l~=lo` counted the edited loadout as a user of its own package and its own custom set was never reused
   local me=G.loCur or 1
   local function count() local u={} for i=0,NLO-1 do local l=loData(i+1) if l and i+1~=me then local x=pkgIdx(l) u[x]=(u[x] or 0)+1 end end return u end
   local users=count()
   local pick
   local defs={}
   for i=0,4 do local ok,d=pcall(PERK.GetDefaultPerkPackageForIndex,i) if ok and type(d)=='table' and type(d.perks)=='table' then defs[i]={d.perks[1],d.perks[2],d.perks[3],d.perks[4]} if same(defs[i]) then pick=i end end end
   if not pick then for j=0,last do if same(cust(j)) then pick=5+j end end end
   local function own() return mine>=5 and mine<=5+last and not users[mine] end
   if not pick and not own() then
    local free=false for j=0,last do if not users[5+j] then free=true end end
    if not free then
     -- [perkfree] none free: free some without changing any loadout's perks. A custom set equal to a default set ->
     -- its loadouts use the default one; two custom sets with the same perks -> their loadouts share the first one.
     local function eq(a,b) for q=1,4 do if a[q]~=b[q] then return false end end return true end
     local cs,remap,any={},{},false for j=0,last do cs[j]=cust(j) end
     for j=0,last do
      for i=0,4 do if not remap[5+j] and defs[i] and eq(cs[j],defs[i]) then remap[5+j]=i end end
      for j2=0,j-1 do if not remap[5+j] and not remap[5+j2] and eq(cs[j],cs[j2]) then remap[5+j]=5+j2 end end
      if remap[5+j] then any=true end
     end
     if any then
      local n=0
      for i=0,NLO-1 do local l=loData(i+1) if l then local x=pkgIdx(l) if remap[x] then pcall(function() l.equippedPerkPackageIndex:set(remap[x]) end) n=n+1 end end end
      G.log[#G.log+1]='log:loadouts: perk sets merged ('..n..' loadout(s) moved to an identical set)'
      users=count() mine=pkgIdx(lo)
     end
    end
   end
   if not pick then
    local slot
    if own() then slot=mine-5 end
    if not slot then for j=0,last do if not users[5+j] then slot=j break end end end
    if slot then
     for q=1,4 do local r=want[q] pcall(function() pd.customPerkPackage[slot].perks[q-1]:set(r or 'specialty_null') end) end
     pcall(function() pd.customPerkPackage[slot].name:set('CUSTOM '..(slot+1)) end)
     pick=5+slot
    else
     -- [perkshare] every package is taken: the last one becomes the shared one; the loadouts on it take its perks along
     if not sh then
      local c=cust(SHI-5) for i=1,NLO do local l=loData(i) if l and pkgIdx(l)==SHI then recSet(l,c) end end
      pcall(function() pd.customPerkPackage[SHI-5].name:set('SHARED') end) sh=true
      G.log[#G.log+1]='log:loadouts: all custom perk sets taken, the last one is shared now'
     end
     pick=SHI
     G.loMsg={t='ALL CUSTOM PERK SETS ARE TAKEN: SELECT THIS LOADOUT BEFORE THE MATCH TO PLAY WITH THESE PERKS, SWITCHING TO IT IN A MATCH DOES NOT LOAD THEM',at=G.nowMs()}
    end
   end
   pcall(function() lo.equippedPerkPackageIndex:set(pick) end)
   recSet(lo,want)   -- the loadout's own record (the mobile Gear Up reads it too)
   if sh then
    if pick==SHI then G.perkMat(me)
    elseif not users[SHI] then pcall(function() pd.customPerkPackage[SHI-5].name:set('CUSTOM '..(SHI-4)) end) end   -- nobody shares it any more
   end
   return true,'package '..pick
  end
  local function streakList()
   if G.pkS then return G.pkS end
   local ok,d=pcall(STREAK.GetStreaksData,0) local l={}
   for _,v in ipairs(ok and type(d)=='table' and d or {}) do
    local n=U(clean(get(function() return LocalizeString(v.name) end))) if n=='' then n=U(tostring(v.ref)) end
    l[#l+1]={ref=v.ref,name=n,img=v.icon,sub=tostring(v.kills or '')..' KILLS'}
   end
   if #l>0 then G.pkS=l end
   return l
  end
  local function streakNode(k) return PLAYER_DATA.IO(0,LOADOUT.GetLoadoutStatsGroup()).squadMembers.killstreakSetups[k-1].killstreak end
  -- what the picker shows: its title, items (filtered by the tab), the equipped ref, and how to equip
  local function pkSpec()
   local st=G.pk local lo=loData(G.loCur or 1) if not lo then return nil end
   if st.kind=='weapon' then
    local all=wList() local tabs={{nil,'ALL'}} local have={}
    for _,w in ipairs(all) do have[w.cls]=true end
    for _,c in ipairs(WCLS) do if have[c[1]] then tabs[#tabs+1]=c end end
    st.tab=math.max(1,math.min(st.tab or 1,#tabs))
    local cls=tabs[st.tab][1] local l={}
    for _,w in ipairs(all) do if not cls or w.cls==cls then l[#l+1]=w end end
    return {title=st.slot==0 and 'PRIMARY WEAPON' or 'SECONDARY WEAPON',items=l,tabs=tabs,
     cur=get(function() return lo.weaponSetups[st.slot].weapon:get() end),
     equip=function(it) local ok,err=pcall(WEAPON.EquipBaseWeapon,lo.weaponSetups[st.slot],it.ref) return ok,err end}
   elseif st.kind=='equip' then
    return {title=st.slot==0 and 'LETHAL' or 'TACTICAL',items=eqList(st.slot),cur=eqRef(lo,st.slot),
     equip=function(it)
      pcall(EQUIPMENT.SetEquippedEquipment,0,(G.loCur or 1)-1,st.slot,it.ref)
      if eqRef(lo,st.slot)~=it.ref then return pcall(function() lo.equipmentSetups[st.slot].equipment:set(it.ref) end) end
      return true end}
   elseif st.kind=='field' then
    return {title='FIELD UPGRADE',items=fuList(),cur=get(function() return lo.fieldUpgrades[0]:get() end),
     equip=function(it) return pcall(function() lo.fieldUpgrades[0]:set(it.ref) end) end}
   elseif st.kind=='perk' then
    local k=st.slot local l={}
    local want=(k<=2 and 1) or (k==3 and 2) or 3
    -- the perks in the other slots are left out (one perk once)
    local cur=loPerks(lo) local used={} for j=1,4 do if j~=k and cur[j] then used[cur[j]]=true end end
    for _,p in ipairs(perkAll()) do if p.ty==want and not used[p.ref] then l[#l+1]=p end end
    local tl={'BASE PERK 1','BASE PERK 2','BONUS PERK','ULTIMATE PERK'}
    return {title=tl[k],items=l,cur=cur[k],equip=function(it) return perkSet(lo,k,it.ref) end}
   elseif st.kind=='streak' then
    local k=st.slot
    return {title='KILLSTREAK '..k,items=streakList(),cur=get(function() return streakNode(k):get() end),
     equip=function(it)
      -- a streak already in another slot swaps places with this slot's streak
      local mine=get(function() return streakNode(k):get() end)
      for j=1,3 do if j~=k and get(function() return streakNode(j):get() end)==it.ref then pcall(function() streakNode(j):set(mine or 'none') end) end end
      return pcall(function() streakNode(k):set(it.ref) end) end}
   end
  end
  function G.pkClose()
   local o=G.pkRoot;G.pkRoot=nil;G.navFocus.pk=nil;if o then pcall(function() o:RemoveFromParent() end) end
   if G.loRoot then pcall(G.loRoot.SetAlpha,G.loRoot,1) end
   -- the weapon picker's 3D model: the hub puts its operator (and the loadout's weapon) back
   if G.pkPrevRef then G.pkPrevRef=nil local m=G.pkFor if m then pcall(function() m:processEvent({name='new_loadout_selected_hub',controller=0}) end) end end
   G.pkFor=nil
  end
  local pkEquip,pkBuild
  -- Weapon picker: one list on the left, the focused weapon as a 3D model in the Gear Up scene on the right
  -- (MobileItemPreview.BuildViewer, as the game's own weapon menus do; the model's offsets are moved right while the
  -- picker is open). Closing fires the hub's new_loadout_selected_hub, which brings the operator back.
  G.pkShift=G.pkShift or {14,4,8}
  local WR=11
  local function pkPreview(ref)
   if not ref or G.pkPrevRef==ref then return end
   G.pkPrevRef=ref
   local M=rawget(_G,'MobileItemPreview') if type(M)~='table' then return end
   if M.SendPreviewUpdateCommandToServer~=G.spuWrap then
    local orig=M.SendPreviewUpdateCommandToServer
    G.spuWrap=function(a,b,c,...)
     if G.pkRoot and G.pk and G.pk.kind=='weapon' and type(c)=='table' then local s=G.pkShift c={x=(c.x or 0)+s[1],y=(c.y or 0)+s[2],z=(c.z or 0)+s[3]} end
     return orig(a,b,c,...)
    end
    pcall(rawset,M,'SendPreviewUpdateCommandToServer',G.spuWrap)
   end
   local ok,t=pcall(WEAPON.GenerateWeaponTableFromRef,ref)
   if ok and type(t)=='table' and G.loRoot then pcall(M.BuildViewer,G.loRoot,0,{type=2,weaponTable=t},{allowRotation=true}) end
  end
  local function pkBuildW(menu,sp)
   local st=G.pk local list=sp.items local n=#list
   st.idx=math.max(1,math.min(st.idx or 1,math.max(n,1)))
   local o=LUI.UIButton.new();o.id='WZMPicker';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
   G.navItems[o]={}
   -- left: the list
   R(o,-1200,-540,900,1080,0,0.82)
   R(o,-1200,-540,2400,86,DRK,0.9);R(o,-1200,-456,2400,4,15000660,1)
   T(o,'LOADOUTS  /  '..U(loName(loData(G.loCur or 1),G.loCur or 1)),-930,-515,1200,36,30,true,ACC)
   T(o,sp.title,-930,-440,600,50,46,true,WHT)
   -- class: < NAME > (LB / RB)
   local tab=sp.tabs[st.tab]
   R(o,-930,-376,610,54,PNL,0.95)
   T(o,'<',-930,-368,60,40,30,false,WHT);T(o,'>',-380,-368,60,40,30,false,WHT)
   T(o,tab[2],-870,-366,490,36,26,false,WHT)
   H(o,o,'WZMPkPrev',-930,-376,80,54,function() G.pkEvent('L') end)
   H(o,o,'WZMPkNext',-400,-376,80,54,function() G.pkEvent('R') end)
   local maxTop=math.max(0,n-WR)
   st.top=st.top or 0
   if st.idx-1<st.top then st.top=st.idx-1 elseif st.idx>st.top+WR then st.top=st.idx-WR end
   st.top=math.max(0,math.min(st.top,maxTop))
   for k=1,WR do
    local i=st.top+k local it=list[i]
    if it then
     local y=-288+(k-1)*64
     local isEq=(it.ref==sp.cur) local foc=(i==st.idx)
     R(o,-930,y,610,58,foc and 2631720 or PNL,foc and 1 or 0.9)
     R(o,-930,y,6,58,ACC,(foc or isEq) and 1 or 0)
     I(o,it.img,-912,y+6,138,46)
     T(o,it.name,-760,y+13,330,32,26,true,foc and WHT or 14540253)
     if isEq then T(o,'EQUIPPED',-430,y+19,100,22,16,false,ACC) end
     local ii=i
     H(o,o,'WZMPkCell'..k,-930,y,610,58,function() if st.idx==ii then pkEquip() else st.idx=ii;pkBuild() end end)
    end
   end
   G.tsAdd(o,-930,-288,610,WR*64,64,false,function(d)
    local r st.top,st.idx,r=G.tsMove(st.top,st.idx,d,0,maxTop,1,n) if r~=0 then pkBuild() end end)
   if st.top>0 then T(o,'^',-930,-302,610,20,18,false,GRY) end
   if st.top<maxTop then T(o,'v',-930,-288+WR*64-2,610,20,18,false,GRY) end
   T(o,n>0 and (st.idx..' / '..n) or 'NOTHING TO PICK',-930,-288+WR*64+18,610,24,18,false,GRY)
   -- right: the focused weapon's name (the model is in the scene behind)
   local it=list[st.idx]
   if it then
    T(o,it.name,-240,-440,1170,56,52,true,WHT)
    local cn='' for _,c in ipairs(WCLS) do if c[1]==it.cls then cn=c[2] end end
    T(o,cn..((it.ref==sp.cur) and '   |   EQUIPPED' or ''),-240,-380,1170,28,22,true,(it.ref==sp.cur) and ACC or GRY)
    if it.ref~=sp.cur then R(o,-240,-330,270,60,ACC,1);T(o,'EQUIP',-240,-318,270,36,30,false,DRK)
     H(o,o,'WZMPkEquip',-240,-330,270,60,function() pkEquip() end) end
   end
   R(o,-1200,488,2400,52,DRK,0.85)
   T(o,'A  EQUIP        LB / RB  CLASS        B  BACK',-660,500,1600,28,22,true,14540253)
   G.navFocus.pk='WZMPkCell'..(st.idx-st.top)
   backButton(o)
   G.pkRoot=o;menu:addElement(o)
   if G.loRoot then pcall(G.loRoot.SetAlpha,G.loRoot,0) end
   if it then pkPreview(it.ref) end
  end
  pkBuild=function()
   local menu=G.pkFor if not menu then return end
   local old=G.pkRoot;G.pkRoot=nil
   if old then pcall(function() old:RemoveFromParent() end) end
   local st=G.pk local sp=pkSpec() if not sp then return end
   if st.kind=='weapon' then return pkBuildW(menu,sp) end
   local list=sp.items local n=#list
   st.idx=math.max(1,math.min(st.idx or 1,math.max(n,1)))
   local o=LUI.UIButton.new();o.id='WZMPicker';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
   G.navItems[o]={}
   R(o,-1200,-540,2400,1080,0,1)
   R(o,-1200,-540,2400,86,DRK,0.95);R(o,-1200,-456,2400,4,15000660,1)
   T(o,'LOADOUTS  /  '..U(loName(loData(G.loCur or 1),G.loCur or 1)),-930,-515,1200,36,30,true,ACC)
   T(o,sp.title,-930,-440,1200,50,46,true,WHT)
   local gy=-300
   if sp.tabs then
    local x=-930
    for i,t in ipairs(sp.tabs) do
     local w=40+#t[2]*15 local sel=(i==st.tab)
     T(o,t[2],x,-372,w,30,22,false,sel and WHT or GRY)
     if sel then R(o,x+10,-338,w-20,4,ACC,1) end
     local ii=i
     H(o,o,'WZMPkTab'..i,x,-380,w,50,function() if st.tab~=ii then st.tab=ii;st.idx=1;st.top=0;pkBuild() end end)
     x=x+w+8
    end
    gy=-310
   end
   local maxTop=math.max(0,math.ceil(n/PC)-PR)
   local row=math.floor((st.idx-1)/PC)
   st.top=st.top or 0
   if row<st.top then st.top=row elseif row>st.top+PR-1 then st.top=row-PR+1 end
   st.top=math.max(0,math.min(st.top,maxTop))
   for k=1,PC*PR do
    local i=st.top*PC+k local it=list[i]
    if it then
     local c=(k-1)%PC local r=math.floor((k-1)/PC)
     local x=-930+c*(PCW+16) local y=gy+r*(PCH+14)
     local isEq=(it.ref==sp.cur) or (none(it.ref) and none(sp.cur))
     R(o,x-3,y-3,PCW+6,PCH+6,isEq and ACC or 2631720,1)
     R(o,x,y,PCW,PCH,PNL,1)
     if it.wide then I(o,it.img,x+28,y+10,PCW-56,PCH-60) elseif it.img then I(o,it.img,x+(PCW-84)/2,y+10,84,84) end
     R(o,x,y+PCH-44,PCW,44,0,0.6)
     T(o,it.name,x+6,y+PCH-38,PCW-12,30,22,false,WHT)
     if it.sub then T(o,it.sub,x+PCW-130,y+8,120,22,16,false,GRY) end
     if isEq then R(o,x,y,PCW,24,ACC,1);T(o,'EQUIPPED',x,y+3,PCW,20,16,false,DRK) end
     local ii=i
     H(o,o,'WZMPkCell'..k,x,y,PCW,PCH,function() st.idx=ii;pkEquip() end)
    end
   end
   local first=st.top*PC+1 local last=math.min(n,(st.top+PR)*PC)
   local by=gy+PR*(PCH+14)
   T(o,n>0 and (first..' - '..last..'  OF  '..n) or 'NOTHING TO PICK',-930,by+6,1840,26,20,false,GRY)
   G.tsAdd(o,-930,gy,PC*(PCW+16),PR*(PCH+14),PCH+14,false,function(d)
    local r st.top,st.idx,r=G.tsMove(st.top,st.idx,d,0,maxTop,PC,n) if r~=0 then pkBuild() end end)
   if st.top>0 then H(o,o,'WZMPkUp',820,gy-52,110,44,function() st.top=st.top-1;st.idx=math.max(1,st.idx-PC);pkBuild() end);T(o,'^ UP',820,gy-46,110,30,22,false,WHT) end
   if st.top<maxTop then H(o,o,'WZMPkDown',820,by,110,40,function() st.top=st.top+1;st.idx=math.min(n,st.idx+PC);pkBuild() end);T(o,'v DOWN',820,by+6,110,30,22,false,WHT) end
   R(o,-1200,488,2400,52,DRK,0.85)
   T(o,'A  EQUIP'..(sp.tabs and '        LB / RB  CLASS' or '')..'        B  BACK',-660,500,1600,28,22,true,14540253)
   G.navFocus.pk='WZMPkCell'..(st.idx-st.top*PC)
   backButton(o)
   G.pkRoot=o;menu:addElement(o)
  end
  pkEquip=function()
   local st=G.pk local sp=pkSpec() if not sp then return end
   local it=sp.items[st.idx] if not it then return end
   local ok,err=sp.equip(it)
   G.log[#G.log+1]='log:loadouts: '..st.kind..' '..tostring(st.slot)..' = '..tostring(it.ref)..(ok==false and (' error '..tostring(err)) or '')
   G.pkClose()
   if st.from then G.navFocus.lo=st.from end
  end
  function G.pkOpen(kind,slot,from)
   local menu=G.loFor if not menu or not G.loRoot or G.loAct then return end
   if kind=='streak' and isBR() then return end
   G.pk={kind=kind,slot=slot,tab=1,top=0,idx=1,from=from}
   local sp=pkSpec() if not sp then return end
   for i,it in ipairs(sp.items) do if it.ref==sp.cur then G.pk.idx=i end end
   if sp.tabs and kind=='weapon' then
    -- open on the class of the equipped weapon
    local cls=type(sp.cur)=='string' and sp.cur:match('_(%a%a)_%w+$')
    for i,t in ipairs(sp.tabs) do if t[1]==cls then G.pk.tab=i end end
    sp=pkSpec() G.pk.idx=1 for i,it in ipairs(sp.items) do if it.ref==sp.cur then G.pk.idx=i end end
   end
   G.pkFor=menu
   pkBuild()
   G.log[#G.log+1]='log:loadouts: picker '..kind..' '..tostring(slot)..' ('..#sp.items..' items)'
  end
  function G.pkEvent(k)
   local st=G.pk G.navShown=true
   if k=='w' then k='U' elseif k=='W' then k='D' end   -- the mouse wheel (PC)
   if k=='B' then G.pkClose() if st.from then G.navFocus.lo=st.from end return end
   local sp=pkSpec() if not sp then G.pkClose() return end
   local n=#sp.items
   if (k=='L' or k=='R') and sp.tabs then local t=st.tab+(k=='L' and -1 or 1) if t<1 then t=#sp.tabs elseif t>#sp.tabs then t=1 end st.tab=t;st.idx=1;st.top=0;pkBuild() return end
   if k=='A' then pkEquip() return end
   if st.kind=='weapon' then
    if k=='<' or k=='>' then return G.pkEvent(k=='<' and 'L' or 'R') end
    local i=st.idx+((k=='U' and -1) or (k=='D' and 1) or 0)
    if i>=1 and i<=n and i~=st.idx then st.idx=i;pkBuild() end
    return
   end
   local d=(k=='<' and -1) or (k=='>' and 1) or (k=='U' and -PC) or (k=='D' and PC) or 0
   if d==0 or n==0 then return end
   local i=st.idx+d
   if i<1 or i>n then if k=='D' and math.floor((st.idx-1)/PC)<math.floor((n-1)/PC) then i=n else return end end
   st.idx=i;pkBuild()
  end
  ------------------------------------------------------------------------------------------------ LB / RB: main tabs
  -- PLAY (main menu) / WEAPONS (Gear Up + LOADOUTS) / OPERATORS / BARRACKS, one step left / right (no wrap). From
  -- WEAPONS the Gear Up menu is left first and the tab opens once the main menu is back (G.pcPendTab).
  function G.loLeave() local m=G.loFor local b=m and find(m,'MobileBackButton',0) if b then press(b) else pcall(LUI.FlowManager.RequestLeaveMenu,m) end end
  function G.pcGoTab(n,cur)
   if cur==2 then G.pcPendTab=n;G.loLeave() return end
   pcall(G.opClose);pcall(G.bkClose)
   local a=G.pcTabActs and G.pcTabActs[n] if a then pcall(a) end
   G.log[#G.log+1]='log:main tabs: '..tostring(cur)..' -> '..tostring(n)
  end
  function G.pcSwitch(k)
   local _,kind=G.navRoot()
   local cur=(kind=='hub' and 1) or (kind=='lo' and 2) or (kind=='op' and 3) or (kind=='bk' and 4)
   if not cur or G.loAct then return end
   local n=cur+(k=='R' and 1 or -1)
   if n<1 or n>4 then return end
   G.pcGoTab(n,cur)
  end
  -- [section] the front end's loadout / operator stats group follows the side: CONDITIONS.UsingWZLoadouts (read by
  -- LOADOUT.GetLoadoutStatsGroup: 6 = Warzone, 3 = Multiplayer) answers WARZONE / MULTIPLAYER outside a match, so the
  -- main menu, Gear Up and our pages show the side's operator and loadouts. In a match: the game's own answer.
  function G.secCondTick()
   local C=rawget(_G,'CONDITIONS') if type(C)~='table' or type(C.UsingWZLoadouts)~='function' or C.UsingWZLoadouts==G.secWZFn then return end
   local orig=C._wzmOrigWZ or C.UsingWZLoadouts C._wzmOrigWZ=orig
   G.secWZFn=function(...)
    local sc=G.section and G.section()
    if sc then local ig=false pcall(function() ig=C.InGame() and true or false end) if not ig then return sc=='wz' end end
    return orig(...)
   end
   C.UsingWZLoadouts=G.secWZFn
   G.log[#G.log+1]='log:section: loadout group follows the side'
  end
  -- [section] the game's own Gear Up (GEAR UP card, mobile menu style): its mode dropdown is hidden and set to the side
  local function hubSecTick(top,name)
   local menu=top and top.menu
   if name~='MobileCustomizationHub' or not menu or (G.loRoot and G.loFor==menu) then if not (G.loAct and G.loAct.step==1) then G.hubSecFor=nil end return end
   local want=secBR() if want==nil then return end
   G.hubSecFor=menu
   local mode=dropdowns(menu)
   if isBR()~=want and not G.loAct and (menu._wzmSecN or 0)<4 then menu._wzmSecN=(menu._wzmSecN or 0)+1
    G.loKeep=nil;G.loKeepBR=nil;G.loAct={kind='mode',br=want,step=0} end
   if G.loAct then loActTick(menu) end
   if mode and not G.loAct then hide(mode:getParent() or mode,'losec') end   -- the whole dropdown (its frame too)
  end
  function G.loTick(top,name)
   pcall(G.secCondTick)
   pcall(hubSecTick,top,name)
   -- (only once the PC hub is on this main menu: the frame hook can get here in the menu's first frame, before
   -- G.pcHub could build it, and the tab then opened on the old, closed hub: OPERATORS / BARRACKS from WEAPONS landed on PLAY)
   if name=='MainMenuMobile' and G.pcPendTab and G.pcFor and G.pcRoot and G.pcFor==(top and top.menu) then local t=G.pcPendTab G.pcPendTab=nil if t>1 then G.pcGoTab(t,1) end end
   if type(G.cfg)=='table' and G.cfg.menu_style=='mobile' then if G.loRoot then G.loClose();G.nfUnpinTag('lo') end G.loWant=nil return end
   local menu=top and top.menu
   if G.loRoot and G.loFor and not stackHas(G.loFor) then G.loClose() end
   if G.pkRoot and (G.pkFor~=G.loFor or not G.loRoot) then G.pkClose() end
   if name=='MobileCustomizationHub' and menu then
    if G.loWant then G.loWant=nil;G.loSticky=true;G.loKeep=nil;G.loKeepBR=nil if G.loFor~=menu then loBuild(menu) end
    elseif G.loSticky and G.loFor~=menu then
     -- back from a picker / the Gunsmith: the game made a new Gear Up; put our page on it, on the same mode and loadout
     loBuild(menu)
     if secBR()~=nil then G.loKeepBR=secBR() end   -- [section]
    if G.loKeepBR~=nil and isBR()~=G.loKeepBR then G.loAct={kind='mode',br=G.loKeepBR,step=0}
     elseif G.loKeep and G.loCur~=G.loKeep then G.loAct={kind='lo',i=G.loKeep,step=0};G.loCur=G.loKeep end
    end
    if G.loFor==menu and G.loRoot then
     loActTick(menu)
     loUpdate(menu)
    end
   elseif G.loRoot and G.loAct and G.loAct.step==1 then
    loActTick(G.loFor)   -- the dropdown list may sit on the menu stack
   elseif not G.loRoot and G.hubSecFor and G.loAct and G.loAct.step==1 and name~='MobileCustomizationHub' then
    loActTick(G.hubSecFor)   -- [section] the same for the game's own Gear Up
   end
   if G.opRoot and G.topName~='MainMenuMobile' then G.opClose() end
   if G.opPrevTick then pcall(G.opPrevTick) end
   -- the main menu's own "Please Wait" label (shown while models stream) would sit over the operator page
   if G.opRoot and G.opFor then local pw=G.opFor.PleaseWait if pw and pw.GetAlpha then if G.opPwA==nil and not pw._wzmPin and pw:GetAlpha()~=0 then G.opPwA=pw:GetAlpha() end G.nfHide(pw,'op') end end
   if name=='MainMenuMobile' then G.loSticky=nil end
   -- a picker opened from BARRACKS: our page goes while it is up and comes back after it (armed once it is on top)
   if G.bkRoot and G.topName~='MainMenuMobile' then G.bkClose() if G.bkPicker then G.bkBack=true end end
   if G.bkBack and name=='MainMenuMobile' and menu then G.bkBack=nil;G.bkPicker=nil;G.bkOpen(menu) end
   pcall(G.ilTick,top,name)
   pcall(G.perkSync)
   pcall(G.laTick,name,menu)
  end

  ------------------------------------------------------------------------------------------------ IN-MATCH LOADOUT PICKER
  -- MobileIngameLoadoutSelection: the touch row at the bottom and the DEFAULT / CUSTOM tabs are hidden, a PC-like list is
  -- drawn at the top instead; the game's own loadout preview (weapons, equipment, perks) stays in the middle and follows
  -- the focused row (gain_focus on the hidden button), A / click equips (the hidden button's button_action).
  local IC,IR=3,5
  local function tap(e)
   local ok,x1,y1,x2,y2=pcall(function() return e:getRect() end)
   local rok,_,_,RW,RH=pcall(function() return LUI.primaryRoot:getRect() end)
   if ok and rok and x1 and RW and RW>0 then G.pending[#G.pending+1]=string.format('set:pad_touch=tap,%.4f,%.4f',(x1+x2)/2/RW,(y1+y2)/2/RH) end
  end
  function G.ilClose() local o=G.ilRoot;G.ilRoot=nil;G.ilFor=nil;G.ilSig=nil;G.ilFocused=nil;G.navFocus.il=nil;if o then pcall(function() o:RemoveFromParent() end) end end
  -- [perkshare] on the loadouts page the shared perk set follows the selected loadout (per mode: each has its own sets)
  function G.perkSync()
   if not G.loRoot or get(function() return CONDITIONS.InGame() end) then G.pmLast=nil return end
   local i=G.loCur or 1 local key=tostring(get(function() return LOADOUT.GetLoadoutStatsGroup() end))..'/'..i
   if key~=G.pmLast then G.pmLast=key;G.perkMat(i) end
  end
  local function ilItems(menu)
   local g=find(menu,'Loadouts',3)
   local n=g and get(function() return g:GetNumColumns()*g:GetNumRows() end) or 0
   local L={}
   for k=0,math.min(n,IC*IR)-1 do local b=find(g,'MobileInGameLoadoutNameButton'..k,0)
    if b then local nm=U(texts(find(b,'LoadoutName',0))[1] or '') if nm~='' and K(nm)~='LOADOUTHEADER' then L[#L+1]={b=b,name=nm} end end end
   return L
  end
  local function ilIsCustom(L) for _,it in ipairs(L) do if K(it.name):match('^CUSTOMLOADOUT%d+$') then return true end end
   for i=1,NLO do local lo=loData(i) local n=lo and clean(get(function() return lo.name:get() end)) or '' if n~='' then for _,it in ipairs(L) do if K(it.name)==K(n) then return true end end end end
   return false end
  local function ilTab(menu,i)
   local t=find(menu,'tab'..(i-1),0) if not t then return end
   press(find(t,'OnClickGlow',0));tap(t)
   G.log[#G.log+1]='log:in-match loadouts: '..(i==2 and 'custom' or 'default')
  end
  -- one row of loadout cards at the bottom that scrolls left / right (like the OPERATORS row); the game's preview of the
  -- focused loadout stays in the middle. Custom loadouts show their primary weapon.
  local ICW,ICH,IV=278,132,6            -- card size, cards visible
  local function ilLo(name) for i=1,NLO do local lo=loData(i) if lo and K(loName(lo,i))==K(name) then return lo end end end
  -- a weapon ref's picture (colour side view, else the HUD silhouette), cached
  local function refImg(ref)
   if type(ref)~='string' or ref=='' or ref=='none' then return nil end
   local key='wImg_'..ref local m=G[key]
   if m==nil then
    m=get(function() return WEAPON.GetProgressionImage(ref) end)
    if type(m)~='string' or m=='' or m=='ui_shared_transparent' or m=='white' then m=get(function() return WEAPON.GetImage(ref) end) end
    if type(m)~='string' or m=='white' or m=='ui_shared_transparent' then m=false end
    G[key]=m
   end
   return m or nil
  end
  -- the default loadouts' primary weapons (LOADOUT.GetDefaultLoadouts: name hash + weapons[1].ref), by name, else by position
  local function ilDefImg(name,i)
   local d=get(function() return LOADOUT.GetDefaultLoadouts(0) end)
   if type(d)~='table' then return nil end
   local hit
   for _,v in pairs(d) do if type(v)=='table' then local n=get(function() return Engine.Localize(v.name) end) or get(function() return LocalizeString(v.name) end)
    if type(n)=='string' and K(n)==K(name) then hit=v break end end end
   hit=hit or d[i]
   return hit and hit.weapons and hit.weapons[1] and refImg(hit.weapons[1].ref) or nil
  end
  local function ilBuild(menu,L)
   local st=G.il or {idx=1,left=0} G.il=st
   local n=#L
   st.idx=math.max(1,math.min(st.idx or 1,math.max(1,n)))
   if st.idx-1<st.left then st.left=st.idx-1 elseif st.idx>st.left+IV then st.left=st.idx-IV end
   st.left=math.max(0,math.min(st.left,math.max(0,n-IV)))
   local old=G.ilRoot;G.ilRoot=nil if old then pcall(function() old:RemoveFromParent() end) end
   local o=LUI.UIElement.new();o.id='WZMInGameLoadouts';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
   G.navItems[o]={}
   local ry=322
   R(o,-1200,ry-74,2400,ICH+96,0,0.6)
   T(o,'LOADOUTS',-930,ry-62,300,36,30,true,ACC)
   local custom=ilIsCustom(L)
   for i,t in ipairs({'DEFAULT','CUSTOM'}) do
    local sel=(i==2)==custom local x=-600+(i-1)*220
    T(o,t,x,ry-60,200,32,24,true,sel and WHT or GRY)
    if sel then R(o,x,ry-28,120,4,ACC,1) end
    local ii=i H(o,o,'WZMIlTab'..i,x,ry-72,200,52,function() st.idx=1;st.left=0;ilTab(menu,ii) end)
   end
   T(o,n>0 and (st.idx..' / '..n) or '',700,ry-58,236,28,22,false,GRY)
   local rx=-IV*(ICW+12)/2+6
   for k=1,IV do
    local i=st.left+k local it=L[i]
    if it then
     local x=rx+(k-1)*(ICW+12) local foc=(i==st.idx)
     R(o,x-3,ry-3,ICW+6,ICH+6,foc and WHT or 2631720,1)
     R(o,x,ry,ICW,ICH,PNL,1)
     local lo=custom and ilLo(it.name) or nil
     local img if lo then img=wImg(lo,0) elseif not custom then img=ilDefImg(it.name,i) end
     if img then I(o,img,x+20,ry+8,ICW-40,(ICW-40)/2.6) end
     R(o,x,ry+ICH-44,ICW,44,0,0.75)
     T(o,it.name,x+12,ry+ICH-37,ICW-24,30,24,false,WHT)
     if lo then local w=wName(lo,0) if w~='' and not img then T(o,w,x+12,ry+30,ICW-24,26,20,false,GRY) end end
     local ii=i H(o,o,'WZMIlCell'..k,x,ry,ICW,ICH,function()
      if st.idx==ii then G.log[#G.log+1]='log:in-match loadouts: equip '..it.name;press(it.b) else st.idx=ii;ilBuild(menu,L) end end)
    end
   end
   if st.left>0 then H(o,o,'WZMIlLeft',-940,ry,56,ICH,function() st.left=st.left-1;if st.idx>st.left+IV then st.idx=st.left+IV end;ilBuild(menu,L) end);T(o,'<',-940,ry+ICH/2-24,56,48,44,false,WHT) end
   if st.left<n-IV then H(o,o,'WZMIlRight',884,ry,56,ICH,function() st.left=st.left+1;if st.idx<=st.left then st.idx=st.left+1 end;ilBuild(menu,L) end);T(o,'>',884,ry+ICH/2-24,56,48,44,false,WHT) end
   R(o,-1200,488,2400,52,DRK,0.9)
   T(o,'A  EQUIP        LEFT / RIGHT  LOADOUTS        LB / RB  DEFAULT / CUSTOM        B  BACK',-660,500,1600,28,22,true,14540253)
   backButton(o,690,ry-66,240,52)
   G.ilRoot=o;G.ilFor=menu;G.ilL=L
   G.navFocus.il='WZMIlCell'..(st.idx-st.left);G.ilFocused=nil
   menu:addElement(o)
  end
  -- controller: left / right walk the row (it scrolls), A equips the focused loadout
  local function ilEvent(k)
   local st=G.il local L=G.ilL or {} local n=#L
   if not st or n==0 then return end
   if k=='A' then local it=L[st.idx] if it then G.log[#G.log+1]='log:in-match loadouts: equip '..it.name;press(it.b) end return end
   local d=(k=='<' and -1) or (k=='>' and 1) or 0
   if d==0 then return end
   local i=st.idx+d if i<1 or i>n then return end
   st.idx=i;ilBuild(G.ilFor,L)
  end
  function G.ilTick(top,name)
   if type(G.cfg)=='table' and G.cfg.menu_style=='mobile' then if G.ilRoot then G.ilClose();G.nfUnpinTag('il') end return end
   do local SV=rawget(_G,'WZMSurvival') if type(SV)=='table' and SV.active and SV.active() then if G.ilRoot then G.ilClose() end return end end   -- [survival] no loadouts (wzmSurvival.lua leaves the game's menu)
   local menu=top and top.menu
   if G.ilRoot and (name~='MobileIngameLoadoutSelection' or G.ilFor~=menu) then G.ilClose() end
   if name~='MobileIngameLoadoutSelection' or not menu then return end
   local L=ilItems(menu)
   local sig={} for _,it in ipairs(L) do sig[#sig+1]=it.name end sig=table.concat(sig,'|')
   if #L>0 and (not G.ilRoot or sig~=G.ilSig) then if sig~=G.ilSig and G.ilSig then G.il={idx=1,left=0} end G.ilSig=sig;ilBuild(menu,L)
    G.log[#G.log+1]='log:in-match loadouts page ('..#L..' loadouts)' end
   for _,id in ipairs({'Loadouts','LoadoutsScrollbar','GamepadLegend'}) do hide(find(menu,id,2),'il') end
   local tabs=find(menu,'Tabs',2) if tabs then G.nfHide(tabs,'il') end   -- keeps input: the tabs only take touch
   -- the game's preview follows our focus
   local f=G.il and G.il.idx
   if f and L[f] and G.ilFocused~=f then G.ilFocused=f;pcall(function() L[f].b:processEvent({name='gain_focus',controller=0,target=L[f].b,focusType=1}) end) end
  end

  ------------------------------------------------------------------------------------------------ BARRACKS
  -- BARRACKS tab of the PC main menu: the player card (calling card + emblem, name, level) with CALLING CARD / EMBLEM
  -- (the game's own pickers; equipping is kept offline by defaultLua.lua, [game] calling_card / emblem) and the combat
  -- record. The game keeps stats online only (PLAYER_DATA group 0 stays 0 offline), so G.statTick below counts them
  -- from the scoreboard of each offline / LAN match ([stats] in wzm_settings.ini).
  local STATK={'matches','wins','losses','kills','deaths','assists','score','time','best'}
  local function cardImg(idx)
   idx=tonumber(idx) if not idx or idx<=0 then return nil end
   local c=get(function() return CallingCardUtils.FindPlayerCardGivenIndex(idx) end)
   if type(c)~='table' then return nil end
   local m=c.assetRef or c.ref if type(m)~='string' or m=='' or m=='none' then return nil end
   return m
  end
  local function emblemImg(idx)
   idx=tonumber(idx) if not idx or idx<=0 then return nil end
   local m=get(function() return EmblemEditorUtils.GetEmblemImageFromID(idx) end)
   if type(m)~='string' or m=='' or m=='ui_shared_transparent' then return nil end
   return m
  end
  local function fmtTime(s) s=math.floor(tonumber(s) or 0) local h=math.floor(s/3600) local m=math.floor((s%3600)/60) if h>0 then return h..'H '..m..'M' end return m..'M' end
  local function ratio(a,b) a=tonumber(a) or 0 b=tonumber(b) or 0 if b<=0 then return string.format('%.2f',a) end return string.format('%.2f',a/b) end
  function G.bkClose() local o=G.bkRoot;G.bkRoot=nil;G.bkFor=nil;G.navFocus.bk=nil;if o then pcall(function() o:RemoveFromParent() end) if G.pcRoot and not G.opRoot then pcall(G.pcRoot.SetAlpha,G.pcRoot,1) end end end
  function G.bkOpen(menu)
   if not menu then return end
   pcall(G.playClose);pcall(G.lanClose);pcall(G.opClose);G.bkClose()
   local lab=rawget(_G,'ProjectWZMLocalCustomization') lab=type(lab)=='table' and lab or {}
   local cfg=type(G.cfg)=='table' and G.cfg or {}
   local o=LUI.UIButton.new();o.id='WZMBarracks';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
   G.navItems[o]={}
   R(o,-1200,-540,2400,1080,0,0.86)
   tabBar(o,4)
   -- player card
   T(o,'PLAYER CARD',-930,-432,600,28,24,true,ACC)
   R(o,-930,-396,600,150,PNL,1)
   I(o,cardImg(lab.callingCard),-930,-396,600,150)
   I(o,emblemImg(lab.emblem),-920,-386,130,130)
   local name=U(tostring(G.pname or cfg.player_name or ''))
   T(o,name,-930,-230,600,46,42,true,WHT)
   local lvl=get(function() return PROGRESSION.GetPlayerDisplayLevel(0) end)
   T(o,'LEVEL '..tostring(lvl or 1),-930,-180,600,26,22,true,GRY)
   local function btn(id,y,title,sub,act)
    R(o,-930,y,600,84,PNL,0.95);R(o,-930,y,6,84,ACC,1)
    T(o,title,-905,y+10,560,36,32,true,WHT);T(o,sub,-905,y+52,560,22,18,true,GRY)
    H(o,o,id,-930,y,600,84,act)
   end
   btn('WZMBkCard',-120,'CALLING CARD','CHOOSE THE BANNER OTHER PLAYERS SEE',function() G.bkPicker=true;pcall(LUI.FlowManager.RequestAddMenu,'MobilePlayerCardSelectMenu',true,0,false,{}) end)
   btn('WZMBkEmblem',-26,'EMBLEM','CHOOSE THE BADGE ON YOUR PLAYER CARD',function() G.bkPicker=true;pcall(LUI.FlowManager.RequestAddMenu,'MobileEmblemSelectMenu',true,0,false,{}) end)
   -- combat record
   T(o,'COMBAT RECORD',-280,-432,600,28,24,true,ACC)
   local s={} for _,k in ipairs(STATK) do s[k]=math.floor(tonumber(cfg['stat_'..k]) or 0) end
   local tiles={
    {'MATCHES',tostring(s.matches)},{'WINS',tostring(s.wins)},{'LOSSES',tostring(s.losses)},{'W/L RATIO',ratio(s.wins,s.losses)},
    {'KILLS',tostring(s.kills)},{'DEATHS',tostring(s.deaths)},{'K/D RATIO',ratio(s.kills,s.deaths)},{'ASSISTS',tostring(s.assists)},
    {'SCORE',tostring(s.score)},{'SCORE / MIN',s.time>0 and tostring(math.floor(s.score/(s.time/60)+0.5)) or '0'},{'MOST KILLS (MATCH)',tostring(s.best)},{'TIME PLAYED',fmtTime(s.time)}}
   for i,t in ipairs(tiles) do
    local c=(i-1)%4 local r=math.floor((i-1)/4)
    local x=-280+c*305 local y=-396+r*160
    R(o,x,y,295,150,PNL,0.95)
    T(o,t[1],x+20,y+16,260,24,20,true,GRY)
    T(o,t[2],x+20,y+60,260,60,56,true,WHT)
   end
   T(o,'COUNTED FROM YOUR OFFLINE AND LAN MATCHES ON THIS PC',-280,96,1210,24,18,true,GRY)
   R(o,-1200,488,2400,52,DRK,0.85)
   T(o,'A  SELECT        B  BACK',-660,500,1600,28,22,true,14540253)
   G.navFocus.bk=G.navFocus.bk or 'WZMBkCard'
   backButton(o)
   G.bkRoot=o;G.bkFor=menu;menu:addElement(o)
   if G.pcRoot then pcall(G.pcRoot.SetAlpha,G.pcRoot,0) end   -- the main menu is not drawn under the (see-through) page
  end
  -- the combat record: in a match, the local player's scoreboard row (found by name) is added to the totals saved
  -- before the match and sent every ~2 s; a win / loss is counted once the end-of-match screens show the team scores
  function G.statTick(cfg,name)
   if type(cfg)~='table' then return end
   local inMatch=false pcall(function() inMatch=CONDITIONS.InGame() and true or false end)
   if not inMatch then G.st=nil return end
   local st=G.st if not st then st={tick=0,sent={}} G.st=st end
   st.tick=st.tick+1
   -- the scoreboard natives crash when the scoreboard isn't up (while loading, after the match): only read it while
   -- the match runs (inGame.MP.match.matchOver false); when it turns true the result comes from the team scores
   if st.tick<40 then return end
   local over=get(function() return DataSources.inGame.MP.match.matchOver:GetValue(0) end)
   if over~=st.lastOver then st.lastOver=over;G.log[#G.log+1]='log:combat record: matchOver '..tostring(over)..(st.me and ' (counting)' or '') end
   if over==true then
    if st.me and not st.ended then
     st.ended=true;st.final=true
     local f=tonumber(get(function() return DataSources.inGame.MP.match.teamScoreFriendly:GetValue(0) end))
     local e=tonumber(get(function() return DataSources.inGame.MP.match.teamScoreEnemy:GetValue(0) end))
     if f and e and f~=e then st.result=(f>e) and 'win' or 'loss' end
     G.log[#G.log+1]='log:combat record: match over, '..tostring(st.result or 'no result')..' ('..tostring(f)..' - '..tostring(e)..')'
    end
    if not st.final then return end
   elseif over~=false then return end
   local teams=tonumber(get(function() return DataSources.inGame.player.activeTeamCount:GetValue(0) end))
   if not st.final and (not teams or teams<1) then return end
   if not st.base then
    st.base={} for _,k in ipairs(STATK) do st.base[k]=math.max(0,math.floor(tonumber(cfg['stat_'..k]) or 0)) end
    st.start=os.time()
   end
   if st.tick%10~=1 and not st.final then return end
   local me
   local nm=string.lower(tostring(G.pname or cfg.player_name or ''))
   if nm~='' and not st.final then
    local function team(t)
     for r=1,24 do local ok,v=pcall(GameX.GetPlayerScoreInfoAtRankForGameMode,t,r,0)
      if not ok or type(v)~='table' then return nil end
      if string.lower(tostring(v.name))==nm then return v end
     end
    end
    if st.myTeam then me=team(st.myTeam) end
    if not me then for t=0,math.min(teams,64) do me=team(t) if me then st.myTeam=t break end end end
   end
   if me then st.me={kills=math.floor(tonumber(me.kills) or 0),deaths=math.floor(tonumber(me.deaths) or 0),assists=math.floor(tonumber(me.assists) or 0),score=math.floor(tonumber(me.score) or 0)} end
   if not st.me then return end
   if st.final and st.finalSent then return end
   if st.final then st.finalSent=true end
   local b,c=st.base,st.me
   local tot={matches=b.matches+1,wins=b.wins+(st.result=='win' and 1 or 0),losses=b.losses+(st.result=='loss' and 1 or 0),
    kills=b.kills+c.kills,deaths=b.deaths+c.deaths,assists=b.assists+c.assists,score=b.score+c.score,
    time=b.time+math.max(0,os.time()-st.start),best=math.max(b.best,c.kills)}
   for _,k in ipairs(STATK) do if st.sent[k]~=tot[k] then st.sent[k]=tot[k];G.pending[#G.pending+1]='set:stat_'..k..'='..tot[k] end end
  end

  ------------------------------------------------------------------------------------------------ ONLINE
  -- ONLINE (bottom left of the PC main menu, above START MATCH): only asks HOST or JOIN BY IP, over the home network or the
  -- internet. HOST = G.lanHost (the game's private party + xstartlobby) and shows this PC's address (cfg.lan_my_ip);
  -- START MATCH then starts the match for everyone (G.lanStart). JOIN BY IP = a keypad for the address; CONNECT sends
  -- lan:ip=<ip> (runtime/lab_offline.c: the search's getinfo also goes straight to that address, shims_io.c) and searches
  -- until the host answers, then joins it. Both send lan:online=1: internet players may then be answered (shims_io.c).
  G.la=G.la or {mode='ask'}
  function G.laClose() local o=G.laRoot;G.laRoot=nil;G.navFocus.la=nil;if o then pcall(function() o:RemoveFromParent() end) end end
  local function laValid(ip) local a,b,c,d=tostring(ip or ''):match('^(%d+)%.(%d+)%.(%d+)%.(%d+)$') return a and tonumber(a)<256 and tonumber(b)<256 and tonumber(c)<256 and tonumber(d)<256 end
  -- [kick] (2026-12-10) ONLINE while hosting: the lobby on the right, MAX PLAYERS (< >) and KICK for each other player
  function G.laSetMax(v)
   v=math.max(2,math.min(12,math.floor(tonumber(v) or 12)))
   if type(G.cfg)=='table' then G.cfg.lobby_max_players=v end
   G.pending[#G.pending+1]='set:lobby_max_players='..v G.lobbyMaxAt=os.time()
   G.log[#G.log+1]='log:lobby: max players '..v
   if G.la.menu then G.laOpen(G.la.menu) end
  end
  function G.laKick(m)
   if G.lobbyKick(m,'KICK pressed') then G.la.status='REMOVED '..string.upper(tostring(m.name))..' FROM THE LOBBY.' end
   G.navFocus.la='WZMLaMaxDn'
   if G.la.menu then G.laOpen(G.la.menu) end
  end
  function G.laLobbyPanel(o)
   local humans={} pcall(function() humans=G.lobbyScan() end)
   if #humans==0 then humans={{name=tostring(G.pname or 'YOU'),idx=0,me=true}} end
   local mx=G.lobbyMax()
   R(o,480,-330,440,660,DRK,0.97);R(o,480,-330,440,5,ACC,1)
   T(o,'LOBBY',505,-300,200,44,40,true,WHT)
   T(o,#humans..' / '..mx..' PLAYERS',690,-290,205,30,22,false,#humans>=mx and ACC or GRY)
   T(o,'MAX PLAYERS',505,-236,390,24,20,true,GRY)
   R(o,505,-205,90,70,PNL,0.95);T(o,'<',505,-193,90,44,40,false,WHT)
   H(o,o,'WZMLaMaxDn',505,-205,90,70,function() G.laSetMax(mx-1) end)
   R(o,600,-205,200,70,PNL,0.6);T(o,tostring(mx),600,-193,200,44,40,false,ACC)
   R(o,805,-205,90,70,PNL,0.95);T(o,'>',805,-193,90,44,40,false,WHT)
   H(o,o,'WZMLaMaxUp',805,-205,90,70,function() G.laSetMax(mx+1) end)
   T(o,'MORE PLAYERS: THE LAST TO JOIN ARE REMOVED',505,-124,390,22,15,true,GRY)
   for i,m in ipairs(humans) do if i>7 then break end
    local y=-86+(i-1)*58
    R(o,505,y,390,52,PNL,0.88)
    if m.idx==0 then R(o,505,y,6,52,ACC,1) end
    T(o,string.upper(tostring(m.name)),522,y+11,255,30,24,true,WHT)
    if m.idx==0 then T(o,'HOST',785,y+14,104,26,18,false,ACC)
    elseif m.me then T(o,'YOU',785,y+14,104,26,18,false,GRY)
    else
     R(o,785,y+4,104,44,ACC,1);T(o,'KICK',785,y+11,104,30,24,false,DRK)
     local mm=m H(o,o,'WZMLaKick'..i,785,y+4,104,44,function() G.laKick(mm) end)
    end
   end
  end
  function G.laOpen(menu,mode)
   if not menu then return end
   pcall(G.playClose);pcall(G.lanClose);pcall(G.opClose);pcall(G.bkClose)
   local st=G.la st.menu=menu if mode then st.mode=mode end
   local cfg=type(G.cfg)=='table' and G.cfg or {}
   if st.ip==nil then st.ip=tostring(cfg.lan_last_ip or '') end
   local keep=G.navFocus.la
   G.laClose()
   local o=LUI.UIButton.new();o.id='WZMLanGame';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
   G.navItems[o]={}
   R(o,-1200,-540,2400,1080,0,0.85)
   R(o,-460,-330,920,660,DRK,0.97);R(o,-460,-330,920,5,ACC,1)
   T(o,'ONLINE',-420,-300,600,44,40,true,WHT)
   if st.mode=='net' then G.laNetPage(o,menu,st,cfg)
   elseif st.mode=='ip' then
    T(o,'TYPE THE HOST\'S IP ADDRESS',-420,-246,840,26,20,true,GRY)
    R(o,-420,-205,840,90,PNL,1)
    T(o,st.ip~='' and st.ip or '_',-400,-190,800,60,54,true,st.ip~='' and WHT or GRY)
    local keys={'1','2','3','4','5','6','7','8','9','.','0','DEL'}
    for i,k in ipairs(keys) do
     local c=(i-1)%3 local r=math.floor((i-1)/3)
     local x=-420+c*195 local y=-95+r*90
     R(o,x,y,185,80,PNL,0.95)
     T(o,k,x,y+18,185,44,40,false,WHT)
     local key=k
     H(o,o,'WZMLaKey'..i,x,y,185,80,function()
      G.navFocus.la='WZMLaKey'..i
      if key=='DEL' then st.ip=st.ip:sub(1,-2) elseif #st.ip<15 then st.ip=st.ip..key end
      st.status=nil;G.laOpen(menu)
     end)
    end
    R(o,180,-95,240,170,ACC,1);T(o,'CONNECT',180,-30,240,40,34,false,DRK)
    H(o,o,'WZMLaConnect',180,-95,240,170,function()
     if not laValid(st.ip) then st.status='THAT IS NOT AN IP ADDRESS (FOR EXAMPLE 192.168.178.42).';G.laOpen(menu) return end
     G.pending[#G.pending+1]='lan:online=1';G.pending[#G.pending+1]='lan:ip='..st.ip;G.pending[#G.pending+1]='lan:poll=1'
     st.joining={t=0,ip=st.ip};st.status='LOOKING FOR A GAME AT '..st.ip..'...'
     G.log[#G.log+1]='log:online: join by ip '..st.ip
     G.laOpen(menu)
    end)
    R(o,180,85,240,80,PNL,0.95);T(o,'BACK',180,104,240,40,34,false,WHT)
    H(o,o,'WZMLaBack',180,85,240,80,function() st.mode='ask';st.status=nil;st.joining=nil;G.laOpen(menu) end)
    G.navFocus.la=keep and keep:find('WZMLa') and keep or (laValid(st.ip) and 'WZMLaConnect' or 'WZMLaKey1')
   else
    T(o,'HOST A GAME, OR JOIN ONE BY ITS IP ADDRESS',-420,-246,840,26,20,true,GRY)
    local hosting=G.lan.hosting
    local guest=G.lobbyNow and G.lobbyNow.role=='guest'   -- [lobby] in someone else's lobby: LEAVE LOBBY
    R(o,-420,-195,410,220,PNL,0.95);R(o,-420,-195,6,220,ACC,1)
    T(o,guest and 'LEAVE LOBBY' or (hosting and 'STOP HOSTING' or 'HOST'),-395,-160,370,50,46,true,WHT)
    T(o,guest and ('LEAVE '..string.upper(tostring(G.lobbyNow.host or 'THE HOST'))..'\'S LOBBY') or (hosting and 'CLOSE YOUR GAME' or 'OTHER PLAYERS JOIN YOU'),-395,-100,370,24,20,true,GRY)
    H(o,o,'WZMLaHost',-420,-195,410,220,function()
     -- (2026-12-07) one tap could HOST and then STOP HOSTING at once: the page is rebuilt with STOP HOSTING on the same
     -- spot and the same touch pressed it too (A15 log: "host started", "lobby closed" 0.3 s later, five times).
     -- A second press within about a second of the last one is ignored (5 ticks = 1 s; os.time lets it through if ticks stall).
     local okT,tnow=pcall(os.time)
     if G.laHostN and (G.scN or 0)-G.laHostN<5 and not (okT and G.laHostT and tnow-G.laHostT>=2) then
      G.log[#G.log+1]='log:online: host button pressed again within 1 s: ignored' return
     end
     G.laHostN=G.scN or 0 G.laHostT=okT and tnow or nil
     if guest and not G.lan.hosting then G.lanStop();st.status='YOU LEFT THE LOBBY.'
     elseif G.lan.hosting then G.lanStop();G.pending[#G.pending+1]='lan:online=0';st.status='YOUR GAME IS CLOSED.'
     else G.pending[#G.pending+1]='lan:online=1';G.lanHost();st.status=nil end
     G.laOpen(menu)
    end)
    R(o,10,-195,410,220,PNL,0.95);R(o,10,-195,6,220,ACC,1)
    T(o,'JOIN BY IP',35,-160,370,50,46,true,WHT)
    T(o,'TYPE THE HOST\'S ADDRESS',35,-100,370,24,20,true,GRY)
    H(o,o,'WZMLaJoin',10,-195,410,220,function() st.mode='ip';st.status=nil;G.navFocus.la=nil;G.laOpen(menu) end)
    local net=cfg.net_p2p~=nil   -- [browser] the internet server browser (runtime/wzmnet.c; PC only for now)
    if hosting and net and tonumber(cfg.net_p2p)==1 then
     local name=string.upper(tostring(G.pname or cfg.player_name or ''))
     T(o,(tonumber(cfg.net_brokers) or 0)>0 and ('HOSTING  |  LISTED UNDER INTERNET GAMES'..(name~='' and (' AS '..name) or '')) or 'HOSTING  |  CONNECTING TO THE GAME LIST...',-420,50,840,36,30,true,ACC)
     T(o,'OTHER PLAYERS FIND YOUR GAME UNDER ONLINE > INTERNET GAMES. MOST OF THE TIME',-420,96,840,22,18,true,GRY)
     T(o,'NO PORT FORWARDING IS NEEDED (IF IT FAILS: FORWARD UDP 26100 TO THIS PC).',-420,124,840,22,18,true,GRY)
     T(o,'ON THE SAME NETWORK THEY FIND YOU THERE TOO, OR JOIN BY IP: '..tostring(cfg.net_vip or ''),-420,152,840,22,18,true,GRY)
     T(o,'PRESS START MATCH WHEN EVERYONE IS IN THE LOBBY.',-420,190,840,22,18,true,GRY)
    elseif hosting then
     local ip=tostring(cfg.lan_my_ip or '')
     T(o,'HOSTING  |  HOME NETWORK IP: '..(ip~='' and ip or 'UNKNOWN'),-420,50,840,36,30,true,ACC)
     T(o,'ON YOUR HOME NETWORK THE OTHERS PICK JOIN BY IP AND TYPE THIS IN.',-420,96,840,22,18,true,GRY)
     T(o,'OVER THE INTERNET THEY TYPE YOUR PUBLIC IP; FORWARD UDP 3074 AND 26016-26025',-420,124,840,22,18,true,GRY)
     T(o,'ON YOUR ROUTER TO THIS PC (OR ALL USE A VPN LIKE TAILSCALE OR RADMIN VPN).',-420,152,840,22,18,true,GRY)
     T(o,'PRESS START MATCH WHEN EVERYONE IS IN THE LOBBY.',-420,190,840,22,18,true,GRY)
    elseif net then
     R(o,-420,40,840,150,PNL,0.95);R(o,-420,40,6,150,ACC,1)
     T(o,'INTERNET GAMES',-395,62,600,50,46,true,WHT)
     T(o,tonumber(cfg.net_p2p)==1 and 'FIND A GAME AND JOIN IT, NO IP ADDRESS NEEDED' or (tonumber(cfg.net_p2p_next)==1 and 'ON FROM THE NEXT START: RESTART THE GAME' or 'OFF: PRESS TO TURN IT ON (NEEDS A RESTART)'),-395,122,800,24,20,true,GRY)
     H(o,o,'WZMLaNet',-420,40,840,150,function() st.mode='net';st.status=nil;G.navFocus.la=nil;G.laOpen(menu) end)
    end
    if hosting then pcall(G.laLobbyPanel,o) end   -- [kick]
    G.navFocus.la=keep and (keep=='WZMLaHost' or keep=='WZMLaJoin' or (keep=='WZMLaNet' and net and not hosting) or (hosting and (keep=='WZMLaMaxDn' or keep=='WZMLaMaxUp' or keep:find('^WZMLaKick')))) and keep or 'WZMLaHost'
   end
   if st.status then T(o,st.status,-420,266,840,24,20,true,WHT) end
   T(o,'A  SELECT        B  BACK',-420,300,840,22,16,true,GRY)
   backButton(o)
   G.laRoot=o;menu:addElement(o)
  end
  -- [browser] ONLINE > INTERNET GAMES: the game list from public MQTT brokers (runtime/wzmnet.c, cfg.net_games). Picking a
  -- game asks its host over the broker (lan:net_join=<id>); both sides punch a path; once cfg.net_join is 'connected' the
  -- normal JOIN BY IP flow runs with the host's 10.77 address. Hosting in internet mode lists the game (lan:net_host=...).
  -- [ping] (2026-12-13) green / yellow / red like the game's own connection bars
  function G.pingColor(ms) return ms<80 and 0x78e678 or ms<150 and 0xffd25a or 0xff6e6e end
  local function laNetGames(cfg)
   local l,other={},0 for _,g in ipairs(type(cfg.net_games)=='table' and cfg.net_games or {}) do if type(g)=='table' and g.id then
    if G.secNetFits(g.map) then l[#l+1]=g else other=other+1 end end end   -- [section] the other side's games are not listed
   table.sort(l,function(x,y) if (x.st=='lobby')~=(y.st=='lobby') then return x.st=='lobby' end return tostring(x.name)<tostring(y.name) end)
   return l,other
  end
  function G.laNetPage(o,menu,st,cfg)
   local on=tonumber(cfg.net_p2p)==1
   T(o,'INTERNET GAMES',-420,-246,840,26,20,true,GRY)
   if not on then
    local next=tonumber(cfg.net_p2p_next)==1
    T(o,next and 'INTERNET PLAY IS ON FROM THE NEXT START.' or 'INTERNET PLAY IS OFF.',-420,-190,840,40,34,true,WHT)
    T(o,next and 'CLOSE THE GAME AND START IT AGAIN, THEN COME BACK HERE.' or 'TURN IT ON, THEN RESTART THE GAME. IT LISTS YOUR HOSTED GAMES ONLINE AND FINDS',-420,-130,840,22,18,true,GRY)
    if not next then T(o,'THE OTHERS\' GAMES (PC AND PHONE). ON THE SAME WIFI PLAYERS WITH IT ON FIND EACH OTHER;',-420,-102,840,22,18,true,GRY)
     T(o,'PLAYERS WITH IT OFF CAN\'T JOIN YOU, AND YOU CAN\'T JOIN THEM.',-420,-74,840,22,18,true,GRY) end
    R(o,-420,-10,410,100,ACC,1);T(o,next and 'TURN IT OFF AGAIN' or 'TURN ON',-420,20,410,40,34,false,DRK)
    H(o,o,'WZMLaNetOn',-420,-10,410,100,function() G.pending[#G.pending+1]='lan:net_p2p='..(next and 0 or 1);cfg.net_p2p_next=next and 0 or 1;st.status=next and 'INTERNET PLAY STAYS OFF.' or 'RESTART THE GAME TO GO ONLINE.';G.laOpen(menu) end)
    R(o,10,-10,410,100,PNL,0.95);T(o,'BACK',10,20,410,40,34,false,WHT)
    H(o,o,'WZMLaNetBack',10,-10,410,100,function() st.mode='ask';st.status=nil;G.laOpen(menu) end)
    G.navFocus.la=G.navFocus.la=='WZMLaNetBack' and 'WZMLaNetBack' or 'WZMLaNetOn'
    return
   end
   local games,other=laNetGames(cfg)
   local up=(tonumber(cfg.net_brokers) or 0)>0
   local sname=G.section() and (' ('..G.secName(G.section())..')') or ''
   T(o,not up and 'CONNECTING TO THE GAME LIST...' or ((#games==0 and ('NO GAMES RIGHT NOW'..sname..'. HOST ONE, OR WAIT A MOMENT.') or (#games..(#games==1 and ' GAME' or ' GAMES')..sname))..(other>0 and ('  |  '..other..' IN '..G.secName(G.section()=='wz' and 'mp' or 'wz')) or '')),-420,-215,840,30,24,true,up and WHT or GRY)
   st.netPage=math.max(0,math.min(st.netPage or 0,math.floor(math.max(#games-1,0)/6)))
   local first
   for r=1,6 do
    local g=games[st.netPage*6+r] if not g then break end
    local y=-175+(r-1)*62
    local busy=g.st~='lobby' or g.im==1
    R(o,-420,y,840,56,PNL,0.95)
    T(o,string.upper(tostring(g.name)),-400,y+12,300,32,28,true,busy and GRY or WHT)
    -- [browser] names: a host on an older build sends the map ref and its MP mode setting for a Warzone map too
    local gmap,gmode=tostring(g.map),tostring(g.mode)
    for _,m in ipairs(BRMAPS) do if m.ref==gmap then gmap=m.name end end
    for _,m in ipairs(lanMaps()) do if m.ref==gmap and m.name then gmap=m.name end end
    local brm=false for _,m in ipairs(BRMAPS) do if m.ref==tostring(g.map) or m.name==gmap then brm=true end end
    if brm and not (gmode:upper():find('ROYALE',1,true) or gmode:upper():find('RESURGENCE',1,true)) then gmode='WARZONE' end
    T(o,string.upper(gmode),-95,y+16,240,26,20,true,GRY)
    T(o,(string.upper(gmap):gsub('^MP_',''):gsub('_',' ')),140,y+16,170,26,20,true,GRY)
    local cnt=tonumber(g.max) and (tostring(g.n)..'/'..tostring(g.max)) or (tostring(g.n)..(tonumber(g.n)==1 and ' PLAYER' or ' PLAYERS'))
    T(o,cnt..(busy and '  IN MATCH' or ''),300,y+6,110,24,20,true,busy and GRY or ACC)
    -- [ping] measured before joining (wzmnet.c: addresses swapped over the broker, then echo packets between the carriers)
    local pg=tonumber(g.ping) or -1
    T(o,pg>=0 and (math.floor(pg)..' MS') or 'PING ...',300,y+32,110,20,16,true,pg<0 and GRY or G.pingColor(pg))
    local gid,gname=g.id,tostring(g.name)
    H(o,o,'WZMLaG'..r,-420,y,840,56,function()
     if busy then st.status='THAT GAME IS IN A MATCH. WAIT FOR ITS LOBBY.';G.laOpen(menu) return end
     if G.lan.hosting then G.lanStop();G.pending[#G.pending+1]='lan:net_host=0' end
     G.pending[#G.pending+1]='lan:net_join='..gid;st.net={id=gid,name=gname,t=0};st.status='ASKING '..string.upper(gname)..'...'
     G.log[#G.log+1]='log:online: internet join '..gname..' ('..gid..')'
     G.laOpen(menu)
    end)
    first=first or ('WZMLaG'..r)
   end
   local more=#games>6
   if more then
    R(o,-420,200,200,70,PNL,0.95);T(o,'< PREV',-420,215,200,40,30,false,WHT)
    H(o,o,'WZMLaNetPrev',-420,200,200,70,function() st.netPage=math.max(0,(st.netPage or 0)-1);G.laOpen(menu) end)
    R(o,-210,200,200,70,PNL,0.95);T(o,'NEXT >',-210,215,200,40,30,false,WHT)
    H(o,o,'WZMLaNetNext',-210,200,200,70,function() st.netPage=(st.netPage or 0)+1;G.laOpen(menu) end)
   end
   R(o,0,200,200,70,PNL,0.95);T(o,'BACK',0,215,200,40,30,false,WHT)
   H(o,o,'WZMLaNetBack',0,200,200,70,function() st.mode='ask';st.status=nil;G.laOpen(menu) end)
   R(o,210,200,210,70,PNL,0.95);T(o,'INTERNET OFF',210,219,210,34,24,false,GRY)
   H(o,o,'WZMLaNetOff',210,200,210,70,function() G.pending[#G.pending+1]='lan:net_p2p=0';cfg.net_p2p_next=0;st.status='INTERNET PLAY IS OFF FROM THE NEXT START.';G.laOpen(menu) end)
   local f=G.navFocus.la
   if not (f and f:find('^WZMLa[GN]')) or (f:find('^WZMLaG') and not first) then G.navFocus.la=first or 'WZMLaNetBack' end
   if st.net then T(o,tostring(cfg.net_join_msg or ''),-420,170,840,24,20,true,ACC) end
  end
  function G.netTick(name)
   local cfg=type(G.cfg)=='table' and G.cfg or {}
   if tonumber(cfg.net_p2p)~=1 then return end
   local st=G.la
   st.nt=(st.nt or 0)+1
   -- hosting: keep our list entry up to date (mode, map, players, lobby / match); gone when hosting stops
   local hosting=G.lan.hosting and not G.lan.joined
   if hosting and st.nt%10==0 then
    local lab=rawget(_G,'ProjectWZMLocalCustomization') lab=type(lab)=='table' and lab or {}
    local mode,map=tostring(lab.mpMode or 'war'),tostring(lab.selectedMap or 'mp_mgl_slaughterhouse')
    for _,m in ipairs(lanModes()) do if m.ref==lab.mpMode and m.name then mode=m.name end end
    for _,m in ipairs(lanMaps()) do if m.ref==lab.selectedMap and m.name then map=m.name end end
    -- [browser] a Warzone map: its own name and the BR mode (RESURGENCE / BATTLE ROYALE + squad size), not the MP mode
    -- setting (a Rebirth Island lobby was listed as "TEAM DEATHMATCH  MGL ESCAPE4  2/12", player video 2026-12-07);
    -- the player limit "12" is MP only (BR: no limit sent, the list shows the player count)
    local maxp='12'
    if not isMPMap(lab.selectedMap) then
     local ok,mn,md=pcall(G.playSummary) if ok and mn and mn~='' then map=mn mode=md end
     maxp='-'
    end
    local n=1 pcall(function() n=#lobbyMembers() end) if n<1 then n=1 end
    local ig=false pcall(function() ig=CONDITIONS.InGame() and true or false end)
    local ad=(mode..'|'..map..'|'..n..'|'..maxp..'|'..(ig and 'match' or 'lobby')):gsub('[\n\r]','')
    G.pending[#G.pending+1]='lan:net_host='..ad;st.netListed=true
   elseif not hosting and st.netListed then st.netListed=nil;G.pending[#G.pending+1]='lan:net_host=0' end
   -- joining: wait for the path, then the normal JOIN BY IP flow to the host's 10.77 address
   local nj=st.net
   if nj then
    nj.t=nj.t+1
    if cfg.net_join=='connected' and not nj.started then
     nj.started=true
     local vip=tostring(cfg.net_join_vip or '')
     G.pending[#G.pending+1]='lan:online=1';G.pending[#G.pending+1]='lan:ip='..vip;G.pending[#G.pending+1]='lan:poll=1'
     st.joining={t=0,ip=vip,name=nj.name};st.status='CONNECTED. JOINING '..string.upper(nj.name)..'...'
     G.log[#G.log+1]='log:online: internet path to '..nj.name..' open ('..tostring(cfg.net_join_msg)..'), joining '..vip
     if G.laRoot and st.menu then G.laOpen(st.menu) end
    elseif cfg.net_join=='failed' and nj.t>2 then
     st.status=tostring(cfg.net_join_msg or 'COULD NOT CONNECT.');st.net=nil;G.pending[#G.pending+1]='lan:net_cancel'
     G.log[#G.log+1]='log:online: internet join failed: '..st.status
     if G.laRoot and st.menu then G.laOpen(st.menu) end
    elseif nj.started and not st.joining then st.net=nil;G.pending[#G.pending+1]='lan:net_cancel' end
   end
   -- the open list follows changes (rebuilt only when something shown changed)
   if G.laRoot and st.mode=='net' and st.menu and name=='MainMenuMobile' then
    if st.nt%15==1 then G.pending[#G.pending+1]='lan:net_ping' end   -- [ping] while the list is open: measure the listed games
    local sig=tostring(cfg.net_brokers)..'/'..tostring(cfg.net_join_msg)
    for _,g in ipairs(laNetGames(cfg)) do local pg=tonumber(g.ping) or -1 sig=sig..'|'..tostring(g.id)..tostring(g.n)..tostring(g.st)..(pg<0 and '-' or tostring(math.floor(pg/10))) end
    if sig~=st.netSig then st.netSig=sig;G.laOpen(st.menu) end
   end
  end
  -- JOIN BY IP: search again every ~2 s until that host answers (or ~10 s), then join the game it reports
  function G.laTick(name,menu)
   local st=G.la
   pcall(G.netTick,name)
   if G.laRoot and name~='MainMenuMobile' then G.laClose() end
   if G.laRoot and st.mode=='ask' and G.lan.hosting and st.menu then   -- [kick] the lobby panel follows joins / leaves
    local ok,h=pcall(G.lobbyScan) local sig=(ok and G.lobbySig(h) or '')..'/'..G.lobbyMax()
    if sig~=st.lobSig then local first=st.lobSig==nil st.lobSig=sig if not first then G.laOpen(st.menu) end end
   end
   local j=st.joining if not j then return end
   j.t=j.t+1
   if j.joined then
    if j.t-j.joined>=10 then st.joining=nil;G.pending[#G.pending+1]='lan:poll=0';G.laClose() end
    return
   end
   -- each search empties the game's found-games list at once, but G.lan.list (from the cfg) still holds the last one
   -- for a tick or two: joining from it took an empty entry (no host address -> join error 41, "unable to connect",
   -- always after the host had restarted its lobby). So only a list that arrived after our own search counts.
   if j.t%10==1 then G.pending[#G.pending+1]='lan:search';j.gen=G.lan.gen end
   if j.gen==nil or G.lan.gen==j.gen then
    if j.t>=50 then
     st.joining=nil;G.pending[#G.pending+1]='lan:poll=0'
     st.status='NO GAME FOUND AT '..j.ip..'. IS IT HOSTING, AND ARE ITS PORTS OPEN?'
     if G.laRoot and st.menu then G.laOpen(st.menu) end
    end
    return
   end
   -- the found games (no addresses in them): our own lobby answers the search too, so games under our own name are skipped
   local list=G.lan.list or {}
   local me=string.lower(tostring(G.pname or (type(G.cfg)=='table' and G.cfg.player_name) or ''))
   local pick
   for i,info in ipairs(list) do local hn=string.lower(tostring(info):match('|hostname|([^|]*)') or '') if hn~=me or me=='' then pick=pick or i end end
   if j.name then for i,info in ipairs(list) do if string.lower(tostring(info):match('|hostname|([^|]*)') or '')==string.lower(j.name) then pick=i break end end end   -- [browser] the host picked in the list
   if pick then
    local name=tostring(list[pick]):match('|hostname|([^|]*)') or j.ip
    G.lanJoin(pick,name)
    j.joined=j.t;st.status='JOINING '..string.upper(name)..'...'
    G.log[#G.log+1]='log:online: joining entry '..pick..' ('..tostring(list[pick])..')'
    if G.laRoot and st.menu then G.laOpen(st.menu) end
   elseif j.t>=50 then
    st.joining=nil;G.pending[#G.pending+1]='lan:poll=0'
    st.status='NO GAME FOUND AT '..j.ip..'. IS IT HOSTING, AND ARE ITS PORTS OPEN?'
    if G.laRoot and st.menu then G.laOpen(st.menu) end
   end
  end

  ------------------------------------------------------------------------------------------------ controller
  local prevRoot=G.opNavRootPrev or G.navRoot;G.opNavRootPrev=prevRoot
  function G.navRoot()
   if not (G.overlay or G.lanOverlay or G.playOverlay) then
    if G.loRoot and G.loFor then
     local ok,t=pcall(function() return LUI.FlowManager.GetStackTop(LUI.FlowManager.GetFlowManager(LUI.primaryRoot)).menu end)
     if ok and t==G.loFor and G.pkRoot and G.pkFor==t then return G.pkRoot,'pk' end
     if ok and t==G.loFor then return G.loRoot,'lo' end
    end
    if G.laRoot and G.topName=='MainMenuMobile' then return G.laRoot,'la' end
    if G.opRoot and G.topName=='MainMenuMobile' then return G.opRoot,'op' end
    if G.ilRoot and G.topName=='MobileIngameLoadoutSelection' then return G.ilRoot,'il' end
    if G.bkRoot and G.topName=='MainMenuMobile' then return G.bkRoot,'bk' end
   end
   return prevRoot()
  end
  local prevEvent=G.opNavEventPrev or G.navEvent;G.opNavEventPrev=prevEvent
  function G.navEvent(k)
   local root,kind=G.navRoot()
   if (k=='L' or k=='R') and (kind=='hub' or kind=='lo' or kind=='op' or kind=='bk') then G.navShown=true;G.pcSwitch(k) return end
   if kind=='op' then return opEvent(k) end
   if kind=='pk' then return G.pkEvent(k) end
   if kind=='la' then
    G.navShown=true
    if k=='B' then if G.la.mode=='ip' or G.la.mode=='net' then G.la.mode='ask';G.la.status=nil;G.la.joining=nil;G.laOpen(G.la.menu) else G.laClose() end return end
    return G.gnOursEvent(k)
   end
   if kind=='bk' then G.navShown=true if k=='B' then G.bkClose() return end return G.gnOursEvent(k) end
   if kind=='il' then
    G.navShown=true
    if k=='B' then pcall(LUI.FlowManager.RequestLeaveMenu,G.ilFor) return end
    if k=='L' or k=='R' then G.il={idx=1,left=0};ilTab(G.ilFor,k=='L' and 1 or 2) return end
    if k=='A' or k=='<' or k=='>' then return ilEvent(k) end
    return G.gnOursEvent(k)
   end
   if kind~='lo' then return prevEvent(k) end
   G.navShown=true
   if G.loAct then return end
   if k=='B' then local m=G.loFor local b=m and find(m,'MobileBackButton',0) if b then press(b) else pcall(LUI.FlowManager.RequestLeaveMenu,m) end return end
   if (k=='l' or k=='r') and secBR()~=nil then return end   -- [section] the side fixes the mode
   if k=='l' or k=='r' then local br=(k=='r') if isBR()~=br then G.loKeepBR=br;G.loKeep=1;G.navFocus.lo='WZMLoRow1';G.loAct={kind='mode',br=br,step=0} end return end
   return G.gnOursEvent(k)
  end
 end
 -- ===== Android launcher (wzm_android.js, setting android_launcher=1) =====================================================
 -- Shown from the first menu of the boot (the game's content install screen) until PLAY, over every menu and Lua state of
 -- the boot (the screen is built again in each new state; wzm_android.js keeps "PLAY pressed" and "game ready").
 -- Left: patch notes (WZMAndroidNotes, built into the bundle by tools/android/make_android.py, plus the server's notes
 -- of an update). Right: the mod update (wzm_android.js updater), the game content (CDNI content packs: download /
 -- pause), map detail (the stream prefetch, Prefetch.Resume / Pause 'mainHub', setting map_detail_dl) and PLAY. The game
 -- keeps loading behind it; PLAY waits for the main menu to be ready (cfg.boot_ready) and then lets the player in.
 G.LN_LINES=21
 local LN_YEL,LN_YEL2,LN_INK,LN_STRIP,LN_STRIPT=15527024,13487690,1710618,6052922,15856964
 local function lnNat(t,hex) if type(t)~='table' then return nil end for k,v in pairs(t) do if tostring(k):find(hex,1,true) then return v end end end
 local function lnGB(n) n=tonumber(n) or 0 if n>=1073741824 then return string.format('%.1f GB',n/1073741824) end return string.format('%d MB',math.floor(n/1048576+0.5)) end
 local function lnKB(n) n=tonumber(n) or 0 if n>=1048576 then return string.format('%.1f MB',n/1048576) end return string.format('%d KB',math.floor(n/1024)) end
 local function lnWrap(s,n)
  local out={}
  for para in (tostring(s or '')..'\n'):gmatch('(.-)\r?\n') do
   local ind=para:match('^%s*%- ') and '   ' or ''
   local line=''
   for w in para:gmatch('%S+') do
    if line~='' and #line+1+#w>n then out[#out+1]=line;line=ind..w else line=(line=='') and w or (line..' '..w) end
   end
   out[#out+1]=line
  end
  return out
 end
 -- the content packs that make up the game (mandatory, deferred mandatory, maps; not the language packs)
 function G.lnContent(force)
  -- only on the main menu: during splash_screens (state change) the CDNI natives read a null pointer; pcall can't
  -- catch that, the native fault leaves the Lua state broken and the game crashed in LuaJIT a little later (S25 /
  -- Z Flip 7, 2026-12-02, "access violation accessing 0x0" at step ln every 2 s). Elsewhere: the last values.
  -- Galaxy A55 (2026-12-02): they also fault on MainMenuMobile in the first seconds of a Lua state (the game switches
  -- states right after the menu shows) and now and then later. So only after the menu has been up for 6 s in this
  -- state (G.lnStable, counted in G.lnTick), and G.lnTick stops asking once the launcher page is closed.
  if G.topName~='MainMenuMobile' or not G.lnStable then return G.lnContentLast end
  -- HONOR CRT-NX3 (2026-12-03, build 2040): they also faulted on a main menu that had been up for minutes, with the
  -- pack summary asking every 2 s (and, with LAUNCHER AT START off, asking forever). So ask as rarely as possible:
  -- at most every 10 s (50 ticks), and not again in this Lua state once all content is installed, unless a
  -- download / pause button was used (force).
  local now=G.lnClock or 0
  if not force and (G.lnContentDone or (G.lnContentAt and now-G.lnContentAt<50)) then return G.lnContentLast end
  G.lnContentAt=now
  local C=rawget(_G,'CDNI'); local f=lnNat(C,'54a1c71f3a918166')
  if not f then return nil end
  local ok,p=pcall(f); if not ok or type(p)~='table' then return nil end
  local s={tot=0,got=0,missing=0,busy=0,paused=0,n=0,packs={}}
  for _,k in ipairs(p) do if k.type==1 or k.type==2 or k.type==4 then
   s.n=s.n+1;s.packs[#s.packs+1]=k
   s.tot=s.tot+(tonumber(k.totalSize) or 0);s.got=s.got+(tonumber(k.downloadedSize) or 0)
   if k.status==0 then s.missing=s.missing+1 elseif k.status==3 then s.paused=s.paused+1 elseif k.status~=5 then s.busy=s.busy+1 end
  end end
  local fr=lnNat(C,'23fc63ed12ab701d'); if fr then local ok2,v=pcall(fr) if ok2 then s.free=tonumber(v) end end
  G.lnContentLast=s
  G.lnContentDone=(s.missing+s.paused+s.busy==0)
  return s
 end
 function G.lnDownload(start)
  local s=G.lnContent(true); local C=rawget(_G,'CDNI'); if not s then return end
  local dl,pause=lnNat(C,'d405c27a630cef14'),lnNat(C,'eaa122ad0637573f')
  local n=0
  for _,k in ipairs(s.packs) do
   if start and (k.status==0 or k.status==3) and dl then if pcall(dl,k.index,0) then n=n+1 end
   elseif not start and k.status~=0 and k.status~=3 and k.status~=5 and pause then if pcall(pause,k.index) then n=n+1 end end
  end
  G.log[#G.log+1]='log:launcher: content '..(start and 'download started' or 'download paused')..' ('..n..' pack(s))'
  G.lnContentDone=nil;G.lnContentAt=nil   -- the pack states change now: the next summary asks again
 end
 -- the map detail stream (the phone's "download map detail"): on / off, applied once per Lua state after the Lab has
 -- started it (lab.streamingInitialized in defaultLua.lua)
 function G.lnMapDetail(cfg)
  local want=tonumber(cfg.map_detail_dl)~=0
  local lab=rawget(_G,'ProjectWZMLocalCustomization')
  if not (type(lab)=='table' and lab.streamingInitialized) or G.lnPf==want then return end
  local f=lnNat(rawget(_G,'Prefetch'),want and '9b55c27cd76b4eea' or '49c3daa7c502684d')
  if f and pcall(f,'mainHub') then G.lnPf=want;G.log[#G.log+1]='log:launcher: map detail download '..(want and 'on' or 'off') end
 end
 function G.lnClose() local o=G.lnRoot;G.lnRoot=nil;G.lnFor=nil;G.lnSig=nil;if o then pcall(function() o:RemoveFromParent() end) end end
 function G.lnPlay() if not G.lnWant then G.lnWant=true;G.cmd('launcher','play');G.log[#G.log+1]='log:launcher: play' end end
 function G.lnScroll(d) G.lnTop=math.max(1,(G.lnTop or 1)+d*(G.LN_LINES-3));G.lnNotesShown=nil end
 local function lnModState(c)
  local st=tostring(c.upd_state or '')
  if st=='checking' then return 'CHECKING FOR UPDATES...','',nil end
  if st=='current' then return 'UP TO DATE','THE NEWEST BUILD IS INSTALLED.','check' end
  if st=='available' then return 'UPDATE: BUILD '..tostring(c.upd_remote),(tonumber(c.upd_size) or 0)>0 and ('DOWNLOAD SIZE '..lnKB(c.upd_size)) or '','download' end
  if st=='downloading' then return 'DOWNLOADING BUILD '..tostring(c.upd_remote),lnKB(c.upd_got)..((tonumber(c.upd_size) or 0)>0 and (' / '..lnKB(c.upd_size)) or ''),nil end
  if st=='ready' then local r=tonumber(c.upd_restart) or 0 return 'BUILD '..tostring(c.upd_have)..' DOWNLOADED',r>0 and ('THE GAME RESTARTS ITSELF IN '..r..' S.') or 'CLOSE AND REOPEN THE GAME TO USE IT.',nil end
  if st=='error' then return 'UPDATE CHECK FAILED',string.upper(tostring(c.upd_err or ''):sub(1,70)),'check' end
  return 'NOT CHECKED YET','','check'
 end
 local function lnContentState(s)
  if not s then return 'CHECKING THE GAME CONTENT...','',nil end
  local free=s.free and ('  |  '..lnGB(s.free)..' FREE') or ''
  if s.busy>0 then return 'DOWNLOADING '..lnGB(s.got)..' / '..lnGB(s.tot),s.busy..' PACK(S) IN PROGRESS'..free,'pause' end
  if s.missing+s.paused>0 then return lnGB(s.got)..' / '..lnGB(s.tot)..' INSTALLED',(s.missing+s.paused)..' PACK(S) NOT DOWNLOADED'..free,'download' end
  return 'ALL CONTENT INSTALLED',lnGB(s.tot)..' IN '..s.n..' PACK(S)'..free,nil
 end
 function G.lnBuild(parent,cfg,sig)
  G.lnClose()
  local o=LUI.UIButton.new();o.id='WZMLauncher';o:SetAnchorsAndPosition(0,0,0,0,0,0,0,0)
  o:registerEventHandler('button_action',function() return true end)   -- takes the touches the game's menu would get
  local bg=LUI.UIImage.new();bg:SetAnchorsAndPosition(0,0,0,0,0,0,0,0);bg:SetRGBFromInt(526344);o:addElement(bg)
  pcall(function() local pic=LUI.UIImage.new();pic:SetAnchorsAndPosition(0,0,0,0,0,0,0,0);pic:setImage(RegisterMaterial('loading_mp_generic_bg'));pic:SetAlpha(0.25);o:addElement(pic) end)
  rect(o,-960,-540,1920,90,0,0.8)
  colored(text(o,'WARZONE MOBILE',-920,-516,700,46,40,true),LN_YEL)
  colored(text(o,'RECOMP MOD  |  BUILD '..tostring(cfg.build or '?'),280,-508,640,30,24,false),GREY)
  local T={};G.lnT=T
  -- patch notes
  rect(o,-920,-420,880,860,PANEL,0.92);rect(o,-920,-420,880,5,LN_YEL,1)
  colored(text(o,'PATCH NOTES',-890,-400,820,40,34,true),LN_YEL)
  T.notes={} for i=1,G.LN_LINES do T.notes[i]=text(o,'',-890,-342+(i-1)*33,820,30,22,true) end
  button(o,'WZMLnUp','PAGE UP',-890,378,200,46,false,function() G.lnScroll(-1) end,22)
  button(o,'WZMLnDown','PAGE DOWN',-670,378,200,46,false,function() G.lnScroll(1) end,22)
  G.tsAdd(o,-920,-350,880,G.LN_LINES*33,33,false,function(d) G.lnTop=math.max(1,(G.lnTop or 1)+d);G.lnNotesShown=nil end)
  T.page=colored(text(o,'',-440,388,380,30,20,false),GREY)
  -- cards
  local function card(y,h,title) rect(o,40,y,880,h,PANEL,0.92);rect(o,40,y,6,h,LN_YEL,1);colored(text(o,title,70,y+16,500,34,28,true),LN_YEL) end
  local m1,m2,mAct=lnModState(cfg)
  card(-420,170,'RECOMP MOD')
  T.m1=text(o,m1,70,-354,560,34,26,true);T.m2=colored(text(o,m2,70,-312,560,30,21,true),GREY)
  if mAct=='download' then button(o,'WZMLnModDl','DOWNLOAD',660,-350,230,70,true,function() G.cmd('upd','download') end,26)
  elseif mAct=='check' then button(o,'WZMLnModCheck','CHECK',660,-350,230,70,false,function() G.cmd('upd','check') end,26) end
  local c1,c2,cAct=lnContentState(G.lnContent())
  card(-230,170,'GAME CONTENT')
  T.c1=text(o,c1,70,-164,560,34,26,true);T.c2=colored(text(o,c2,70,-122,560,30,21,true),GREY)
  if cAct=='download' then button(o,'WZMLnContentDl','DOWNLOAD',660,-160,230,70,true,function() G.lnDownload(true) end,26)
  elseif cAct=='pause' then button(o,'WZMLnContentPause','PAUSE',660,-160,230,70,false,function() G.lnDownload(false) end,26) end
  card(-40,170,'MAP DETAIL')
  text(o,'HIGH-DETAIL MAP DATA, DOWNLOADED IN THE',70,26,560,30,21,true)
  text(o,'BACKGROUND WHILE YOU PLAY.',70,58,560,30,21,true)
  local md=tonumber(cfg.map_detail_dl)~=0
  button(o,'WZMLnMdOn','ON',660,-26,110,60,md,function() G.cmd('map_detail_dl',1) end,24)
  button(o,'WZMLnMdOff','OFF',780,-26,110,60,not md,function() G.cmd('map_detail_dl',0) end,24)
  -- PLAY (the lobby's button: yellow, olive strip below)
  rect(o,40,170,880,190,LN_YEL,1)
  T.play=colored(text(o,'',40,215,880,90,80,false),LN_INK)
  rect(o,40,360,880,64,LN_STRIP,1)
  T.strip=colored(text(o,'',40,377,880,32,26,false),LN_STRIPT)
  hit(o,'WZMLnPlay',40,170,880,254,function() G.lnPlay() end)
  G.navFocus.ln=G.navFocus.ln or 'WZMLnPlay'
  G.lnNotesShown=nil;G.lnSig=sig
  parent:addElement(o);G.lnRoot=o;G.lnFor=parent
 end
 function G.lnUpdate(cfg)
  local T=G.lnT; if not T then return end
  -- notes (rebuilt when the page or the text changes)
  local srv=(cfg.upd_state=='available' or cfg.upd_state=='downloading' or cfg.upd_state=='ready') and tostring(cfg.upd_notes or '') or ''
  local key=tostring(G.lnTop or 1)..'|'..srv
  if G.lnNotesShown~=key then
   G.lnNotesShown=key
   local all={}
   if srv~='' then all[#all+1]='# NEW IN BUILD '..tostring(cfg.upd_remote) for _,l in ipairs(lnWrap(string.upper(srv),66)) do all[#all+1]=l end all[#all+1]='' end
   for _,l in ipairs(lnWrap(rawget(_G,'WZMAndroidNotes') or 'NO NOTES IN THIS BUILD.',66)) do all[#all+1]=l end
   local top=math.min(G.lnTop or 1,math.max(1,#all-G.LN_LINES+1));G.lnTop=top
   for i=1,G.LN_LINES do
    local l=all[top+i-1] or ''
    local head=l:sub(1,2)=='# '
    pcall(function() T.notes[i]:setText(head and l:sub(3) or l);T.notes[i]:SetRGBFromInt(head and LN_YEL or 16777215) end)
   end
   pcall(function() T.page:setText(#all>G.LN_LINES and ('LINES '..top..'-'..math.min(#all,top+G.LN_LINES-1)..' OF '..#all) or '') end)
  end
  local m1,m2=lnModState(cfg);pcall(function() T.m1:setText(m1);T.m2:setText(m2) end)
  local c1,c2=lnContentState(G.lnContent());pcall(function() T.c1:setText(c1);T.c2:setText(c2) end)
  local ready=tonumber(cfg.boot_ready)==1
  local want=G.lnWant or tonumber(cfg.launcher_want)==1
  pcall(function()
   T.play:setText(ready and 'PLAY' or (want and 'STARTING' or 'PLAY'))
   T.strip:setText(ready and 'OFFLINE  |  RECOMP MOD' or (want and 'THE GAME IS STILL LOADING, IT STARTS BY ITSELF' or 'THE GAME IS LOADING IN THE BACKGROUND...'))
  end)
 end
 function G.lnTick(top,name,cfg)
  if type(cfg)~='table' or not G.android then return end
  -- the game's content natives (CDNI pack list / downloads, Prefetch) fault natively at times (null pointer; pcall can't
  -- catch it, the game dies a few seconds later): only call them once the main menu has been up for 6 s (30 ticks) in
  -- this Lua state, and the pack summary / content buttons only while the launcher page is open
  G.lnClock=(G.lnClock or 0)+1
  if name=='MainMenuMobile' then G.lnMenuT=(G.lnMenuT or 0)+1 else G.lnMenuT=0 end
  G.lnStable=G.lnMenuT>=30
  if G.lnStable then pcall(G.lnMapDetail,cfg) end
  -- launcher_page (wzm_android.js): LAUNCHER AT START is on and the page has not been closed yet. With the launcher
  -- off launcher_done never turns 1, so this used to poll the content natives every 2 s for the whole session (HONOR).
  local pageOpen=tonumber(cfg.launcher_page)==1 and tonumber(cfg.launcher_done)~=1
  -- the launcher page's content buttons (wzm_android.js content_req) and the pack summary it shows (lnp: lines)
  local rid=tonumber(cfg.content_req_id) or 0
  if pageOpen and G.lnStable and rid>0 and rid~=G.lnReqDone and (cfg.content_req=='download' or cfg.content_req=='pause') and G.lnContent() then
   G.lnReqDone=rid;G.lnDownload(cfg.content_req=='download');G.cmd('content_req_done',rid)
  end
  G.lnPackT=(G.lnPackT or 0)+1
  if pageOpen and G.lnStable and G.lnPackT%10==1 then local s=G.lnContent()
   if s then local j=string.format('{"tot":%.0f,"got":%.0f,"missing":%d,"busy":%d,"paused":%d,"n":%d,"free":%.0f}',s.tot,s.got,s.missing,s.busy,s.paused,s.n,s.free or 0)
    if j~=G.lnPackJ then G.lnPackJ=j;G.pending[#G.pending+1]='lnp:'..j end end end
  if tonumber(cfg.launcher_on)~=1 then if G.lnRoot then G.lnClose() end return end
  local menu=top and top.menu; if not menu then return end
  if not G.lnAsked then G.lnAsked=true
   if tonumber(cfg.auto_update)~=0 and tostring(cfg.upd_state or '')=='' then G.cmd('upd','check') end end
  local _,_,mAct=lnModState(cfg); local _,_,cAct=lnContentState(G.lnContent())
  local sig=tostring(mAct)..'|'..tostring(cAct)..'|'..tostring(cfg.map_detail_dl)
  if G.lnFor~=menu or G.lnSig~=sig or not G.lnRoot then G.lnBuild(menu,cfg,sig) end
  -- stay the last (topmost) child of the menu: the PC main menu and other overlays are added later
  local last,c=nil,menu:getFirstChild() while c do last=c;c=c:getNextSibling() end
  if last~=G.lnRoot then pcall(function() G.lnRoot:RemoveFromParent();menu:addElement(G.lnRoot) end) end
  G.lnUpdate(cfg)
 end
 do local prevRoot,prevEvent=G.navRoot,G.navEvent
  function G.navRoot() if G.lnRoot then return G.lnRoot,'ln' end return prevRoot() end
  function G.navEvent(k)
   if G.lnRoot then
    if k=='S' then G.lnPlay() return end
    if k=='L' or k=='R' then G.lnScroll(k=='L' and -1 or 1) return end
    if k=='B' then return end
   end
   return prevEvent(k)
  end
 end
 -- PC mouse wheel on our pages (w = up, W = down, from runtime/shims_window.c while set:wheel_nav=1): one notch = one step
 -- of the page's list, like up / down (the list scrolls with it); OPERATORS: the operator row left / right; the in-match
 -- loadouts: left / right; the main menu hub has no list: nothing (the old swipe could hit START MATCH there)
 do local prevEvent=G.navEvent
  function G.navEvent(k)
   if k=='w' or k=='W' then
    local _,kind=G.navRoot()
    if not kind or kind=='hub' or kind=='aar' or kind=='game' then return end
    if kind=='op' then return prevEvent(k) end
    if kind=='il' then return prevEvent(k=='w' and '<' or '>') end
    if kind=='ln' then if G.lnScroll then G.lnScroll(k=='w' and -1 or 1) end return end
    k=(k=='w') and 'U' or 'D'
   end
   return prevEvent(k)
  end
 end
 -- [gfxui] the settings page's own up / down / left / right / wheel (outermost, after the wheel mapping above)
 -- controller / wheel on this page: up / down row by row (key rows: SET / ADD / RESET columns), tabs above, DONE below
 do local prev=G.gfxNavPrev or G.navEvent;G.gfxNavPrev=prev
  function G.navEvent(k)
   local root,kind=G.navRoot()
   if kind~='gfx' or not G.gfxLines then return prev(k) end
   if k=='w' or k=='W' then G.gfxScroll(k=='w' and -2 or 2) return end
   if k=='L' or k=='R' then G.gfxTop=1 return prev(k) end
   if k~='U' and k~='D' and k~='<' and k~='>' then return prev(k) end
   G.navShown=true
   local f=tostring(G.navFocus.gfx or '')
   local L=G.gfxLines
   local at,col
   if f:find('^WZMGfxTab') then at='tab' elseif f=='WZMGfxDone' then at='done' else
    for i,l in ipairs(L) do if not l.head then
     if f=='WZMGfxRow_'..tostring(l.key or l.kb) then at=i;col=1 end
     if l.kb then for c,s in ipairs({'Set','Add','Reset'}) do if f=='WZMKb'..s..'_'..l.kb then at=i;col=c end end end
    end end
   end
   local function rowId(i,c) local l=L[i] if l.kb then return 'WZMKb'..({'Set','Add','Reset'})[math.max(1,math.min(3,c or 1))]..'_'..l.kb end return 'WZMGfxRow_'..tostring(l.key) end
   local function go(i,c) G.navFocus.gfx=rowId(i,c);G.gfxWant=i;G.gfxWantEnd=i;G.close();G.open(G.parent) end
   local function step(i,d) local j=i+d while L[j] and L[j].head do j=j+d end return L[j] and j or nil end
   if k=='U' or k=='D' then
    local dn=k=='D'
    if at=='tab' then if dn then local i=step(G.gfxTop-1,1) if i then go(i,1) end end return end
    if at=='done' then if not dn then local i=step(#L+1,-1) if i then go(i,col) end end return end
    if not at then local i=step(G.gfxTop-1,1) if i then go(i,1) end return end
    local j=step(at,dn and 1 or -1)
    if j then go(j,col)
    elseif dn then G.navFocus.gfx='WZMGfxDone';G.close();G.open(G.parent)
    else G.navFocus.gfx='WZMGfxTab'..G.tab;G.gfxTop=1;G.close();G.open(G.parent) end
    return
   end
   local d=(k=='>') and 1 or -1
   if at=='tab' then local n=#G.tabs G.tab=((G.tab-1+d)%n)+1;G.gfxTop=1;G.navFocus.gfx='WZMGfxTab'..G.tab;G.close();G.open(G.parent) return end
   if type(at)=='number' then local l=L[at]
    if l.kb then go(at,math.max(1,math.min(3,(col or 1)+d))) return end
    if l.opts then G.gfxWant=at;G.gfxWantEnd=at;G.gfxStep(l,d) end
   end
  end
 end
 -- [gfxui] pages drawn by G.listPage (MATCH RULES, BOT SETTINGS): up / down row by row (the list scrolls), left / right
 -- change the value, the buttons at the bottom below the last row
 do local prev=G.listNavPrev or G.navEvent;G.listNavPrev=prev
  function G.navEvent(k)
   local root,kind=G.navRoot()
   local c=G.listCtx
   if kind~='play' or (G.playKind~='rules' and G.playKind~='bots') or not c or G.listFor~=root then return prev(k) end
   if k=='w' or k=='W' then G.listScroll(k=='w' and -2 or 2) return end
   if k~='U' and k~='D' and k~='<' and k~='>' then return prev(k) end
   G.navShown=true
   local L=c.L local F=G.listFoot or {} local f=tostring(G.navFocus.play or '')
   local at,fi
   for i,b in ipairs(F) do if f==b[1] then at='foot';fi=i end end
   if not at then for i,l in ipairs(L) do if not l.head and f=='WZMList_'..l.id then at=i end end end
   local function step(i,d) local j=i+d while L[j] and L[j].head do j=j+d end return L[j] and j or nil end
   local function go(i) G.navFocus.play='WZMList_'..L[i].id;G.listFocus=G.navFocus.play;G.listWant=i;c.a.reopen() end
   if k=='U' or k=='D' then
    local dn=k=='D'
    if at=='foot' then if not dn then local i=step(#L+1,-1) if i then go(i) end end return end
    if not at then local i=step((G.listTop or 1)-1,1) if i then go(i) end return end
    local j=step(at,dn and 1 or -1)
    if j then go(j) elseif dn and F[1] then G.navFocus.play=F[1][1];G.listFocus=F[1][1];c.a.reopen() end
    return
   end
   local d=(k=='>') and 1 or -1
   if at=='foot' then local j=math.max(1,math.min(#F,fi+d)) G.navFocus.play=F[j][1];G.listFocus=F[j][1];c.a.reopen() return end
   if type(at)=='number' and L[at]._step then L[at]._step(d) end
  end
 end
 -- Android: the menu tick only runs at 5 Hz (wzm_android.js calls it from its lua_pcall hook every 200 ms), so a game
 -- menu we replace (main menu hub, Gear Up -> LOADOUTS, Gunsmith, in-match loadouts) was drawn by the game for up to
 -- 0.2 s (plus its fade-in) every time it opened or came back, before our page and the hiding came. LUI.FlowManager.Frame
 -- runs once per frame (checked on the RP4 Pro: 60 calls a second): wrapped once per Lua state, it runs the page /
 -- hide steps in the first 3 frames after the top menu changes, before that frame is drawn. Only those steps (no nav,
 -- no launcher, no settings): their log lines and commands wait in G.log / G.pending for the next 5 Hz tick.
 -- PC too (2026-12-02): runtime/lab_offline.c also ticks at 5 Hz (lua_pcall hook on the engine thread, same as the
 -- frame), and the same open / return flash was measured there (fresh game widgets visible until the next tick).
 do
  local FSTEP={MainMenuMobile=true,MobileCustomizationHub=true,MobileGunsmithTabsMenu=true,MobileAttachmentSelect=true,MobileIngameLoadoutSelection=true}
  function G.frameStep()
   if G.fsOff then return end
   local top=topMenu()
   local m=top and top.menu
   if m~=G.fsMenu then G.fsMenu=m;G.fsLeft=3 end
   if (G.fsLeft or 0)<=0 then pcall(G.fsKeepHidden,top,m) return end
   G.fsLeft=G.fsLeft-1
   local name=top and top.name
   if not m or not FSTEP[name] or G.lnRoot or not G.unlocked or type(G.cfg)~='table' or G.cfg.menu_style=='mobile' then return end
   local saved=G.step;G.step='frame'
   G.topName=name
   if name=='MainMenuMobile' then
    if tonumber(G.cfg.hub_full)~=1 then pcall(G.hideHub,top) end
    pcall(G.pcHub,top)
    -- the game's LOADING / STREAMING spinners of the operator model (MobileModelLoadingWidget, twice, and the hub's
    -- HighMipsLoading) came and went in the middle of the PC main menu while models streamed: pinned hidden too
    if G.pcRoot and G.nfHide then
     local c=m:getFirstChild() while c do if c.id=='MobileModelLoadingWidget' then G.nfHide(c,'pcload') end c=c:getNextSibling() end
     local L=m.MobileMainHubLayout if L and L.HighMipsLoading then G.nfHide(L.HighMipsLoading,'pcload') end
    end
   end
   pcall(G.loTick,top,name)
   pcall(G.gsTick,top,name)
   G.fsRuns=(G.fsRuns or 0)+1
   G.step=saved
  end
  -- MAIN MENU STYLE -> MOBILE while the PC hub is up: a hub widget hidden in the first frame of its menu (frame hook)
  -- never ran the game's fade-in, so the alpha G.pcUnhub gives back is 0 (seen on the RP4: play panel, tabs, header
  -- left, season header stayed invisible). Such widgets get their usual alpha (as on a fresh mobile hub) instead.
  function G.pcUnhubFix(menu)
   local L=menu and menu.MobileMainHubLayout
   if not L then return end
   local def={{L.MobilePlayPanel,1},{L.MobileMainHubBottomLeftMenuStack,1},{L.HeaderRight,1},{L.HeaderLeft,1},{L.TopoSeasonHeader,1},
    {L.MatchSummaryBtn,1},{L.SeasonGlow,0.4},{L.Glow,0.6},{L.MatchmakingBanner,1},{menu.MobileEventCountdownPanel,1}}
   for i=1,#def do local w,a=def[i][1],def[i][2]
    if w and not w._wzmPin and w.GetAlpha then local ok,v=pcall(w.GetAlpha,w) if ok and v==0 then pcall(w.SetAlpha,w,a) end end
   end
  end
  -- after those 3 frames, every frame: only the cheap hide of what is under our main menu hub / LOADOUTS page. The game
  -- builds parts of its hub and Gear Up later than that (on PC up to the next 5 Hz tick: HeaderRight, MatchSummaryBtn,
  -- MatchmakingBanner, MobileEventCountdownPanel, PleaseWait, Glow came back new and visible after every return to
  -- the main menu, measured 2026-12-02), and they are hidden in the frame they appear in
  function G.fsKeepHidden(top,m)
   if not m or not top or G.fsOff or G.lnRoot or type(G.cfg)~='table' or G.cfg.menu_style=='mobile' then return end
   local name=top.name
   if name=='MainMenuMobile' then
    if G.pcFor==m and G.pcRoot then
     G.pcHubHide(m)
     local c=m:getFirstChild() while c do if c.id=='MobileModelLoadingWidget' then G.nfHide(c,'pcload') end c=c:getNextSibling() end
     local L=m.MobileMainHubLayout if L and L.HighMipsLoading then G.nfHide(L.HighMipsLoading,'pcload') end
    end
   elseif name=='MobileCustomizationHub' then
    if G.loFor==m and G.loRoot and not G.loAct and G.loHideRest then G.loHideRest(m) end
   end
  end
  function G.frameInstall()
   local FM=LUI and LUI.FlowManager
   if type(FM)~='table' or rawget(FM,'_wzmFrameReal') or type(FM.Frame)~='function' then return end
   local real=FM.Frame
   local function after(...) local g=rawget(_G,'ProjectWZMGfx') if g and g.frameStep then pcall(g.frameStep) end return ... end
   rawset(FM,'_wzmFrameReal',real)
   FM.Frame=function(...) return after(real(...)) end
   G.log[#G.log+1]='log:noflash: menu frame hook on'
  end
 end
 -- model-subscription guard: an error in a subscription callback is fatal in matches (the engine resets the whole LUI,
 -- every global is lost; a joined LAN match on Android hit this ~2x/s in MobileIngameLoadoutSelection.lua:80 ->
 -- 5 fps, player stuck spectating, 2026-12-02). Run the callbacks under xpcall: log the error once with the failing
 -- function's locals / upvalues and skip it, as the game itself does in the front end.
 function G.subGuard()
  local E=rawget(_G,'LUI') and LUI.UIElement
  if type(E)~='table' or rawget(E,'_wzmSubGuard') then return end
  local dbg=rawget(_G,'debug')
  G.subErrN=G.subErrN or 0
  local function describe(v) local t=type(v) if t=='string' then return string.format('%q',v:sub(1,40)) elseif t=='number' or t=='boolean' or t=='nil' then return tostring(v) end return t end
  local function handler(m)
   G.subErrN=G.subErrN+1
   if G.subErrN>3 and G.subErrN%200~=0 then return m end
   local d={'log:subscription error #'..G.subErrN..': '..tostring(m)}
   if dbg and dbg.getinfo then
    pcall(function()
     local lv=2 while lv<8 do local x=dbg.getinfo(lv,'S') if not x or x.what~='C' then break end lv=lv+1 end
     local i=dbg.getinfo(lv,'Slf')
     if i then
      d[#d+1]=' at '..tostring(i.short_src)..':'..tostring(i.currentline)..' (fn '..tostring(i.linedefined)..'-'..tostring(i.lastlinedefined)..')'
      local loc={} for k=1,40 do local n,v=dbg.getlocal(lv,k) if not n then break end loc[#loc+1]=n..'='..describe(v) end
      d[#d+1]=' locals: '..table.concat(loc,', ')
      local up={} if i.func then for k=1,60 do local n,v=dbg.getupvalue(i.func,k) if not n then break end up[#up+1]=n..'='..describe(v) end end
      d[#d+1]=' upvalues: '..table.concat(up,', ')
     end
    end)
   end
   G.log[#G.log+1]=table.concat(d,'')
   return m
  end
  local function wrapArgs(...)
   local n=select('#',...) local a={...}
   for k=1,n do
    if type(a[k])=='function' then
     local f0=a[k]
     a[k]=function(...) local ok,r=xpcall(f0,handler,...) if ok then return r end end
     break
    end
   end
   return unpack(a,1,n)
  end
  for _,name in ipairs({'SubscribeToModel','SubscribeToInputTypeModel','SubscribeToModelThroughElement'}) do
   local real=rawget(E,name)
   if type(real)=='function' then E[name]=function(self,...) return real(self,wrapArgs(...)) end end
  end
  rawset(E,'_wzmSubGuard',true)
  G.log[#G.log+1]='log:subscription guard on'
 end
 -- LAN client: LOADOUT.GetMobileFavoriteLoadoutIndex returns nil (the favorites data of a joined player has no
 -- favorite loadout), and MobileIngameLoadoutSelection.lua:80 does arithmetic on it -> the in-game loadout menu fails,
 -- the player cannot spawn (2026-12-02, phone joined to the PC). Default the index to 0, as the host gets. If the menu
 -- was already built broken when this goes in (the in-match LUI builds it before our first tick), build it again.
 local function findElement(pat)
  local found
  local function g(e,k) local ok,v=pcall(function() return e[k] end) if ok then return v end end
  local function walk(e,d)
   if found or not e or d>6 then return end
   if tostring(g(e,'id')):find(pat,1,true) then found=e return end
   local ok,c=pcall(function() return e:getFirstChild() end)
   if not ok then return end
   while c do walk(c,d+1) local ok2,n=pcall(function() return c:getNextSibling() end) c=ok2 and n or nil end
  end
  walk(LUI.primaryRoot,0)
  return found
 end
 function G.favFix(name)
  local L=rawget(_G,'LOADOUT')
  if type(L)~='table' or type(L.GetMobileFavoriteLoadoutIndex)~='function' or rawget(L,'_wzmFavReal') then return end
  local real=L.GetMobileFavoriteLoadoutIndex
  rawset(L,'_wzmFavReal',real)
  L.GetMobileFavoriteLoadoutIndex=function(...) local ok,r=pcall(real,...) if ok and r~=nil then return r end return 0 end
  local ok,r=pcall(real,0)
  G.log[#G.log+1]='log:favorite loadout index guard on (game value '..tostring(ok and r)..')'
  if name=='MobileIngameLoadoutSelection' and ok and r==nil then
   local m=findElement('MobileIngameLoadoutSelection')
   local h=m and m.m_eventHandlers and m.m_eventHandlers.menu_create
   if h then local ok2,e=pcall(h,m,{name='menu_create',controller=0}) G.log[#G.log+1]='log:in-game loadout menu built again: '..tostring(ok2)..(ok2 and '' or (' '..tostring(e))) end
  end
 end
 -- The game's ModeFencePopup ("LOADING... Loading Assets...", modal) sometimes stays over the main menu for good after
 -- the boot (Retroid 2026-12-02 19:49, opened from MobileBootSequenceStatus, MP assets already reported ready): the
 -- menus are then hidden and nothing reacts. Over MainMenuMobile for 10 s while the MP assets are ready -> close it.
 function G.mfTick(name)
  if name~='MainMenuMobile' and name~='ModeFencePopup' then G.mfT=nil return end   -- our top menu is the popup itself
  local fm=LUI.FlowManager.GetFlowManager(LUI.primaryRoot)
  local mi,main for _,m in ipairs(fm and fm.menuInfoStack or {}) do if m.name=='ModeFencePopup' then mi=m elseif m.name=='MainMenuMobile' then main=true end end
  if not mi or not mi.menu or not main then G.mfT=nil return end
  G.mfT=(G.mfT or 0)+1
  if G.mfT<50 then return end
  local ready=false
  pcall(function() for k,v in pairs(Engine) do if tostring(k):find('9258f49f515f97b',1,true) then ready=v() and true or false end end end)
  if not ready then if G.mfT%150==0 then G.log[#G.log+1]='log:mode fence popup still open after '..math.floor(G.mfT/5)..' s, MP assets not ready' end return end
  local ok,err=pcall(function() LUI.FlowManager.RequestLeaveMenu(mi.menu) end)
  G.log[#G.log+1]='log:mode fence popup closed after '..math.floor(G.mfT/5)..' s'..(ok and '' or (' (failed: '..tostring(err)..')'))
  G.mfT=nil
 end
 -- ===== [leavefix] (2026-12-10) LEAVE GAME that does nothing (BR host, mostly the 2nd+ match of a session) =========
 -- The pause menu's LEAVE GAME (EndGameUtils.lua:108 leaveGameButtonAction) calls Engine[#xf0a98e9884853762](stop, why)
 -- with stop = not <we host the lobby>. For the host (every local match) stop is false: 0x20e5954 only takes the local
 -- player out of the lobby party, and the match exit follows from that. From the second match of a session on (Lab
 -- start re-creates the lobby, the party leave no longer ends the match) the popup closed and the match went on
 -- (Retroid: Rebirth 1st leave fine, 2nd stuck every time; A55 player log 2026-12-08). stop = true (0x20e5788:
 -- "hostmigration_start" / "disconnect" queued in the command buffer) always gets out, back to a working main menu.
 -- A working leave replaces this Lua state within ~1 s; if this state still sees the match 4 s after a party leave,
 -- the stop-server leave is sent once.
 -- [lobbykeep] (2026-12-13) a guest's way out of a finished match: RETURN TO MENU on the match summary (the summary skip
 -- presses it by itself after 2 s) runs the game's leave, Engine[#xf0a98e9884853762](true) = 0x20e5788, which leaves BOTH
 -- parties before it queues "disconnect": the guest dropped out of the host's lobby after every match. Queuing only
 -- "disconnect" does not help: on the Retroid that took the lobby party down too. So a guest in an online lobby does not
 -- leave a finished match at all: it waits for the host, whose return to the menu ends the match for everyone, and stays
 -- in the lobby. If the match is still up 20 s later (host gone / stuck on its summary), the game's own leave runs
 -- (G.leaveTick). The host's leave (stop = false, 0x20e5954) is untouched: its lobby party stays up through it (Retroid).
 -- Leaving a match that is still being played (LEAVE GAME) is the game's own leave as before. G.lkOff=true turns it off.
 function G.lobbyGuestWaits()
  if G.lkOff then return false end
  local cfg=type(G.cfg)=='table' and G.cfg or {}
  if tonumber(cfg.lobby_act)~=1 or tonumber(cfg.lobby_host)==1 then return false end
  local over=false pcall(function() over=DataSources.inGame.MP.match.matchOver:GetValue(0)==true end)
  if not over then return false end
  return G.lobbyRole()=='guest'
 end
 function G.lobbyKeepLeave(stop,why)
  if not stop or not G.lobbyGuestWaits() then return false end
  if not G.lkWait then
   G.lkWait=G.scN or 0
   G.log[#G.log+1]='log:lobby: match over: waiting for the host instead of leaving (stays in the lobby; '..tostring(why)..')'
  end
  return true
 end
 function G.leaveTick()
  local E=rawget(_G,'Engine') if type(E)~='table' then return end
  if not G.lvWrapped then
   G.lvWrapped=true
   local key,orig for k,v in pairs(E) do if tostring(k):find('f0a98e9884853762',1,true) then key,orig=k,v end end
   if not key or type(orig)~='function' then return end
   G.lvOrig=orig
   rawset(E,key,function(stop,why,...)
    if not G.lkDone then local ok,kept=pcall(G.lobbyKeepLeave,stop,why) if ok and kept then return end end   -- [lobbykeep]
    if not stop and not G.lvDone then G.lvAt=G.scN or 0;G.lvWhy=tostring(why) end
    return orig(stop,why,...)
   end)
  end
  if G.lkWait and not G.lkDone and (G.scN or 0)-G.lkWait>=100 then   -- [lobbykeep] the host has not ended the match in 20 s
   local ig=false pcall(function() ig=CONDITIONS.InGame() and true or false end)
   G.lkWait=nil
   if ig then
    G.lkDone=true
    G.log[#G.log+1]='log:lobby: the host did not end the match within 20 s: the game\'s own leave (out of the lobby)'
    local ok,err=pcall(G.lvOrig,true,'StopServerAndLeave')
    if not ok then G.log[#G.log+1]='log:lobby: the game\'s own leave failed: '..tostring(err) end
   end
  end
  if G.lvAt and not G.lvDone and (G.scN or 0)-G.lvAt>=20 then
   local ig=false pcall(function() ig=CONDITIONS.InGame() and true or false end)
   G.lvAt=nil
   if ig then
    G.lvDone=true
    G.log[#G.log+1]='log:leave: still in the match 4 s after LEAVE GAME ('..tostring(G.lvWhy)..'): stop-server leave sent'
    local ok,err=pcall(G.lvOrig,true,'StopServerAndLeave')
    if not ok then G.log[#G.log+1]='log:leave: stop-server leave failed: '..tostring(err) end
   end
  end
 end
 -- [ping] (2026-12-13, user: "add ping time to the online lobby selection and inside the match") in a match with other
 -- players over the internet (wzmnet.c carrier, cfg.net_rtt / net_host_rtt, measured every 2 s): "PING 42 MS" top right.
 -- A guest sees its host's ping; the host (or a guest that joined without the list) the ping of every other player.
 -- Nothing on the home-network path without INTERNET (no carrier there) or with players on builds without [ping].
 G.pingColor=G.pingColor or function(ms) return ms<80 and 0x78e678 or ms<150 and 0xffd25a or 0xff6e6e end
 function G.pingText(cfg)
  if type(cfg)~='table' or tonumber(cfg.net_p2p)~=1 then return nil end
  local h=tonumber(cfg.net_host_rtt) or -1
  if h>=0 then return {h} end
  local l={} for ms in tostring(cfg.net_rtt or ''):gmatch('=(%d+)') do l[#l+1]=tonumber(ms) end
  if #l==0 then return nil end
  table.sort(l) while #l>4 do table.remove(l) end
  return l
 end
 function G.pingClose() local o=G.pingBox G.pingBox=nil if o and o.root then pcall(function() o.root:RemoveFromParent() end) end end
 function G.pingTick(cfg)
  local root=LUI.primaryRoot
  local ig=false pcall(function() ig=CONDITIONS.InGame() and true or false end)
  local l=ig and root and G.pingText(cfg) or nil
  if not l or (type(cfg)=='table' and tonumber(cfg.ping_show)==0) then if G.pingBox then G.pingClose() end return end
  local o=G.pingBox
  if not o or o.parent~=root then
   G.pingClose()
   local W,H=300,40
   local r=LUI.UIElement.new() r.id='WZMPingBox'
   r:SetAnchorsAndPosition(1,0,0,1,-(W+18)*_1080p,-18*_1080p,(18+(G.android and 0 or 0))*_1080p,(18+H)*_1080p)
   local bg=LUI.UIImage.new() bg:SetAnchorsAndPosition(0,0,0,0,0,0,0,0) bg:SetRGBFromInt(0) bg:SetAlpha(0.45) r:addElement(bg)
   local e=LUI.UIText.new() e:SetAnchorsAndPosition(0,0,0,1,8*_1080p,-10*_1080p,8*_1080p,(8+24)*_1080p)
   e:SetFont(FONTS.GetFont(FONTS.PrimaryBold.File)) e:SetFontSize(24*_1080p) e:SetAlignment(LUI.Alignment.Right)
   r:addElement(e)
   root:addElement(r)
   o={root=r,text=e,parent=root,tv='',tc=-1} G.pingBox=o
  end
  local last,c=nil,root:getFirstChild() while c do last=c c=c:getNextSibling() end
  if last~=o.root then pcall(function() o.root:RemoveFromParent() root:addElement(o.root) end) end
  local parts={} for _,ms in ipairs(l) do parts[#parts+1]=tostring(math.floor(ms)) end
  local s='PING '..table.concat(parts,' / ')..' MS'
  if s~=o.tv then o.tv=s o.text:setText(s) end
  local col=G.pingColor(l[#l]) if col~=o.tc then o.tc=col pcall(o.text.SetRGBFromInt,o.text,col) end
 end
 -- [perfov] PERFORMANCE OVERLAY on Android (2026-12-11; the PC draws its own in runtime/shims_window.c): the lines and the
 -- frame-time graph from wzm_android.js ([perfov]: cfg.ov_on 1 FPS only / 2 full, ov_lines {{text,color},...},
 -- ov_graph = the newest frame times in ms, ov_target = the frame time aimed at). A box in a corner of LUI.primaryRoot,
 -- kept its last (topmost) child, so it shows over the menus and the match HUD. Rebuilt when its shape changes.
 do
  local GN=60   -- graph bars
  function G.ovClose() local o=G.ov;G.ov=nil if o and o.root then pcall(function() o.root:RemoveFromParent() end) end end
  function G.ovTick(cfg)
   if not G.android then return end
   local root=LUI.primaryRoot
   local mode=type(cfg)=='table' and tonumber(cfg.ov_on) or 0
   if (mode~=1 and mode~=2) or type(cfg.ov_lines)~='table' or not root then if G.ov then G.ovClose() end return end
   local lines=cfg.ov_lines
   local graph=(mode==2 and type(cfg.ov_graph)=='table') and cfg.ov_graph or nil
   local sc=math.max(0.6,math.min(1.6,(tonumber(cfg.overlay_size) or 100)/100))
   local pos=tonumber(cfg.overlay_pos) or 0
   local op=math.max(0,math.min(1,(tonumber(cfg.overlay_opacity) or 60)/100))
   local n=#lines
   local fh,gap,pad=22*sc,4*sc,10*sc
   local W=(mode==2 and 560 or 300)*sc
   local gh=graph and 70*sc or 0
   local H=pad*2+n*(fh+gap)+(graph and gh+pad or 0)
   local sig=table.concat({mode,n,pos,sc,op,graph and 1 or 0},'|')
   local o=G.ov
   if not o or o.sig~=sig or o.parent~=root then
    G.ovClose()
    o={sig=sig,parent=root,texts={},tv={},tc={},bars={}}
    local r=LUI.UIElement.new();r.id='WZMPerfOverlay'
    local m=18*sc
    local right=(pos==1 or pos==3);local bottom=(pos==2 or pos==3)
    local x1=right and -(m+W) or m;local y1=bottom and -(m+H) or m
    r:SetAnchorsAndPosition(right and 1 or 0,right and 0 or 1,bottom and 1 or 0,bottom and 0 or 1,x1*_1080p,(x1+W)*_1080p,y1*_1080p,(y1+H)*_1080p)
    local function box(x,y,w,h,col,a)
     local e=LUI.UIImage.new();e:SetAnchorsAndPosition(0,1,0,1,x*_1080p,(x+w)*_1080p,y*_1080p,(y+h)*_1080p)
     e:SetRGBFromInt(col);e:SetAlpha(a);r:addElement(e);return e
    end
    if op>0 then box(0,0,W,H,0,op) end
    for i=1,n do
     local e=LUI.UIText.new();local y=pad+(i-1)*(fh+gap)
     e:SetAnchorsAndPosition(0,1,0,1,pad*_1080p,(W-pad)*_1080p,y*_1080p,(y+fh)*_1080p)
     e:SetFont(FONTS.GetFont(FONTS.PrimaryBold.File));e:SetFontSize(fh*_1080p);e:SetAlignment(LUI.Alignment.Left)
     r:addElement(e);o.texts[i]=e
    end
    if graph then
     local gy=pad+n*(fh+gap)+pad/2;local gw=W-2*pad
     o.g={x=pad,y=gy,w=gw,h=gh}
     box(pad,gy,gw,gh,0,math.max(0.25,op*0.6))
     for _,ms in ipairs({16.7,33.3}) do box(pad,gy+gh-gh*ms/50,gw,math.max(1,1.5*sc),0x5a5a5a,0.9) end   -- 60 / 30 fps
     local bw=gw/GN
     for i=1,GN do o.bars[i]=box(pad+(i-1)*bw,gy+gh-1,math.max(1,bw-1.5*sc),1,0x78e678,0) end
    end
    root:addElement(r);o.root=r;G.ov=o
   end
   -- stay the last (topmost) child: menus, popups and the HUD are added later
   local last,c=nil,root:getFirstChild() while c do last=c;c=c:getNextSibling() end
   if last~=o.root then pcall(function() o.root:RemoveFromParent();root:addElement(o.root) end) end
   for i=1,n do
    local l=lines[i];local t=o.texts[i]
    if t and type(l)=='table' then
     local s=tostring(l[1] or '');if o.tv[i]~=s then o.tv[i]=s;t:setText(s) end
     local col=tonumber(l[2]) or 0xebebeb;if o.tc[i]~=col then o.tc[i]=col;pcall(t.SetRGBFromInt,t,col) end
    end
   end
   if graph and o.g then
    local g=o.g;local bw=g.w/GN;local k=#graph;local tgt=tonumber(cfg.ov_target) or 16.7
    for i=1,GN do
     local e=o.bars[i];local v=tonumber(graph[k-GN+i])
     if v then
      local ms=math.min(50,v);local h=math.max(1,g.h*ms/50);local x=g.x+(i-1)*bw
      e:SetAnchorsAndPosition(0,1,0,1,x*_1080p,(x+math.max(1,bw-1.5))*_1080p,(g.y+g.h-h)*_1080p,(g.y+g.h)*_1080p)
      e:SetRGBFromInt(v<=tgt*1.15 and 0x78e678 or v<=tgt*2 and 0xffd25a or 0xff6e6e);e:SetAlpha(1)
     else e:SetAlpha(0) end
    end
   end
  end
 end
 function G.tick(cfg,toggle,probe)
  local lui=rawget(_G,'LUI')
  if not lui or not lui.primaryRoot or not lui.FlowManager or not rawget(_G,'FONTS') or not rawget(_G,'_1080p') then return '' end
  if G.frameInstall then pcall(G.frameInstall) end
  if G.tsInstall then pcall(G.tsInstall) end
  if G.subGuard then pcall(G.subGuard) end
  G.step='top'
  local top=topMenu()
  local name=top and top.name
  G.topName=name
  if G.favFix then pcall(G.favFix,name) end
  if G.mfTick then pcall(G.mfTick,name) end
  if name~=G.lastName then G.lastName=name;G.log[#G.log+1]='log:menu='..tostring(name)end
  -- the game's content install (CDNInstallMenu): stay out of it completely. Our menu code (content-pack polls via CDNI,
  -- UI work) faulted natively there on some phones (Z Flip 7) and left the download stuck; the launcher page shows
  -- the game's own install progress anyway
  if name=='CDNInstallMenu' then G.step='install'
   local out={} for _,l in ipairs(G.log) do out[#out+1]=l end for _,l in ipairs(G.pending) do out[#out+1]=l end
   G.log={};G.pending={} return table.concat(out,'\n') end
  if not G.overlay and #G.pending==0 and type(cfg)=='table' then G.cfg=cfg end
  -- Android: MAIN MENU STYLE switched to mobile -> take the PC hub down
  if G.android and type(G.cfg)=='table' then
   local eff=G.cfg.menu_style
   if eff=='mobile' and G.pcStyleEff=='pc' and G.pcRoot then local m=G.pcFor pcall(G.pcUnhub) if G.nfUnpinTag then pcall(G.nfUnpinTag,'pcload') end if G.pcUnhubFix then pcall(G.pcUnhubFix,m) end end
   G.pcStyleEff=eff
  end
  if type(cfg)=='table' and cfg.player_name then G.pname=cfg.player_name end
  -- key bindings changed or a capture started / ended (native side): show the new state on the open page
  if G.overlay and type(cfg)=='table' and cfg.kb_gen~=G.kbgen then
   G.kbgen=cfg.kb_gen
   for k,v in pairs(cfg) do if type(k)=='string' and k:sub(1,3)=='kb_' then G.cfg[k]=v end end
   if G.gfxHasKb and G.gfxHasKb() then G.close();G.open(G.parent) end
  elseif type(cfg)=='table' then G.kbgen=cfg.kb_gen end
  -- in a match, any menu on top (pause, loadout, map...) or this page frees the mouse; the bare HUD captures it
  do local ig=false; pcall(function() ig=CONDITIONS.InGame() and true or false end)
     local se=false if ig and name==nil and not G.android then pcall(function() se=G.seSummary()~=nil end) end   -- squad out: SPECTATE / MAIN MENU
     local open=(G.overlay~=nil or (ig and name~=nil) or se) and 1 or 0
     if open~=G.menuOpen then G.menuOpen=open;G.pending[#G.pending+1]='set:menu_open='..open end end
  -- after the profile is loaded: in the lobby, or in a match (which has its own Lua state)
  if not G.unlocked then
   local inGame=false
   pcall(function() inGame=CONDITIONS.InGame() and true or false end)
   if name=='MainMenuMobile' or inGame then pcall(G.unlock,cfg) end
  end
  G.step='watch'
  pcall(G.watch)
  G.step='menus'
  -- custom perk packages (our perk pickers): the mobile build resets any loadout on a custom package (index 5..9) to a
  -- default one (LOADOUT.MobileValidatePerkPackage, called from PERK.GetPerkPackageData); keep the loadout's package
  do local LO=rawget(_G,'LOADOUT')
     if type(LO)=='table' and LO.MobileValidatePerkPackage and LO.MobileValidatePerkPackage~=G.mvpKeep then
      G.mvpKeep=function() end
      pcall(rawset,LO,'MobileValidatePerkPackage',G.mvpKeep)
     end end
  if name=='MainMenuMobile' and not (type(cfg)=='table' and tonumber(cfg.hub_full)==1) then pcall(G.hideHub,top) end
  pcall(G.nfReport)
  -- the background picture drawn by the renderer behind the 3D operator ([ui] menu_bg_live, runtime/shims_vulkan.c):
  -- on every menu screen (main menu, loadouts, gunsmith, operators, barracks ...), never in a match
  do local inMatch=false pcall(function() inMatch=CONDITIONS.InGame() and true or false end)
     local live=type(G.cfg)=='table' and tonumber(G.cfg.menu_bg)==1 and tonumber(G.cfg.menu_bg_scene)~=0 and not inMatch and true or false
     if live~=G.mbgLive then G.mbgLive=live;G.cmd('menu_bg_live',live and 1 or 0) end end
  if name=='MainMenuMobile' and not (type(G.cfg)=='table' and G.cfg.menu_style=='mobile') then local ok,err=pcall(G.pcHub,top) if not ok and not G.pcErr then G.pcErr=true;G.log[#G.log+1]='log:pc main menu error '..tostring(err) end end
  if G.scTick then local ok,err=pcall(G.scTick) if not ok and G.scErr~=tostring(err) then G.scErr=tostring(err);G.log[#G.log+1]='log:start error '..tostring(err) end end   -- (2026-12-05) START MATCH phases
  if G.lobbyTick then local ok,err=pcall(G.lobbyTick,cfg,name) if not ok and G.lobbyErrLast~=tostring(err) then G.lobbyErrLast=tostring(err);G.log[#G.log+1]='log:lobby error '..tostring(err) end end   -- [lobby]
  if G.sideTick and type(G.cfg)=='table' and G.unlocked then local ok,err=pcall(G.sideTick) if not ok and G.sideErr~=tostring(err) then G.sideErr=tostring(err);G.log[#G.log+1]='log:side error '..tostring(err) end end   -- [side]
  do local ok,err=pcall(G.statTick,cfg,name) if not ok and G.stErrLast~=tostring(err) then G.stErrLast=tostring(err);G.log[#G.log+1]='log:combat record error '..tostring(err) end end
  if G.leaveTick then local ok,err=pcall(G.leaveTick) if not ok and G.lvErr~=tostring(err) then G.lvErr=tostring(err);G.log[#G.log+1]='log:leave error '..tostring(err) end end   -- (2026-12-10) LEAVE GAME fallback
  if G.aarSkipTick then local ok,err=pcall(G.aarSkipTick) if not ok and G.aarSkipErr~=tostring(err) then G.aarSkipErr=tostring(err);G.log[#G.log+1]='log:summary skip error '..tostring(err) end end   -- (2026-12-10) no match summary
  do local ok,err=pcall(G.loTick,top,name) if not ok and G.loErrLast~=tostring(err) then G.loErrLast=tostring(err);G.log[#G.log+1]='log:pc loadouts error '..tostring(err) end end
  do local ok,err=pcall(G.gsTick,top,name) if not ok and G.gsErrLast~=tostring(err) then G.gsErrLast=tostring(err);G.log[#G.log+1]='log:pc gunsmith error '..tostring(err) end end
  -- LAN PLAY: the button on the main menu, the found-games list, and the open page follows lobby changes
  if G.lanOverlay and G.lanTop~=name then G.lanClose();G.pending[#G.pending+1]='lan:poll=0' end
  if G.playOverlay and G.playTop~=name then G.playClose() end
  if type(cfg)=='table' and cfg.lan_gen and cfg.lan_gen~=G.lan.gen then
   G.lan.gen=cfg.lan_gen;G.lan.list=type(cfg.lan_list)=='table' and cfg.lan_list or {}
   if #G.lan.list>0 then G.lan.status=#G.lan.list..' GAME(S) FOUND.' end
   if G.lanOverlay then G.lanRefresh() end
  end
  if G.lanOverlay then local h,m=G.lanState() if h~=G.lan.isHost or m~=G.lan.members then G.lanRefresh() end end
  -- the offline profile's calling card (defaultLua.lua keeps it in lab.callingCard) <-> wzm_settings.ini [game] calling_card
  do local lab=rawget(_G,'ProjectWZMLocalCustomization')
   if type(lab)=='table' and type(cfg)=='table' then
    local v=tonumber(cfg.calling_card)
    if lab.callingCard==nil and v and v>=0 then lab.callingCard=v end
    local cur=tonumber(lab.callingCard)
    if cur and cur~=G.savedCard and cur~=v then G.pending[#G.pending+1]='set:calling_card='..cur end
    G.savedCard=cur
    -- the menus show the card from the controller model social.playerCard.backgroundIndex (filled online): set it
    if cur and cur>=0 then pcall(function()
     local ds=G.cardDS or LUI.DataSourceInControllerModel.new('social.playerCard.backgroundIndex') G.cardDS=ds
     if ds:GetValue(0)~=cur then ds:SetValue(0,cur) end
    end) end
    -- the emblem, the same way ([game] emblem, model social.playerCard.emblemIndex)
    local ev=tonumber(cfg.emblem)
    if lab.emblem==nil and ev and ev>=0 then lab.emblem=ev end
    local ecur=tonumber(lab.emblem)
    if ecur and ecur~=G.savedEmblem and ecur~=ev then G.pending[#G.pending+1]='set:emblem='..ecur end
    G.savedEmblem=ecur
    if ecur and ecur>=0 then pcall(function()
     local ds=G.emblemDS or LUI.DataSourceInControllerModel.new('social.playerCard.emblemIndex') G.emblemDS=ds
     if ds:GetValue(0)~=ecur then ds:SetValue(0,ecur) end
    end) end
   end end
  -- match rules (RULES page) for the Lab's match start
  do local lab=rawget(_G,'ProjectWZMLocalCustomization') if type(lab)=='table' then local ok,t=pcall(G.rulesTable) if ok then lab.rules=t end end end
  -- bot counts from the mode card (defaultLua.lua) <-> wzm_settings.ini [game] bots_mp / bots_verdansk / bots_rebirth
  do local lab=rawget(_G,'ProjectWZMLocalCustomization')
   if type(lab)=='table' and type(cfg)=='table' then
    for _,k in ipairs({{'botsMP','lab_bots_mp'},{'botsVerdansk','lab_bots_verdansk'},{'botsRebirth','lab_bots_rebirth'}}) do
     local v=tonumber(cfg[k[2]])
     if lab[k[1]]==nil and v and v>0 then lab[k[1]]=v end
     local cur=lab[k[1]]
     if type(cur)=='number' and cur~=G['saved_'..k[2]] and cur~=v then G.pending[#G.pending+1]='set:'..k[2]..'='..cur end
     G['saved_'..k[2]]=cur
    end
    -- per-team bots and difficulty (BOTS page): 0 is a real choice here, -1 / missing = not set
    for _,k in ipairs({{'botsAllies','lab_bots_allies'},{'botsOpponents','lab_bots_opponents'},{'botDifficultyAllies','lab_bot_diff_allies'},{'botDifficultyOpponents','lab_bot_diff_opponents'},{'brDifficulty','lab_br_difficulty'},{'brResurgence','lab_br_resurgence'}}) do
     local v=tonumber(cfg[k[2]])
     if lab[k[1]]==nil and v and v>=0 then lab[k[1]]=v end
     local cur=tonumber(lab[k[1]])
     if cur and cur~=G['saved_'..k[2]] and cur~=v then G.pending[#G.pending+1]='set:'..k[2]..'='..cur end
     G['saved_'..k[2]]=cur
    end
   end end
  do local want=type(cfg)=='table' and tonumber(cfg.kbm_look_sens) or 0
     if want~=(G.lookBoost or 0) then local ok,err=pcall(G.lookSens,want) G.lookBoost=want
        G.log[#G.log+1]='log:mouse aim look sensitivity '..(want>0 and ('raised to '..want) or 'restored')..(ok and '' or (' (error '..tostring(err)..')')) end end
  -- the menu the overlay was put on has gone (closed underneath it)
  if G.overlay and G.overlayTop~=name then G.close()end
  if toggle==1 then
   if G.overlay then G.close() else G.open(top and top.menu or LUI.primaryRoot)end
  end
  local isGfx=top and top.menu and name and tostring(name):lower():find('graphic',1,true)
  if isGfx then
   local skip=type(G.cfg)~='table' or tonumber(G.cfg.skip_game_graphics)~=0
   if skip and not G.overlay and G.autoFor~=top.menu then
    G.autoFor=top.menu;G.open(top.menu);G.auto=G.overlay~=nil
    G.log[#G.log+1]='log:game graphics page skipped: advanced graphics opened'
   elseif not skip then G.addButton(top.menu) end
  else G.autoFor=nil end
  if probe==1 then
   if not G.probed and name=='MainMenuMobile' then
    G.probed=true
    local ok,res=pcall(G.probe)
    G.dump=ok and res or {'probe error: '..tostring(res)}
   end
   if top and top.menu and name and not (G.treeDone or {})[name] and (tostring(name):lower():find('setting',1,true)) then
    G.treeDone=G.treeDone or {};G.treeDone[name]=true
    local t={'TREE '..name};pcall(G.tree,top.menu,0,t)
    G.dump=G.dump or {};for _,l in ipairs(t)do G.dump[#G.dump+1]=l end
   end
  end
  -- the main menu starts on the map chosen last ([game] last_map): it also decides the next start's device tier
  do local lab=rawget(_G,'ProjectWZMLocalCustomization')
   if type(lab)=='table' and not G.mapRestored and type(cfg)=='table' and cfg.last_map~=nil then
    G.mapRestored=true
    local lm=cfg.last_map local ok=(lm=='mp_mgl_verdansk' or lm=='mp_mgl_escape4')
    for _,m in ipairs(rawget(_G,'ProjectWZMMPMaps') or {}) do if m.ref==lm then ok=true end end
    if ok and lm~=lab.selectedMap then lab.selectedMap=lm;G.log[#G.log+1]='log:main menu map: '..lm..' (chosen last time)' end
   end end
  -- the chosen map, for the device tier (rt.c 0x2a340a4: base detail, but the game's own tier for Verdansk)
  do local lab=rawget(_G,'ProjectWZMLocalCustomization') local m=type(lab)=='table' and lab.selectedMap
   if type(m)=='string' and m~=G.curMap then G.curMap=m;G.pending[#G.pending+1]='set:cur_map='..m end end
  -- the device tier is fixed per run (rt.c 0x2a340a4: base = the phones' map detail, but Verdansk only loads with the
  -- game's own low tier): a note on the main menu when the chosen map needs a restart
  do local lab=rawget(_G,'ProjectWZMLocalCustomization') local m=type(lab)=='table' and lab.selectedMap
   local msg=nil
   if name=='MainMenuMobile' and type(cfg)=='table' and cfg.tier_base~=nil and type(m)=='string' then
    if m=='mp_mgl_verdansk' and tonumber(cfg.tier_base)==1 then msg='RESTART THE GAME TO PLAY VERDANSK (IT USES THE LOW MAP DETAIL)'
    elseif m~='mp_mgl_verdansk' and (tonumber(cfg.tier) or -1)<1 and tonumber(cfg.device_spec)~=0 then msg='RESTART THE GAME FOR THE FULL MAP DETAIL' end
   end
   local host=top and top.menu
   if msg~=G.tierMsg or (G.tierEl and G.tierHost~=host) then
    if G.tierEl then local e=G.tierEl;G.tierEl=nil;pcall(function() e:RemoveFromParent() end) end
    G.tierMsg=msg;G.tierHost=host
    if msg and host then pcall(function() G.tierEl=colored(text(host,msg,-760,-532,1520,30,22,false),15000660) end)
     G.log[#G.log+1]='log:map detail note: '..msg end
   end end
  -- [survival] SURVIVAL mode (wzmSurvival.lua: waves, cash, HUD line) and its shop (wzmShop.lua), in a match
  do local SV=rawget(_G,'WZMSurvival')
   if type(SV)=='table' and SV.tick then
    local ok,r=pcall(SV.tick,cfg,top,name)
    if ok and type(r)=='table' then for _,l in ipairs(r) do G.pending[#G.pending+1]=l end
    elseif not ok and G.svErr~=tostring(r) then G.svErr=tostring(r);G.log[#G.log+1]='log:survival error '..tostring(r) end
    local SH=rawget(_G,'WZMShop')
    if ok and type(SH)=='table' and SH.tick and SV.active and SV.active() then
     local ok2,e2=pcall(SH.tick,LUI.primaryRoot)
     if not ok2 and G.shErr~=tostring(e2) then G.shErr=tostring(e2);G.log[#G.log+1]='log:survival shop error '..tostring(e2) end
    end
   end end
  G.step='ln'
  do local ok,err=pcall(G.lnTick,top,name,cfg) if not ok and G.lnErr~=tostring(err) then G.lnErr=tostring(err);G.log[#G.log+1]='log:launcher error '..tostring(err) end end
  G.step='nav'
  pcall(G.navTick,cfg)
  G.step='languard'
  pcall(G.lanGuards)
  G.step='hud'
  pcall(G.hudTick,G.cfg)
  G.step='overlay'
  if G.ovTick then local ok,err=pcall(G.ovTick,cfg) if not ok and G.ovErr~=tostring(err) then G.ovErr=tostring(err);G.log[#G.log+1]='log:overlay error '..tostring(err) end end
  if G.pingTick then local ok,err=pcall(G.pingTick,cfg) if not ok and G.pingErr~=tostring(err) then G.pingErr=tostring(err);G.log[#G.log+1]='log:ping box error '..tostring(err) end end
  local out={}
  for _,l in ipairs(G.log)do out[#out+1]=l end
  for _,l in ipairs(G.pending)do out[#out+1]=l end
  if G.dump then
   local n=0
   while #G.dump>0 and n<20000 do local l=table.remove(G.dump,1);n=n+#l+6;out[#out+1]='dump:'..l end
   if #G.dump==0 then G.dump=nil end
  end
  G.log={};G.pending={}
  return table.concat(out,'\n')
 end
end
return G.tick(WZM_CFG,WZM_TOGGLE,WZM_PROBE)
