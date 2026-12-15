TESSER ?= tesser
CC ?= cc
UPSTREAM_UV_INC ?= /tmp/upstream-libuv/include
BUILD_DIR := build

.PHONY: all check verify test lib test-c asan leaks clean

all: check verify test lib test-c asan

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

check:
	$(TESSER) check .

verify:
	$(TESSER) verify --human .

test:
	$(TESSER) test .

lib: | $(BUILD_DIR)
	$(TESSER) build --lib=static -o $(BUILD_DIR)/libuv.a .
	$(TESSER) build --lib=shared -o $(BUILD_DIR)/libuv.dylib .

test-c: lib
	$(CC) -O2 -Wall -Wextra -I$(UPSTREAM_UV_INC) tests/test_uv_phase1.c $(BUILD_DIR)/libuv.a -lpthread -o $(BUILD_DIR)/test_uv_phase1
	./$(BUILD_DIR)/test_uv_phase1
	$(CC) -O2 -Wall -Wextra -I$(UPSTREAM_UV_INC) tests/test_uv_phase1.c $(BUILD_DIR)/libuv.dylib -Wl,-rpath,@executable_path -lpthread -o $(BUILD_DIR)/test_uv_phase1_dyn
	./$(BUILD_DIR)/test_uv_phase1_dyn
	$(CC) -O2 -Wall -Wextra -I$(UPSTREAM_UV_INC) tests/test_uv_phase2.c $(BUILD_DIR)/libuv.a -lpthread -o $(BUILD_DIR)/test_uv_phase2
	./$(BUILD_DIR)/test_uv_phase2
	$(CC) -O2 -Wall -Wextra -I$(UPSTREAM_UV_INC) tests/test_uv_phase3.c $(BUILD_DIR)/libuv.a -lpthread -o $(BUILD_DIR)/test_uv_phase3
	./$(BUILD_DIR)/test_uv_phase3
	$(CC) -O2 -Wall -Wextra -I$(UPSTREAM_UV_INC) tests/test_uv_phase3.c $(BUILD_DIR)/libuv.dylib -Wl,-rpath,@executable_path -lpthread -o $(BUILD_DIR)/test_uv_phase3_dyn
	./$(BUILD_DIR)/test_uv_phase3_dyn

asan: lib
	$(CC) -O1 -g -fsanitize=address,undefined -Wall -Wextra -I$(UPSTREAM_UV_INC) tests/test_uv_phase1.c $(BUILD_DIR)/libuv.a -lpthread -o $(BUILD_DIR)/test_uv_phase1_asan
	./$(BUILD_DIR)/test_uv_phase1_asan
	$(CC) -O1 -g -fsanitize=address,undefined -Wall -Wextra -I$(UPSTREAM_UV_INC) tests/test_uv_phase2.c $(BUILD_DIR)/libuv.a -lpthread -o $(BUILD_DIR)/test_uv_phase2_asan
	./$(BUILD_DIR)/test_uv_phase2_asan
	$(CC) -O1 -g -fsanitize=address,undefined -Wall -Wextra -I$(UPSTREAM_UV_INC) tests/test_uv_phase3.c $(BUILD_DIR)/libuv.a -lpthread -o $(BUILD_DIR)/test_uv_phase3_asan
	./$(BUILD_DIR)/test_uv_phase3_asan

leaks: test-c
	leaks --atExit -- ./$(BUILD_DIR)/test_uv_phase1

clean:
	rm -rf $(BUILD_DIR)
