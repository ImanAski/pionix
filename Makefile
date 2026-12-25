# Host tests require only a native C11 compiler and make.
CC ?= cc
CFLAGS ?= -O2 -g
TEST_FLAGS = -std=c11 -Wall -Wextra -Wshadow -Wpedantic -Werror -Iinclude -Itests/mock
TEST_SRC = src/assembler.c src/kernels.c src/compute.c tests/mock/mock.c tests/test.c
HEADERS = $(wildcard include/*.h tests/mock/*.h tests/mock/hardware/*.h tests/mock/pico/*.h)
.PHONY: test clean
test: build-host/tests build-host/shell-test build-host/main.o
	./build-host/tests
	python3 tests/test_shell.py ./build-host/shell-test
build-host/tests: $(TEST_SRC) $(HEADERS)
	mkdir -p build-host
	$(CC) $(CFLAGS) $(TEST_FLAGS) $(TEST_SRC) -o $@
build-host/shell-test: src/assembler.c src/kernels.c src/compute.c src/shell.c tests/mock/mock.c tests/shell_driver.c $(HEADERS)
	mkdir -p build-host
	$(CC) $(CFLAGS) $(TEST_FLAGS) $(filter %.c,$^) -o $@
build-host/main.o: src/main.c $(HEADERS)
	mkdir -p build-host
	$(CC) $(CFLAGS) $(TEST_FLAGS) -c $< -o $@
clean:
	rm -rf build-host
