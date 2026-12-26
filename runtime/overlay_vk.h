/* overlay_vk.h - Cross-platform Vulkan 2D overlay (Shift+F12 Performance HUD & F10 Interactive Menu). */
#ifndef OVERLAY_VK_H
#define OVERLAY_VK_H
#include <stdint.h>
#include <stddef.h>

typedef struct OvVkFns {
    void *(*get_export)(const char *name);
    int   (*mem_type)(uint32_t bits, uint32_t want);
} OvVkFns;

/* Visibility & toggle controls (thread-safe). */
int  rt_overlay_vk_visible(void);
int  rt_overlay_vk_perf_open(void);
int  rt_overlay_vk_menu_open(void);
void rt_overlay_vk_set_perf(int on);
void rt_overlay_vk_toggle_perf(void);
void rt_overlay_vk_toggle_menu(void);
void rt_overlay_vk_close_menu(void);

/* Input routing from SDL2 / window thread (coordinates in drawable pixels). Returns 1 if consumed. */
int  rt_overlay_vk_mouse_move(int x, int y);
int  rt_overlay_vk_mouse_button(int button, int down, int x, int y);
int  rt_overlay_vk_mouse_wheel(int dy);
int  rt_overlay_vk_key(int vk, int down, int ch);

/* Record Vulkan compositing commands onto swapchain image real_imgs[img_idx] (layout PRESENT_SRC_KHR -> PRESENT_SRC_KHR). */
int  rt_overlay_vk_record(const OvVkFns *fns, void *dev, uint64_t sc,
                          const uint64_t *real_imgs, uint32_t n_imgs, uint32_t img_idx,
                          uint32_t ww, uint32_t wh, uint32_t fmt, void *cmd);
void rt_overlay_vk_destroy(void);

#endif
