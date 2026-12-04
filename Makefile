# --- Directories ---
# Using relative paths is usually safer for Make across different environments
SRC_DIR        := src
OBJ_DIR        := obj
BIN_DIR        := bin
INC_DIR        := inc
CHAMPSIM_DIR   := ../ChampSim

# --- Build type ---
# BUILD selects the flag set / object dir / binary suffix: release (default), debug, asan
BUILD          ?= release

ifeq ($(BUILD),debug)
  BUILD_CXXFLAGS := -std=c++20 -Wall -Wextra -O0 -g -MMD -MP
  BUILD_LDFLAGS  :=
  SUFFIX         := _debug
else ifeq ($(BUILD),asan)
  BUILD_CXXFLAGS := -fsanitize=address -fno-omit-frame-pointer -fno-common -std=c++20 -Wall -Wextra -O2 -g -MMD -MP
  BUILD_LDFLAGS  := -fsanitize=address
  SUFFIX         := _asan
else
  BUILD_CXXFLAGS := -std=c++20 -Wall -Wextra -O2 -g -MMD -MP
  BUILD_LDFLAGS  :=
  SUFFIX         :=
endif

BUILD_OBJ_DIR  := $(OBJ_DIR)/$(BUILD)

# --- Files ---
# 1. Handle your local files with wildcards
LOCAL_SRCS     := $(filter-out $(SRC_DIR)/embed.cc,$(wildcard $(SRC_DIR)/*.cc))
LOCAL_OBJS_BASE  := $(LOCAL_SRCS:$(SRC_DIR)/%.cc=$(BUILD_OBJ_DIR)/base/%.o)
LOCAL_OBJS_MULTI := $(LOCAL_SRCS:$(SRC_DIR)/%.cc=$(BUILD_OBJ_DIR)/multi/%.o)

# 2. Handle tracereader explicitly
TRACEREADER_SRC := $(CHAMPSIM_DIR)/src/tracereader.cc
TRACEREADER_OBJ := $(BUILD_OBJ_DIR)/tracereader.o

# 3. Combine them
OBJS_BASE  := $(LOCAL_OBJS_BASE) $(TRACEREADER_OBJ)
OBJS_MULTI := $(LOCAL_OBJS_MULTI) $(TRACEREADER_OBJ)

# --- Compiler & Flags ---
CXX            := gcc
CXXFLAGS       := $(BUILD_CXXFLAGS)

INC_FLAGS      := -I$(CHAMPSIM_DIR) -I$(CHAMPSIM_DIR)/inc \
                  -I$(CHAMPSIM_DIR)/vcpkg_installed/x64-linux/include -I$(INC_DIR)
LDFLAGS        := $(BUILD_LDFLAGS) -L$(CHAMPSIM_DIR)/vcpkg_installed/x64-linux/lib \
                  -L$(CHAMPSIM_DIR)/vcpkg_installed/x64-linux/lib/manual-link

LDLIBS         := -llzma -lfmt -lbz2 -lz -lCLI11 -lstdc++ -lm -pthread

# --- Binary names (suffixed per build type so debug/asan don't clobber release) ---
CACHESIM_BIN       := $(BIN_DIR)/cachesim$(SUFFIX)
CACHESIM_MULTI_BIN := $(BIN_DIR)/cachesim_multi$(SUFFIX)
# Library for embedders (the Sniper memory manager): the multi-level simulator without main().
CACHESIM_LIB       := $(BIN_DIR)/libcachesim_multi$(SUFFIX).a
LIB_OBJS           := $(filter-out $(BUILD_OBJ_DIR)/multi/main.o,$(OBJS_MULTI))
# Shared library for the Sniper memory manager: multi-level simulator + src/embed.cc, position independent,
# every symbol hidden except the cachesim_embed API (inc/cachesim_embed.h) - Sniper has its own Core / Cache.
CACHESIM_EMBED     := $(BIN_DIR)/libcachesim_embed$(SUFFIX).so
EMBED_SRCS         := $(filter-out $(SRC_DIR)/main.cc,$(LOCAL_SRCS)) $(SRC_DIR)/embed.cc
EMBED_OBJS         := $(EMBED_SRCS:$(SRC_DIR)/%.cc=$(BUILD_OBJ_DIR)/embed/%.o) $(BUILD_OBJ_DIR)/embed/tracereader.o
EMBED_FLAGS        := -fPIC -fvisibility=hidden -fvisibility-inlines-hidden -DMULTI_LEVEL

# --- Targets ---
# `all`: every build type, both binaries (six binaries total).
all: release debug asan

# `both`: cachesim + cachesim_multi for whatever BUILD is currently set.
# Internal helper so release/debug/asan each cover both binaries in one build type.
both: $(CACHESIM_BIN) $(CACHESIM_MULTI_BIN)

# release/debug/asan: both binaries, one build type each.
release:
	$(MAKE) BUILD=release both

debug:
	$(MAKE) BUILD=debug both

asan:
	$(MAKE) BUILD=asan both

# cachesim/cachesim_multi: release build, single binary each.
cachesim: $(CACHESIM_BIN)

cachesim_multi: $(CACHESIM_MULTI_BIN)

# embed: shared library for embedding (Sniper's cachesim memory manager), for the current BUILD.
embed: $(CACHESIM_EMBED)

$(CACHESIM_EMBED): $(EMBED_OBJS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -shared -Wl,--exclude-libs,ALL -Wl,-z,defs -Wl,-Bsymbolic $^ $(LDFLAGS) $(LDLIBS) -o $@

# lib: static library of the multi-level simulator (no main), for the current BUILD.
lib: $(CACHESIM_LIB)

$(CACHESIM_LIB): $(LIB_OBJS)
	@mkdir -p $(dir $@)
	rm -f $@
	ar rcs $@ $^

# popt_matrix: P-OPT Rereference Matrix builder (tools/README.md); standalone, not part of `all`.
popt_matrix: $(BIN_DIR)/popt_matrix
$(BIN_DIR)/popt_matrix: tools/popt_matrix.cc
	@mkdir -p $(dir $@)
	$(CXX) -O2 -std=c++17 -o $@ $< -lstdc++ -lm

$(CACHESIM_BIN): $(OBJS_BASE)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ $(LDFLAGS) $(LDLIBS) -o $@

$(CACHESIM_MULTI_BIN): $(OBJS_MULTI)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ $(LDFLAGS) $(LDLIBS) -o $@ -DMULTI_LEVEL

# --- Rules ---

# Explicit rule for tracereader (This fixes the "No rule to make target" error)
$(BUILD_OBJ_DIR)/tracereader.o: $(TRACEREADER_SRC)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(INC_FLAGS) -c $< -o $@

# Pattern rules for everything in your src/ folder
$(BUILD_OBJ_DIR)/base/%.o: $(SRC_DIR)/%.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(INC_FLAGS) -c $< -o $@

$(BUILD_OBJ_DIR)/embed/%.o: $(SRC_DIR)/%.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(INC_FLAGS) $(EMBED_FLAGS) -c $< -o $@

$(BUILD_OBJ_DIR)/embed/tracereader.o: $(TRACEREADER_SRC)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(INC_FLAGS) $(EMBED_FLAGS) -c $< -o $@

$(BUILD_OBJ_DIR)/multi/%.o: $(SRC_DIR)/%.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(INC_FLAGS) -DMULTI_LEVEL -c $< -o $@

-include $(OBJS_BASE:.o=.d)
-include $(OBJS_MULTI:.o=.d)
-include $(EMBED_OBJS:.o=.d)

clean:
	rm -rf $(OBJ_DIR) $(BIN_DIR)

.PHONY: all both release debug asan cachesim cachesim_multi lib embed popt_matrix clean
