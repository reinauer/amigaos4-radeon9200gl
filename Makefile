# SPDX-License-Identifier: MIT
# Build mesa.library (v1.2 ABI) for AmigaOS 4.1 FE on ATI Radeon 9200 (RV280)
#
# Cross-compiling (adtools / amiga-ppc GCC):
#   make CC=/opt/amiga-ppc-16.2/bin/ppc-amigaos-gcc
# Package AmigaOS 4 LHA archive:
#   make amigaos4-lha CC=ppc-amigaos-gcc
# Host unit tests (macOS / Linux):
#   make test

CC        ?= ppc-amigaos-gcc
HOST_CC   ?= cc
PYTHON    ?= python3
LHA       ?= lha
CROSS     := $(patsubst %gcc,%,$(CC))

CFLAGS    := -O2 -Wall -Wextra -Wno-unused-parameter -std=gnu11 \
             -ffreestanding -fno-builtin -fno-strict-aliasing \
             -fno-asynchronous-unwind-tables -mcpu=powerpc \
             -Iinclude -Isrc $(EXTRA)

LIBLD     := -nostartfiles -nostdlib
LIBS      := -lgcc

SRCS := \
	src/r9200_libc.c \
	src/r9200_lib.c \
	src/r9200_gl_state.c \
	src/r9200_gl_objects.c \
	src/r9200_shader.c \
	src/r9200_fixed.c \
	src/r9200_draw.c \
	src/r9200_w3d.c \
	src/r9200_r300.c \
	src/r9200_swrast.c \
	src/r9200_chip.c \
	src/r9200_abi_gen.c

OBJS := $(patsubst src/%.c,build/%.o,$(SRCS))

PACKAGE_DIR := build/pkg/Radeon9200GL
PACKAGE_LHA := build/radeon9200gl.lha

.PHONY: all clean test gen amigaos4-lha

all: build/mesa.library build/r9200_gltest

gen: src/r9200_abi_gen.c src/r9200_abi_gen.h

src/r9200_abi_gen.c src/r9200_abi_gen.h: tools/gen_mesa_abi.py include/interfaces/mesa.xml $(filter-out src/r9200_abi_gen.c,$(SRCS))
	$(PYTHON) tools/gen_mesa_abi.py

build/%.o: src/%.c src/r9200_internal.h src/r9200_libc.h src/r9200_abi_gen.h
	@mkdir -p build
	$(CC) $(CFLAGS) -c -o $@ $<

build/mesa.library: $(OBJS)
	@mkdir -p build
	$(CC) $(LIBLD) -o $@.debug $(OBJS) $(LIBS)
	$(CROSS)strip --strip-debug -o $@ $@.debug

build/r9200_gltest: tests/r9200_gltest.c
	@mkdir -p build
	$(CC) -O2 -Wall -std=gnu11 -Iinclude -o $@ $<

amigaos4-lha: build/mesa.library build/r9200_gltest
	@rm -rf "$(PACKAGE_DIR)" "$(PACKAGE_LHA)"
	@mkdir -p "$(PACKAGE_DIR)/Libs"
	@cp build/mesa.library "$(PACKAGE_DIR)/Libs/mesa.library"
	@cp build/r9200_gltest "$(PACKAGE_DIR)/r9200_gltest"
	@cp docs/Radeon9200GL_OS4.readme "$(PACKAGE_DIR)/README.txt"
	@cp README.md "$(PACKAGE_DIR)/README.md"
	@cp LICENSE "$(PACKAGE_DIR)/LICENSE"
	@(cd build/pkg && $(LHA) -aq "$(CURDIR)/$(PACKAGE_LHA)" Radeon9200GL)
	@echo "LHA archive ready: $(PACKAGE_LHA)"

HOST_CFLAGS := -O2 -Wall -Wextra -Wno-unused-parameter -std=gnu11 -Iinclude -Isrc

test: gen
	@mkdir -p build
	$(HOST_CC) $(HOST_CFLAGS) -o build/test_host $(SRCS) tests/test_host.c
	./build/test_host

bench: gen
	@mkdir -p build
	$(HOST_CC) $(HOST_CFLAGS) -o build/bench_swrast $(SRCS) tests/bench_swrast.c
	./build/bench_swrast

clean:
	rm -rf build src/r9200_abi_gen.c src/r9200_abi_gen.h
