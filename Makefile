CC ?= cc
CFLAGS ?= -O3 -Wall

yoptc: src/yoptc.c src/data.c src/data.h sqlite3.o
	$(CC) $(CFLAGS) -std=c99 -D_DEFAULT_SOURCE src/yoptc.c src/data.c sqlite3.o -o $@ -lz -lm -lpthread -ldl

sqlite3.o: third_party/sqlite3.c
	$(CC) -O2 -c $< -o $@

test: yoptc
	sh tests/run.sh

clean:
	rm -f yoptc sqlite3.o
