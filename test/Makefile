# make -j8 test      (libsimavr-dev, libelf-dev, python3-serial)
CHIPS = 2716 2732 2764 27C64 27C128 27C256 27C512 27C010 27C020 27C040 27C080 28C16 28C64 28C256
CPPFLAGS ?= -I/usr/include/simavr
LIBS     ?= -lsimavr -lelf -lm
test: $(CHIPS)
sim: sim.c
	$(CC) -O2 $(CPPFLAGS) -o $@ $< $(LIBS)
$(CHIPS): sim
	timeout 120 python3 run.py ./sim $@
.PHONY: test $(CHIPS)
