CC ?= gcc
AR ?= ar
CFLAGS ?= -std=c11 -Wall -Wextra -Wpedantic -g
CPPFLAGS ?=
LDFLAGS ?=
LDLIBS ?=
CLANG_FORMAT ?= clang-format
CLANG_TIDY ?= clang-tidy
WERROR ?= 0

ifeq ($(WERROR),1)
WERROR_FLAGS = -Werror
else
WERROR_FLAGS =
endif

FORMAT_SOURCES = hashmap.c hashmap.h hashmap_internal.h main.c \
	tests/test_hashmap.c tests/test_hashmap_api.c tests/test_fuzz_decode.c \
	tests/stress_hashmap.c \
	fuzz/fuzz_hashmap.c fuzz/fuzz_decode.h bench/bench_hashmap.c \
	tests/package/main.c tests/package/main.cpp

TARGET = openhash
LIB_TARGET = libopenhash.a
LIB_OBJS = hashmap.o
TEST_TARGETS = test_hashmap test_hashmap_api test_fuzz_decode
STRESS_TARGET = test_hashmap_stress
BENCH_TARGET = bench_hashmap
BENCH_CFLAGS ?= -std=c11 -Wall -Wextra -Wpedantic -O2 -g
BENCH_RUNS ?= 5
FUZZ_CC ?= clang
FUZZ_CFLAGS ?= -std=c11 -Wall -Wextra -Wpedantic -g -O1 \
	-fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer
FUZZ_TIME ?= 10
FUZZ_BUILD_CORPUS ?= .fuzz-corpus

all: $(LIB_TARGET) $(TARGET)

$(LIB_TARGET): $(LIB_OBJS)
	$(AR) rcs $@ $^

$(TARGET): main.o $(LIB_TARGET)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ main.o $(LIB_TARGET) $(LDLIBS)

hashmap.o: hashmap.c hashmap.h hashmap_internal.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WERROR_FLAGS) -c -o $@ $<

main.o: main.c hashmap.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WERROR_FLAGS) -c -o $@ $<

tests/hashmap_test.o: hashmap.c hashmap.h hashmap_internal.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WERROR_FLAGS) -DOPENHASH_TESTING -I. -c -o $@ $<

tests/test_hashmap.o: tests/test_hashmap.c hashmap.h hashmap_internal.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WERROR_FLAGS) -DOPENHASH_TESTING -I. -c -o $@ $<

tests/test_hashmap_api.o: tests/test_hashmap_api.c hashmap.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WERROR_FLAGS) -I. -c -o $@ $<

tests/test_fuzz_decode.o: tests/test_fuzz_decode.c fuzz/fuzz_decode.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WERROR_FLAGS) -I. -c -o $@ $<

tests/stress_hashmap.o: tests/stress_hashmap.c hashmap.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WERROR_FLAGS) -I. -c -o $@ $<

test_hashmap: tests/hashmap_test.o tests/test_hashmap.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

test_hashmap_api: $(LIB_TARGET) tests/test_hashmap_api.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_hashmap_api.o $(LIB_TARGET) $(LDLIBS)

test_fuzz_decode: tests/test_fuzz_decode.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

test_hashmap_stress: $(LIB_TARGET) tests/stress_hashmap.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/stress_hashmap.o $(LIB_TARGET) $(LDLIBS)

$(BENCH_TARGET): bench/bench_hashmap.c hashmap.c hashmap.h
	$(CC) $(CPPFLAGS) $(BENCH_CFLAGS) $(WERROR_FLAGS) -I. \
		bench/bench_hashmap.c hashmap.c -o $@

test: $(TEST_TARGETS)
	./test_hashmap
	./test_hashmap_api
	./test_fuzz_decode

stress: $(STRESS_TARGET)
	./$(STRESS_TARGET) $(STRESS_ARGS)

bench: $(BENCH_TARGET)
	./$(BENCH_TARGET) $(BENCH_RUNS)

fuzz:
	rm -rf $(FUZZ_BUILD_CORPUS)
	mkdir -p $(FUZZ_BUILD_CORPUS)
	cp fuzz/corpus/* $(FUZZ_BUILD_CORPUS)/
	$(FUZZ_CC) $(CPPFLAGS) $(FUZZ_CFLAGS) $(WERROR_FLAGS) \
		-DOPENHASH_TESTING -I. \
		fuzz/fuzz_hashmap.c hashmap.c -o fuzz_hashmap
	./fuzz_hashmap $(FUZZ_BUILD_CORPUS) -max_total_time=$(FUZZ_TIME)

memcheck: $(TEST_TARGETS)
	valgrind --leak-check=full --error-exitcode=1 ./test_hashmap
	valgrind --leak-check=full --error-exitcode=1 ./test_hashmap_api
	valgrind --leak-check=full --error-exitcode=1 ./test_fuzz_decode

sanitize:
	$(MAKE) clean
	$(MAKE) CFLAGS="-std=c11 -Wall -Wextra -Wpedantic -g -fsanitize=address,undefined" \
		LDFLAGS="-fsanitize=address,undefined" test
	$(MAKE) clean

format:
	$(CLANG_FORMAT) -i $(FORMAT_SOURCES)

format-check:
	$(CLANG_FORMAT) --dry-run --Werror $(FORMAT_SOURCES)

tidy:
	$(CLANG_TIDY) -quiet hashmap.c -- $(CPPFLAGS) $(CFLAGS) -I.
	$(CLANG_TIDY) -quiet main.c -- $(CPPFLAGS) $(CFLAGS) -I.
	$(CLANG_TIDY) -quiet tests/test_hashmap.c -- $(CPPFLAGS) $(CFLAGS) -DOPENHASH_TESTING -I.
	$(CLANG_TIDY) -quiet tests/test_hashmap_api.c -- $(CPPFLAGS) $(CFLAGS) -I.
	$(CLANG_TIDY) -quiet tests/test_fuzz_decode.c -- $(CPPFLAGS) $(CFLAGS) -I.
	$(CLANG_TIDY) -quiet tests/stress_hashmap.c -- $(CPPFLAGS) $(CFLAGS) -I.
	$(CLANG_TIDY) -quiet fuzz/fuzz_hashmap.c -- $(CPPFLAGS) $(CFLAGS) -DOPENHASH_TESTING -I.
	$(CLANG_TIDY) -quiet bench/bench_hashmap.c -- $(CPPFLAGS) $(CFLAGS) -I.
	$(CLANG_TIDY) -quiet tests/package/main.c -- $(CPPFLAGS) $(CFLAGS) -I.
	$(CLANG_TIDY) -quiet tests/package/main.cpp -- -std=c++17 -I.

werror:
	$(MAKE) clean
	$(MAKE) WERROR=1 test
	$(MAKE) WERROR=1 $(STRESS_TARGET) $(BENCH_TARGET)

clean:
	rm -f $(TARGET) $(LIB_TARGET) $(LIB_OBJS) main.o $(TEST_TARGETS) \
		$(STRESS_TARGET) $(BENCH_TARGET) fuzz_hashmap \
		tests/hashmap_test.o tests/test_hashmap.o tests/test_hashmap_api.o \
		tests/test_fuzz_decode.o tests/stress_hashmap.o
	rm -rf .fuzz-corpus

.PHONY: all test stress bench fuzz memcheck sanitize format format-check \
	tidy werror clean
