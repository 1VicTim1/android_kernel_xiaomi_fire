# SPDX-License-Identifier: GPL-2.0
# Kleaf supplies KERNEL_SRC, M, O and the compiler arguments.
.PHONY: all modules modules_install clean
all: modules
modules modules_install clean:
	$(MAKE) -C $(KERNEL_SRC) M=$(M) $@
