ifneq ($(KERNELRELEASE),)
obj-m := cointoss.o
else
KDIR ?= /lib/modules/$(shell uname -r)/build
CFLAGS ?= -O2 -Wall -Wextra

.PHONY: all module clean
all: module cointoss-worker

module:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)" modules

cointoss-worker: worker.c physics.c video.c simulation.h coin_model.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ worker.c physics.c video.c $(LDFLAGS) -lm

clean:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)" clean
	rm -f cointoss-worker
endif
