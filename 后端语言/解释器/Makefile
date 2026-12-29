# Build the C implementation of the Kartuli interpreter.
# Requirements: a C11 compiler, libc and libm.  No Cargo, no third-party
# libraries, no generated files and no wrapper scripts.
CC ?= cc
CFLAGS ?= -std=gnu11 -O2 -Wall -Wextra -Wpedantic -Werror
LDLIBS ?= -lm

SRCS := src/main.c src/util.c src/utf8.c src/lexer.c src/parser.c \
        src/value.c src/runtime.c src/builtins.c src/case_tables.c
HDRS := src/kartuli.h

.PHONY: all clean
all: kartuli

kartuli: $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(SRCS) $(LDLIBS)

clean:
	rm -f kartuli
