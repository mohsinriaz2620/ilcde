CXX := g++
CXXFLAGS := -std=c++17 -O3 -Wall -Wextra -Werror -Iinclude

BIN_DIR := bin
APP_SRCS := $(wildcard src/*.cpp)
LIB_SRCS := $(filter-out src/main.cpp,$(APP_SRCS))
DS_TEST_SRC := tests/test_ds.cpp
P2_TEST_SRC := tests/test_phase2.cpp
P3_TEST_SRC := tests/test_phase3.cpp
SYS_TEST_SRC := tests/test_system.cpp

ifeq ($(OS),Windows_NT)
    EXE := .exe
else
    EXE :=
endif

APP_BIN := $(BIN_DIR)/ilcde$(EXE)
DS_TEST_BIN := $(BIN_DIR)/ilcde_tests$(EXE)
P2_TEST_BIN := $(BIN_DIR)/test_phase2$(EXE)
P3_TEST_BIN := $(BIN_DIR)/test_phase3$(EXE)
SYS_TEST_BIN := $(BIN_DIR)/test_system$(EXE)

.PHONY: all test clean

all: $(APP_BIN) $(DS_TEST_BIN) $(P2_TEST_BIN) $(P3_TEST_BIN) $(SYS_TEST_BIN)

$(BIN_DIR):
	mkdir -p $(BIN_DIR)

$(APP_BIN): $(APP_SRCS) | $(BIN_DIR)
	$(CXX) $(CXXFLAGS) $(APP_SRCS) -o $(APP_BIN)

$(DS_TEST_BIN): $(LIB_SRCS) $(DS_TEST_SRC) | $(BIN_DIR)
	$(CXX) $(CXXFLAGS) $(LIB_SRCS) $(DS_TEST_SRC) -o $(DS_TEST_BIN)

$(P2_TEST_BIN): $(LIB_SRCS) $(P2_TEST_SRC) | $(BIN_DIR)
	$(CXX) $(CXXFLAGS) $(LIB_SRCS) $(P2_TEST_SRC) -o $(P2_TEST_BIN)

$(P3_TEST_BIN): $(LIB_SRCS) $(P3_TEST_SRC) | $(BIN_DIR)
	$(CXX) $(CXXFLAGS) $(LIB_SRCS) $(P3_TEST_SRC) -o $(P3_TEST_BIN)

$(SYS_TEST_BIN): $(LIB_SRCS) $(SYS_TEST_SRC) | $(BIN_DIR)
	$(CXX) $(CXXFLAGS) $(LIB_SRCS) $(SYS_TEST_SRC) -o $(SYS_TEST_BIN)

test: $(DS_TEST_BIN) $(P2_TEST_BIN) $(P3_TEST_BIN) $(SYS_TEST_BIN)
	./$(DS_TEST_BIN)
	./$(P2_TEST_BIN)
	./$(P3_TEST_BIN)
	./$(SYS_TEST_BIN)

clean:
	rm -rf $(BIN_DIR)
