ifneq ($(KERNELRELEASE),)
obj-m := cointoss.o
else
KDIR ?= /lib/modules/$(shell uname -r)/build
CXXFLAGS ?= -O2 -Wall -Wextra

.PHONY: all module clean
all: module toss-physics

module:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)" modules

toss-physics: physics.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $$(pkg-config --cflags bullet) -o $@ $< $(LDFLAGS) $$(pkg-config --libs bullet)

clean:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)" clean
	rm -f toss-physics
endif
