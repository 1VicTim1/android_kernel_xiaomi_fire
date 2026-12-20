#ifndef _I2C_MTK_H
#define _I2C_MTK_H
#include <linux/i2c.h>
static inline int hw_trig_i2c_enable(struct i2c_adapter *adap) { return 0; }
static inline int hw_trig_i2c_disable(struct i2c_adapter *adap) { return 0; }
static inline int hw_trig_i2c_transfer(struct i2c_adapter *adap, struct i2c_msg *msgs, int num) { return i2c_transfer(adap, msgs, num); }
#endif
static inline int mtk_i2c_transfer(struct i2c_adapter *adap, struct i2c_msg *msgs, int num, u32 ext_flag, u32 timing) { return i2c_transfer(adap, msgs, num); }
#define I2C_A_FILTER_MSG 0
