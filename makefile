# https://www.gnu.org/software/make/manual/make.html

# clang12 or gcc17 required for __builtin_bitreverse64
CC=clang
CFLAGS = -Wall -Wextra -Wconversion -march=native
LDFLAGS+=-lm -lpthread

# Use software emulation of pded where missing or slow
# read by bitpos.h
CFLAGS+=-DNOPDEP

CFLAGS += -Isrc/

OPT?=0
SAN?=0

ifeq ($(OPT),1)
CFLAGS += -O3 -DNDEBUG
LDFLAGS+=-flto
else
CFLAGS += -g3 -Og -fno-inline
ifeq ($(SAN),1)
CFLAGS += -fsanitize=address
endif
endif

OBJECTS=bitarray.o \
elias_codes.o \
varray.o \
cindex.o \
rank1.o \
bitarray_ut.o \
varray_ut.o \
cindex_ut.o \
rank1_ut.o \
select1.o \
select1_ut.o \
select1c.o \
select1c_ut.o \
select1d.o \
select1d_ut.o \
wtree.o \
wtree_ut.o \
util.o


SRCDIR=src/

all: raBWA bits

bits: test/bits.c $(OBJECTS)
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -o $@

%.o: $(SRCDIR)%.c
	$(CC) -c $(CFLAGS) $<

clean:
	rm -rf *.o bits

raCFLAGS=$(CFLAGS)
raCFLAGS+=-fopenmp
raLDFLAGS=$(LDFLAGS)
raLDFLAGS+=-lm

raBWA: src/raBWA.c
	$(CC) $(raCFLAGS) src/raBWA.c $(raLDFLAGS) -o raBWA
