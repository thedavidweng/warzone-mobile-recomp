/* menu_pad.h - A controller opens and drives the F10 menu: View + Menu opens or closes it, the d-pad or left stick moves,
 * A confirms, B goes back, LB / RB change the tab. Steam Decks have no F10 key. */
#ifndef MENU_PAD_H
#define MENU_PAD_H
#include <stdint.h>

enum { MP_UP = 0x0001, MP_DOWN = 0x0002, MP_LEFT = 0x0004, MP_RIGHT = 0x0008, MP_MENU = 0x0010, MP_VIEW = 0x0020,
       MP_LB = 0x0100, MP_RB = 0x0200, MP_A = 0x1000, MP_B = 0x2000 };   /* XInput bits */

typedef struct { uint16_t last; int swallow; double repeat; } MenuPad;

/* One look at the controller. *vk gets the key it stands for (0: none). Returns 1 while the game must not see the controller,
 * which includes the rest of a press that opened or closed the menu. */
static int menu_pad_step(MenuPad *s, uint16_t b, float lx, float ly, double now, int open, int *vk) {
    static const struct { uint16_t bit; int vk; } KEYS[] = {
        { MP_A, 0x0D }, { MP_B, 0x1B }, { MP_LB, 0x21 }, { MP_RB, 0x22 },   /* first: a repeating direction must not hide them */
        { MP_UP, 0x26 }, { MP_DOWN, 0x28 }, { MP_LEFT, 0x25 }, { MP_RIGHT, 0x27 } };
    const uint16_t both = MP_VIEW | MP_MENU, dirs = MP_UP | MP_DOWN | MP_LEFT | MP_RIGHT;
    *vk = 0;
    if (open) {
        float ax = lx < 0 ? -lx : lx, ay = ly < 0 ? -ly : ly;
        if (ay > 0.6f && ay >= ax) b |= ly < 0 ? MP_UP : MP_DOWN;
        else if (ax > 0.6f) b |= lx < 0 ? MP_LEFT : MP_RIGHT;
    }
    uint16_t fresh = b & ~s->last;
    if ((b & both) == both && (s->last & both) != both) { *vk = 0x79; s->swallow = 1; }   /* F10 */
    else if (open) {
        s->swallow = 1;
        if (fresh & dirs) s->repeat = now + 0.4;
        else if ((b & dirs) && now >= s->repeat) { fresh |= b & dirs; s->repeat = now + 0.11; }
        for (unsigned i = 0; i < sizeof KEYS / sizeof KEYS[0] && !*vk; i++) if (fresh & KEYS[i].bit) *vk = KEYS[i].vk;
    }
    s->last = b;
    if (s->swallow && !open && !b) s->swallow = 0;
    return s->swallow;
}
#endif
