#ifndef _MTK_M4U_H
#define _MTK_M4U_H
#include <linux/types.h>
typedef int (*m4u_reclaim_mva_callback_t)(int alloc_port, unsigned int mva, unsigned int size, void *data);
typedef enum { M4U_CALLBACK_HANDLED, M4U_CALLBACK_NOT_HANDLED } m4u_callback_ret_t;
typedef m4u_callback_ret_t (*m4u_fault_callback_t)(int port, unsigned int mva, void *data);
static inline int m4u_register_fault_callback(int port, m4u_fault_callback_t fn, void *data) { return 0; }
static inline int m4u_unregister_fault_callback(int port) { return 0; }
#endif
