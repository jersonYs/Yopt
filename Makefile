CC ?= cc
CFLAGS ?= -O3 -Wall

# make HIGHS=1 builds with the HiGHS solver (needs its development package)
ifeq ($(HIGHS),1)
HIGHS_CFLAGS = -DUSE_HIGHS $(shell pkg-config --cflags highs)
HIGHS_LIBS = $(shell pkg-config --libs highs)
endif

yoptc: src/yoptc.c src/data.c src/data.h sqlite3.o
	$(CC) $(CFLAGS) $(HIGHS_CFLAGS) -std=c99 -D_DEFAULT_SOURCE src/yoptc.c src/data.c sqlite3.o -o $@ $(HIGHS_LIBS) -lz -lm -lpthread -ldl

sqlite3.o: third_party/sqlite3.c
	$(CC) -O2 -c $< -o $@

test: yoptc
	sh tests/run.sh

clean:
	rm -f yoptc sqlite3.o
