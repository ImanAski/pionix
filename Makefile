# Host tests require only a native C11 compiler and make.
CC ?= cc
CFLAGS ?= -O2 -g
TEST_FLAGS = -std=c11 -Wall -Wextra -Wshadow -Wpedantic -Werror -Iinclude -Itests/mock
TEST_SRC = src/assembler.c src/kernels.c src/compute.c tests/mock/mock.c tests/test.c
HEADERS = $(wildcard include/*.h tests/mock/*.h tests/mock/hardware/*.h tests/mock/pico/*.h tests/mock/hardware/structs/*.h)
.PHONY: test clean
test: build-host/tests build-host/shell-test build-host/lab-test build-host/main.o build-host/lab_hw.o
	./build-host/tests
	./build-host/lab-test
	python3 tests/test_shell.py ./build-host/shell-test
	python3 tests/test_lab_shell.py ./build-host/shell-test
	python3 tests/test_runner.py
build-host/tests: $(TEST_SRC) $(HEADERS)
	mkdir -p build-host
	$(CC) $(CFLAGS) $(TEST_FLAGS) $(TEST_SRC) -o $@
build-host/shell-test: src/assembler.c src/kernels.c src/compute.c src/shell.c src/lab.c tests/mock/lab_hw_mock.c tests/mock/mock.c tests/shell_driver.c $(HEADERS)
	mkdir -p build-host
	$(CC) $(CFLAGS) $(TEST_FLAGS) $(filter %.c,$^) -o $@
build-host/lab-test: src/assembler.c src/kernels.c src/compute.c src/lab.c tests/mock/mock.c tests/mock/lab_hw_mock.c tests/test_lab.c $(HEADERS)
	mkdir -p build-host
	$(CC) $(CFLAGS) $(TEST_FLAGS) $(filter %.c,$^) -o $@
build-host/main.o: src/main.c $(HEADERS)
	mkdir -p build-host
	$(CC) $(CFLAGS) $(TEST_FLAGS) -c $< -o $@
build-host/lab_hw.o: src/lab_hw.c $(HEADERS)
	mkdir -p build-host
	$(CC) $(CFLAGS) $(TEST_FLAGS) -c $< -o $@
clean:
	rm -rf build-host
