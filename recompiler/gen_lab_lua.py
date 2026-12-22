"""Regenerate the embedded Lua headers (bytes + terminating NUL):
   recomp_lab/defaultLua.lua  -> runtime/lab_default_lua.h  (lab_default_lua, the Lab mod's offline driver)
   recomp_lab/wzmGraphics.lua -> runtime/wzm_gfx_lua.h      (wzm_gfx_lua, the ADVANCED GRAPHICS menu)
   recomp_lab/wzmSurvival.lua + wzmShop.lua -> runtime/wzm_surv_lua.h (wzm_surv_lua, wzm_shop_lua; Survival mode, [survival];
   a missing file gives an empty string, which lab_offline.c skips)"""
import os
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
def array(src_name, var, optional=False):
    path = os.path.join(root, 'recomp_lab', src_name)
    src = open(path, 'rb').read() if (not optional or os.path.exists(path)) else b''
    data = src + b'\0'
    lines = ['  ' + ','.join(str(x) for x in data[i:i + 30]) + ',' for i in range(0, len(data), 30)]
    lines[-1] = lines[-1].rstrip(',')
    return ('static const unsigned char %s[] = {\n' % var + '\n'.join(lines) + '\n};\n'
            'static const unsigned int %s_len = %d;\n' % (var, len(src))), len(src)
def gen(src_name, hdr_name, var, extra=None):
    body, n = array(src_name, var, optional=extra is not None)
    for name, v in (extra or []):
        b2, n2 = array(name, v, optional=True); body += b2; n += n2
    src = b'x' * n
    out = ('/* Auto-generated from recomp_lab/%s by tools/gen_lab_lua.py. Do not edit by hand. */\n' % src_name) + body
    path = os.path.join(root, 'runtime', hdr_name)
    old = open(path).read() if os.path.exists(path) else None
    if old != out: open(path, 'w', newline='\n').write(out)   # unchanged: keep the time stamp (no rebuild)
    print('%s: %d bytes%s' % (hdr_name, len(src), '' if old != out else ' (unchanged)'))
gen('defaultLua.lua', 'lab_default_lua.h', 'lab_default_lua')
gen('wzmGraphics.lua', 'wzm_gfx_lua.h', 'wzm_gfx_lua')
gen('wzmSurvival.lua', 'wzm_surv_lua.h', 'wzm_surv_lua', extra=[('wzmShop.lua', 'wzm_shop_lua')])   # [survival]
