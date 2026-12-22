ifneq ($(KERNELRELEASE),)
obj-m := cointoss.o
cointoss-y := cointoss_core.o embedded_worker.o
AFLAGS_embedded_worker.o := -DWORKER_IMAGE_PATH='"$(src)/cointoss-worker"'
$(obj)/embedded_worker.o: $(src)/cointoss-worker
else
KDIR ?= /lib/modules/$(shell uname -r)/build
CFLAGS ?= -O2 -Wall -Wextra

.PHONY: all module clean
all: module

module: cointoss-worker
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)" modules

cointoss-worker: worker.c physics.c video.c simulation.h coin_model.h worker_protocol.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -static -s -o $@ worker.c physics.c video.c $(LDFLAGS) -lm

clean:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)" clean
	rm -f cointoss-worker
endif
