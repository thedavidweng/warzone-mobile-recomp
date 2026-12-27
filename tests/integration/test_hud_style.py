import shutil
import subprocess
import unittest
from pathlib import Path

LUA = Path(__file__).resolve().parents[2] / "targets" / "4.5.2" / "lua" / "wzmSurvival.lua"

# A fake HUD tree: static.fullscreen gets its jump button only after the initial scans are over.
SCRIPT = r"""
local function el(id, ...)
  local e, kids = { id = id, alpha = 1 }, { ... }
  local function link()
    for i, k in ipairs(kids) do k.getNextSibling = function() return kids[i + 1] end end
  end
  link()
  e.getFirstChild = function() return kids[1] end
  e.GetAlpha = function(self) return self.alpha end
  e.SetAlpha = function(self, a) self.alpha = a end
  e.add = function(k) kids[#kids + 1] = k link() end
  return e
end
local minimap, armor = el('BRMinimapWrapper'), el('ApplyArmorButtonWrapper')
local fs = el('fullscreen', minimap, armor)
LUI = { primaryRoot = el('root', el('static', fs)) }
dofile(arg[1])
local S = WZMSurvival452
for _ = 1, 20 do S.applyHudStyle('console') end
local jump, chute = el('PlaneJumpButtonWrapper'), el('BRParachuteWidgetWrapper')
chute.alpha = 0 -- created transparent, faded in by the game
fs.add(jump)
fs.add(chute)
S.applyHudStyle('console')
assert(jump.alpha == 0 and chute.alpha == 0, 'late touch buttons stay visible')
jump.alpha = 1
S.applyHudStyle('console')
assert(jump.alpha == 0, 'button shown again by the game stays visible')
assert(minimap.alpha == 1 and armor.alpha == 1, 'minimap or plate counter hidden')
S.applyHudStyle('mobile')
assert(jump.alpha == 1 and chute.alpha == 1, 'mobile style does not restore')
"""


@unittest.skipUnless(shutil.which("luajit"), "luajit not installed")
class TestHudStyle(unittest.TestCase):
    def test_console_hud_hides_late_touch_buttons(self):
        r = subprocess.run(["luajit", "-", str(LUA)], input=SCRIPT, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
