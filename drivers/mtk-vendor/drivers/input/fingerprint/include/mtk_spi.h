#ifndef _MTK_SPI_H_
#define _MTK_SPI_H_
#include <linux/spi/spi.h>
void mt_spi_enable_master_clk(struct spi_device *spidev);
void mt_spi_disable_master_clk(struct spi_device *spidev);
#endif
