CXX := g++
CXXFLAGS := -std=c++17 -O3 -Wall -Wextra -Werror -Iinclude

BIN_DIR := bin
APP_SRCS := $(wildcard src/*.cpp)
LIB_SRCS := $(filter-out src/main.cpp,$(APP_SRCS))
TEST_SRC := tests/test_ds.cpp

ifeq ($(OS),Windows_NT)
    EXE := .exe
else
    EXE :=
endif

APP_BIN := $(BIN_DIR)/ilcde$(EXE)
TEST_BIN := $(BIN_DIR)/ilcde_tests$(EXE)

.PHONY: all test clean

all: $(APP_BIN) $(TEST_BIN)

$(BIN_DIR):
	mkdir -p $(BIN_DIR)

$(APP_BIN): $(APP_SRCS) | $(BIN_DIR)
	$(CXX) $(CXXFLAGS) $(APP_SRCS) -o $(APP_BIN)

$(TEST_BIN): $(LIB_SRCS) $(TEST_SRC) | $(BIN_DIR)
	$(CXX) $(CXXFLAGS) $(LIB_SRCS) $(TEST_SRC) -o $(TEST_BIN)

test: $(TEST_BIN)
	./$(TEST_BIN)

clean:
	rm -rf $(BIN_DIR)
