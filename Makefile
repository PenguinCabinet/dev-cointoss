ifneq ($(KERNELRELEASE),)
obj-m := cointoss.o
cointoss-y := cointoss_core.o embedded_worker.o
AFLAGS_embedded_worker.o := -DWORKER_IMAGE_PATH='"$(src)/cointoss-worker"' \
	-DLAUNCHER_IMAGE_PATH='"$(src)/cointoss-launcher"'
$(obj)/embedded_worker.o: $(src)/cointoss-worker $(src)/cointoss-launcher
else
KDIR ?= /lib/modules/$(shell uname -r)/build
CFLAGS ?= -O2 -Wall -Wextra
CXXFLAGS ?= -O2 -Wall -Wextra
BULLET_CFLAGS ?= $(shell pkg-config --cflags bullet)
BULLET_LIBS ?= $(shell pkg-config --libs bullet)

worker_objects := worker_user.o video_user.o physics_user.o

.PHONY: all module clean
all: module

module: cointoss-worker cointoss-launcher
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)" modules

cointoss-worker: $(worker_objects)
	$(CXX) -s -o $@ $^ $(LDFLAGS) -Wl,--as-needed $(BULLET_LIBS) -lm

cointoss-launcher: launcher.c worker_protocol.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -static -s -o $@ $< $(LDFLAGS)

worker_user.o: worker.c simulation.h worker_protocol.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

video_user.o: video.c simulation.h coin_model.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

physics_user.o: physics.cpp simulation.h
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(BULLET_CFLAGS) -c -o $@ $<

clean:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)" clean
	rm -f cointoss-worker cointoss-launcher $(worker_objects)
endif
