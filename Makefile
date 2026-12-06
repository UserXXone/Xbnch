# SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#
# xbnch build system. Same shape as tools/bpf/bpftool and libbpf-tools:
#   make                  build ./xbnch
#   make test             unit tests (no root needed)
#   make test-integration BPF integration tests (root needed)
#   make workloads        the test workload programs, in build/tests/
#   make check            checkpatch.pl on src/
#   make install          install into $(DESTDIR)$(PREFIX) (default /usr/local)
#   make uninstall        remove what install put there
#   make deb              build/xbnch_VERSION_ARCH.deb
#   make clean

CC      ?= cc
CLANG   ?= clang
BPFTOOL ?= bpftool
ARCH    := x86

PREFIX  ?= /usr/local
DESTDIR ?=

OUTPUT  := $(CURDIR)/build
LIBBPF_SRC := $(CURDIR)/libbpf/src
LIBBPF_OBJ := $(OUTPUT)/libbpf/libbpf.a
LIBBPF_INC := $(OUTPUT)/libbpf/include
VMLINUX_H  ?= $(OUTPUT)/vmlinux.h

CFLAGS  ?= -g -O2
CFLAGS  += -Wall -Wextra -std=gnu11 -I$(CURDIR)/src -I$(OUTPUT) -I$(LIBBPF_INC)
LDLIBS  := $(LIBBPF_OBJ) -lelf -lz

BPF_CFLAGS := -g -O2 -target bpf -D__TARGET_ARCH_$(ARCH) \
	      -I$(OUTPUT) -I$(LIBBPF_INC) -I$(CURDIR)/src

SRCS     := $(wildcard src/*.c) $(wildcard src/lib/*.c)
OBJS     := $(patsubst src/%.c,$(OUTPUT)/%.o,$(SRCS)) $(OUTPUT)/lib/syscall_names_table.o
LIB_OBJS := $(filter $(OUTPUT)/lib/%,$(OBJS))
BPF_SRCS := $(wildcard src/bpf/*.bpf.c)
SKELS    := $(patsubst src/bpf/%.bpf.c,$(OUTPUT)/%.skel.h,$(BPF_SRCS))

TEST_SRCS := $(wildcard tests/unit/test_*.c)
TEST_BINS := $(patsubst tests/unit/%.c,$(OUTPUT)/tests/%,$(TEST_SRCS))

.PHONY: all test test-integration workloads check bench bench-why clean install uninstall deb
.SECONDARY:
# A generator that fails (bpftool, the syscall table script) must not leave
# an empty target that the next make takes as up to date.
.DELETE_ON_ERROR:

all: xbnch

xbnch: $(OBJS) $(LIBBPF_OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJS) $(LDLIBS)

# libbpf, built static from the submodule.
$(LIBBPF_OBJ): $(wildcard $(LIBBPF_SRC)/*.[ch])
	@mkdir -p $(OUTPUT)/libbpf
	$(MAKE) -C $(LIBBPF_SRC) BUILD_STATIC_ONLY=1 OBJDIR=$(OUTPUT)/libbpf \
		DESTDIR=$(OUTPUT)/libbpf prefix=/usr INCLUDEDIR=/include \
		$(OUTPUT)/libbpf/libbpf.a install_headers
	@# install_headers places headers under $(OUTPUT)/libbpf/include/bpf
	@test -f $(LIBBPF_OBJ)

# BTF dump of the running kernel (override with VMLINUX_H=path).
$(OUTPUT)/vmlinux.h:
	@mkdir -p $(OUTPUT)
	$(BPFTOOL) btf dump file /sys/kernel/btf/vmlinux format c > $@

# BPF object -> skeleton.
$(OUTPUT)/%.bpf.o: src/bpf/%.bpf.c $(VMLINUX_H) $(LIBBPF_OBJ) $(wildcard src/bpf/*.h src/lib/*.h)
	@mkdir -p $(OUTPUT)
	$(CLANG) $(BPF_CFLAGS) -c $< -o $@

$(OUTPUT)/%.skel.h: $(OUTPUT)/%.bpf.o
	$(BPFTOOL) gen skeleton $< > $@

# Syscall name table, generated from the kernel UAPI header.
$(OUTPUT)/gen/syscall_names_table.c: scripts/gen-syscall-names.sh
	@mkdir -p $(dir $@)
	scripts/gen-syscall-names.sh > $@

$(OUTPUT)/lib/syscall_names_table.o: $(OUTPUT)/gen/syscall_names_table.c src/lib/syscall_names.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# User-space objects. Objects that include a skeleton depend on all skeletons.
$(OUTPUT)/%.o: src/%.c $(SKELS) $(wildcard src/*.h src/lib/*.h src/bpf/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# Unit tests: each tests/unit/test_*.c is a standalone program linked against
# the objects in src/lib/.
test: $(TEST_BINS)
	@set -e; for t in $(TEST_BINS); do echo "RUN $$t"; $$t; done; \
	echo "unit tests: OK ($(words $(TEST_BINS)) programs)"

$(OUTPUT)/tests/%: tests/unit/%.c $(LIB_OBJS) tests/unit/test.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -I$(CURDIR)/tests/unit -o $@ $< $(LIB_OBJS)

$(OUTPUT)/tests/sc_workload: tests/integration/sc_workload.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -pthread -o $@ $<

$(OUTPUT)/tests/why_workload: tests/integration/why_workload.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -pthread -o $@ $<

WORKLOADS := $(OUTPUT)/tests/sc_workload $(OUTPUT)/tests/why_workload

workloads: $(WORKLOADS)

test-integration: xbnch $(WORKLOADS)
	tests/integration/run.sh
	tests/integration/why.sh

# checkpatch.pl of a fixed kernel release is fetched into build/ on first
# use and checked against scripts/checkpatch.sha256 before it runs. To move
# to a newer release, change CHECKPATCH_REF and the checksums together.
# Ignored: PREFER_DEFINED_ATTRIBUTE_MACRO (kernel-internal macros do not exist
# in user space) and VOLATILE (libbpf requires "const volatile" globals).
CHECKPATCH_REF := v6.12
CHECKPATCH_DIR := $(OUTPUT)/checkpatch-$(CHECKPATCH_REF)
CHECKPATCH_URL := https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/plain/scripts
check:
	@mkdir -p $(CHECKPATCH_DIR)
	@for f in checkpatch.pl spelling.txt const_structs.checkpatch; do \
		test -s $(CHECKPATCH_DIR)/$$f || curl -fsSL --retry 6 --retry-delay 10 --retry-all-errors "$(CHECKPATCH_URL)/$$f?h=$(CHECKPATCH_REF)" -o $(CHECKPATCH_DIR)/$$f; \
	done
	@cd $(CHECKPATCH_DIR) && sha256sum --quiet -c $(CURDIR)/scripts/checkpatch.sha256 || \
		{ rm -f $(CHECKPATCH_DIR)/*; echo "checkpatch files do not match scripts/checkpatch.sha256" >&2; exit 1; }
	@chmod +x $(CHECKPATCH_DIR)/checkpatch.pl
	$(CHECKPATCH_DIR)/checkpatch.pl --no-tree --terse --show-types \
		--ignore SPDX_LICENSE_TAG,FILE_PATH_CHANGES,GIT_COMMIT_ID,EMAIL_SUBJECT,PREFER_DEFINED_ATTRIBUTE_MACRO,VOLATILE \
		-f $$(find src \( -name '*.c' -o -name '*.h' \) ! -name 'json_writer.*' | sort)

$(OUTPUT)/bench/%: bench/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -o $@ $<

bench: xbnch $(OUTPUT)/bench/timeit $(OUTPUT)/bench/getppid_loop
	@test -x bench/overhead.sh || { echo "no benchmark yet"; exit 0; }
	bench/overhead.sh

bench-why: xbnch $(OUTPUT)/bench/timeit $(OUTPUT)/tests/why_workload
	bench/why_overhead.sh

install: xbnch
	install -D -m 0755 xbnch $(DESTDIR)$(PREFIX)/sbin/xbnch
	install -D -m 0644 docs/xbnch.8 $(DESTDIR)$(PREFIX)/share/man/man8/xbnch.8

# Debian package into build/; the version comes from src/common.h.
XBNCH_VERSION := $(shell sed -n 's/^\#define XBNCH_VERSION "\(.*\)"/\1/p' src/common.h)

deb: xbnch
	scripts/mkdeb.sh $(XBNCH_VERSION)

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/sbin/xbnch $(DESTDIR)$(PREFIX)/share/man/man8/xbnch.8

clean:
	rm -rf $(OUTPUT) xbnch
