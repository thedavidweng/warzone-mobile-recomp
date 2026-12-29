/* A controller opens the F10 menu, moves in it, and the game sees none of those presses. */
#include <assert.h>
#include "menu_pad.h"

int main(void) {
    MenuPad s = { 0 };
    int vk;
    /* a match: buttons go to the game, View alone too */
    assert(!menu_pad_step(&s, MP_A, 0, 1, 0.0, 0, &vk) && !vk);
    assert(!menu_pad_step(&s, MP_VIEW, 0, 0, 0.1, 0, &vk) && !vk);
    /* View + Menu opens, once per press, and stays hidden from the game until it is released */
    assert(menu_pad_step(&s, MP_VIEW | MP_MENU, 0, 0, 0.2, 0, &vk) && vk == 0x79);
    assert(menu_pad_step(&s, MP_VIEW | MP_MENU, 0, 0, 0.3, 1, &vk) && !vk);
    assert(menu_pad_step(&s, 0, 0, 0, 0.4, 1, &vk) && !vk);
    /* the d-pad and the stick move; held, they repeat after a pause */
    assert(menu_pad_step(&s, MP_DOWN, 0, 0, 1.0, 1, &vk) && vk == 0x28);
    assert(menu_pad_step(&s, MP_DOWN, 0, 0, 1.2, 1, &vk) && !vk);
    assert(menu_pad_step(&s, MP_DOWN, 0, 0, 1.5, 1, &vk) && vk == 0x28);
    assert(menu_pad_step(&s, 0, 0, 0, 1.6, 1, &vk) && !vk);
    assert(menu_pad_step(&s, 0, -1, 0, 2.0, 1, &vk) && vk == 0x25);
    assert(menu_pad_step(&s, MP_RB, 0, 0, 2.1, 1, &vk) && vk == 0x22);
    /* a button counts while a held direction repeats */
    assert(menu_pad_step(&s, MP_DOWN, 0, 0, 2.2, 1, &vk) && vk == 0x28);
    assert(menu_pad_step(&s, MP_DOWN | MP_A, 0, 0, 2.7, 1, &vk) && vk == 0x0D);
    assert(menu_pad_step(&s, 0, 0, 0, 2.8, 1, &vk) && !vk);
    /* B closes the menu; the game does not see that B */
    assert(menu_pad_step(&s, MP_B, 0, 0, 3.0, 1, &vk) && vk == 0x1B);
    assert(menu_pad_step(&s, MP_B, 0, 0, 3.1, 0, &vk) && !vk);
    assert(!menu_pad_step(&s, 0, 0, 0, 3.2, 0, &vk));
    assert(!menu_pad_step(&s, MP_B, 0, 0, 3.3, 0, &vk) && !vk);
    return 0;
}
