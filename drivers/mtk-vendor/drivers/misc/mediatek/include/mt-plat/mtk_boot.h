#ifndef _MTK_BOOT_H
#define _MTK_BOOT_H
enum boot_mode_t { NORMAL_BOOT = 0, META_BOOT = 1, FACTORY_BOOT = 4 };
static inline enum boot_mode_t get_boot_mode(void) { return NORMAL_BOOT; }
#endif
