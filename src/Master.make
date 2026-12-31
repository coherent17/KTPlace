# KTPlace Master.make - Hierarchical build system for C++23
# Root makefile that coordinates all subdirectories (named Master.make for
# consistency with the per-component Master.make files)

# ============================================================================
# Configuration
# ============================================================================

# Compiler settings
CXX := g++

# `make coverage COVERAGE=1` swaps this object tree for an instrumented one, so a
# coverage run cannot leave .gcno/.gcda files next to the normal build's objects
# and then report the ordinary binary as instrumented. -O0 because gcov maps
# lines back through the optimizer at higher levels, which makes the uncovered
# set harder to read and the numbers less trustworthy.
ifeq ($(COVERAGE),1)
  CXXFLAGS := -std=c++2b -Wall -Wextra -Wpedantic -Wshadow -O0 -g -pthread -ffp-contract=off --coverage
  COVERAGE_LDFLAGS := --coverage
else
  CXXFLAGS := -std=c++2b -Wall -Wextra -Wpedantic -Wshadow -O2 -g -pthread -ffp-contract=off
endif
# oneTBB, zlib and CImg are git submodules under third_party/. oneTBB and zlib are
# built here into static archives and CImg is header-only, so a clone needs only
# a C++23 compiler and make.
THIRD_PARTY := $(abspath $(CURDIR)/../third_party)
TBB_DIR := $(THIRD_PARTY)/oneTBB
ZLIB_DIR := $(THIRD_PARTY)/zlib
CIMG_DIR := $(THIRD_PARTY)/CImg
ifeq ($(and $(wildcard $(TBB_DIR)/include/oneapi/tbb.h),$(wildcard $(ZLIB_DIR)/zlib.h),$(wildcard $(CIMG_DIR)/CImg.h)),)
  $(error third_party/ is incomplete: run 'git submodule update --init --recursive')
endif

# All quoted includes are project-root-relative (e.g. "datamodel/kt_dm.h"). The
# subdirectory makefiles set their own -I.. and append THIRD_PARTY_INCLUDES.
THIRD_PARTY_INCLUDES := -isystem $(TBB_DIR)/include -isystem $(ZLIB_DIR) -isystem $(CIMG_DIR)
INCLUDES := -I. $(THIRD_PARTY_INCLUDES)

# `make STATIC=1` also links the C++ runtime and glibc statically.
ifeq ($(STATIC),1)
  STATIC_LDFLAGS := -static
endif

# Directories
SRC_DIR := .
# The coverage build gets its own tree: instrumented objects and counters must
# not sit next to the ordinary build's, or the ordinary binary ends up reporting
# as instrumented and a stale .gcda from an earlier run merges into the next.
ifeq ($(COVERAGE),1)
  BUILD_DIR := ../build-cov
else ifeq ($(STATIC),1)
  BUILD_DIR := ../build-static
else
  BUILD_DIR := ../build
endif
OBJ_DIR := $(BUILD_DIR)/obj
BIN_DIR := $(BUILD_DIR)/bin
LIB_DIR := $(BUILD_DIR)/lib

TBB_SRCS := address_waiter allocator arena arena_slot concurrent_bounded_queue dynamic_link \
            exception governor global_control itt_notify main market tcm_adaptor misc misc_ex \
            observer_proxy parallel_pipeline private_server profiling rml_tbb rtm_mutex \
            rtm_rw_mutex semaphore small_object_pool task task_dispatcher task_group_context \
            thread_dispatcher thread_request_serializer threading_control version \
            queuing_rw_mutex
TBB_OBJS := $(TBB_SRCS:%=$(OBJ_DIR)/third_party/oneTBB/%.o)
TBB_FLAGS := -std=c++17 -O2 -w -pthread -D__TBB_BUILD \
             -D__TBB_DYNAMIC_LOAD_ENABLED=0 -D__TBB_SOURCE_DIRECTLY_INCLUDED=1 \
             -I$(TBB_DIR)/include -I$(TBB_DIR)/src
ifeq ($(shell uname -m),x86_64)
  TBB_FLAGS += -mrtm -mwaitpkg
endif
ifeq ($(findstring clang,$(shell $(CXX) --version)),)
  TBB_FLAGS += -flifetime-dse=1
endif
ifeq ($(shell uname -s),Darwin)
  TBB_FLAGS += -D_XOPEN_SOURCE
endif

ZLIB_SRCS := adler32 compress crc32 deflate gzclose gzlib gzread gzwrite infback inffast inflate \
             inftrees trees uncompr zutil
ZLIB_OBJS := $(ZLIB_SRCS:%=$(OBJ_DIR)/third_party/zlib/%.o)
ZLIB_FLAGS := -O2 -w -D_LARGEFILE64_SOURCE=1 -DHAVE_UNISTD_H -DHAVE_STDARG_H

TBB_LIB := $(LIB_DIR)/libtbb.a
ZLIB_LIB := $(LIB_DIR)/libz.a
BUNDLED_LIBS := $(TBB_LIB) $(ZLIB_LIB)
LIBS := $(STATIC_LDFLAGS) $(BUNDLED_LIBS) -pthread

# Subdirectories
SUBDIRS := datamodel stage adaptor globalPlacer legalizer detailPlacer visualization util tcl geometry

# Source files in current directory
LOCAL_SRCS := kt_batch.cc kt_flowMgr.cc kt_stageCatalog.cc kt_plotRecorder.cc kt_runSummary.cc \
              kt_tclCmd.cc kt_place.cc kt_option.cc kt_shell.cc

GUI ?= 0
ifeq ($(GUI)$(STATIC),11)
  $(error GUI=1 cannot be combined with STATIC=1: Qt is not linked statically)
endif

# Qt only for GUI=1 and gui-test (see the GUI section below).
QT_MODULES := Qt6Widgets Qt6OpenGLWidgets
QT_CFLAGS = $(shell pkg-config --cflags $(QT_MODULES)) -fPIC -DQT_NO_KEYWORDS
QT_LIBS = $(shell pkg-config --libs $(QT_MODULES))

GUI_SRCS := gui/kt_layout.cc gui/kt_congestion.cc gui/kt_layoutView.cc gui/kt_glCanvas.cc gui/kt_logView.cc gui/kt_runner.cc \
            gui/kt_tclConsole.cc gui/kt_displayStyle.cc gui/kt_namePattern.cc gui/kt_selectionSet.cc \
            gui/kt_visibilityPanel.cc gui/kt_detailsPanel.cc gui/kt_locateDialog.cc gui/kt_layoutCommands.cc gui/kt_dialogPlacement.cc \
            gui/kt_mainWindow.cc
GUI_OBJS := $(GUI_SRCS:%.cc=$(OBJ_DIR)/%.o)
GUI_ENTRY_OBJ := $(OBJ_DIR)/gui/kt_gui.o
NO_GUI_OBJ := $(OBJ_DIR)/gui/kt_noGui.o
TEST_gui := gui/test/test_gui.cc

# ============================================================================
# Derived variables
# ============================================================================

# Object files for current directory
LOCAL_OBJS := $(LOCAL_SRCS:%.cc=$(OBJ_DIR)/%.o)

# Get object files from subdirectories via their Master.make files
# MAKEFLAGS is cleared for these. $(MAKE) inside $(shell ...) is not handed the
# jobserver, so every one of them announced "jobserver unavailable: using -j1"
# -- once per subdirectory, on every build. The target only echoes a list of
# paths, so dropping -j along with the warning costs nothing. The objects
# themselves are compiled by the $(OBJ_DIR)/%.o rule below, which does get the
# jobserver.
SUBDIR_OBJS := $(foreach dir,$(SUBDIRS),$(shell MAKEFLAGS= $(MAKE) -s -C $(dir) -f Master.make objlist OBJ_DIR=$(OBJ_DIR)/$(dir)))

# All object files
ALL_OBJS := $(LOCAL_OBJS) $(SUBDIR_OBJS)

# Dependency files
DEPS := $(ALL_OBJS:.o=.d)

# Final targets
TARGET := $(BIN_DIR)/ktplace
STATIC_LIB := $(LIB_DIR)/libktplace.a

# Engine objects without the entry point, so the library and the unit tests
# can link against them (kt_place.cc owns main()).
LIB_OBJS := $(filter-out $(OBJ_DIR)/kt_place.o,$(ALL_OBJS))

# The executable is the engine plus main() plus one front end for --gui. A
# stamp holding GUI relinks it when GUI changes and nothing else did.
GUI_STAMP := $(OBJ_DIR)/gui.stamp
$(shell mkdir -p $(OBJ_DIR) && (echo $(GUI) | cmp -s - $(GUI_STAMP) || echo $(GUI) > $(GUI_STAMP)))
ifeq ($(GUI),1)
  FRONT_OBJS = $(GUI_OBJS) $(GUI_ENTRY_OBJ)
  FRONT_LIBS = $(QT_LIBS)
else
  FRONT_OBJS = $(NO_GUI_OBJ)
endif

# ============================================================================
# Phony targets
# ============================================================================

.PHONY: all clean rebuild lib test test-build check dirs help print-subdirs

.DEFAULT_GOAL := all

# Default target
# Print the subdirectory list, one per line. The top-level Makefile asks for it
# when building compile_commands.json, so the database lists the same directories
# the build recurses into rather than a second copy of the list that can drift.
print-subdirs:
	@for d in $(SUBDIRS); do echo $$d; done

all: dirs $(TARGET) env

# Static library
lib: dirs $(STATIC_LIB)

# Create necessary directories
dirs:
	@mkdir -p $(OBJ_DIR) $(BIN_DIR) $(LIB_DIR)
	@mkdir -p $(foreach dir,$(SUBDIRS),$(OBJ_DIR)/$(dir))

# Main executable
$(TARGET): $(LIB_OBJS) $(OBJ_DIR)/kt_place.o $(FRONT_OBJS) $(BUNDLED_LIBS) $(GUI_STAMP) | dirs
	@echo "Linking $@..."
	@$(CXX) $(CXXFLAGS) -o $@ $(LIB_OBJS) $(OBJ_DIR)/kt_place.o $(FRONT_OBJS) $(LIBS) $(FRONT_LIBS) $(COVERAGE_LDFLAGS)
	@echo "Build complete: $@"

# Environment helper scripts.
#
# Copied to the repository root only after a successful link, so they never
# appear for a build that did not produce a binary. `cmp -s` keeps the copy
# from touching the timestamp when nothing changed, so sourcing stays cheap
# and make does not consider the target perpetually out of date.
TOP_DIR := $(abspath $(CURDIR)/..)
ENV_SCRIPTS := $(TOP_DIR)/ktplace.sh $(TOP_DIR)/ktplace.csh
ENV_SOURCES := $(TOP_DIR)/scripts/ktplace.sh $(TOP_DIR)/scripts/ktplace.csh

.PHONY: env
env: $(ENV_SCRIPTS)

# One rule per script, each copying only itself.
#
# This was one rule with a loop over both, and that is a race under `make -j`:
# make runs the recipe once per target, so two copies of the same loop run at
# once and both try to create both files, and the loser fails with "cp: cannot
# create regular file ... File exists". It only ever showed up once CI was given
# a parallel build, and the build has no reason to be serial.
$(TOP_DIR)/ktplace.sh: $(TOP_DIR)/scripts/ktplace.sh | $(TARGET)
	@if cmp -s "$<" "$@"; then echo "  up to date: $@"; \
	 else cp "$<" "$@" && echo "  generated: $@"; fi

$(TOP_DIR)/ktplace.csh: $(TOP_DIR)/scripts/ktplace.csh | $(TARGET)
	@if cmp -s "$<" "$@"; then echo "  up to date: $@"; \
	 else cp "$<" "$@" && echo "  generated: $@"; fi

# Static library
$(STATIC_LIB): $(LIB_OBJS) | dirs
	@echo "Creating static library $@..."
	@ar rcs $@ $(LIB_OBJS)
	@echo "Library created: $@"

# Compile local source files
# Object trees are nested (a module may live in a subdirectory, e.g.
# globalPlacer/simpl/), so the target directory is created before compiling -- gcc has
# to be able to write the generated .d file next to the .o.
$(OBJ_DIR)/%.o: %.cc
	@mkdir -p $(dir $@)
	@echo "Compiling $<..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) -MMD -MP -c $< -o $@

$(OBJ_DIR)/third_party/oneTBB/%.o: $(TBB_DIR)/src/tbb/%.cpp
	@mkdir -p $(dir $@)
	@echo "Compiling oneTBB $(notdir $<)..."
	@$(CXX) $(TBB_FLAGS) -MMD -MP -c $< -o $@

$(OBJ_DIR)/third_party/zlib/%.o: $(ZLIB_DIR)/%.c
	@mkdir -p $(dir $@)
	@echo "Compiling zlib $(notdir $<)..."
	@$(CC) $(ZLIB_FLAGS) -MMD -MP -c $< -o $@

$(TBB_LIB): $(TBB_OBJS)
	@mkdir -p $(dir $@)
	@ar rcs $@ $^

$(ZLIB_LIB): $(ZLIB_OBJS)
	@mkdir -p $(dir $@)
	@ar rcs $@ $^

# Include dependency files
-include $(DEPS) $(TBB_OBJS:.o=.d) $(ZLIB_OBJS:.o=.d)

# ============================================================================
# Unit tests (Boost.Test)
#
# One binary per component; each is a single translation unit that pulls in the
# Boost.Test runner, linked against the engine objects. Run with `make test`
# (alias: `make check`) from the repository root.
# ============================================================================

TEST_LIBS := -lboost_unit_test_framework
ifeq ($(shell uname -s),Darwin)
  HOMEBREW := $(shell brew --prefix 2>/dev/null)
  TEST_INCLUDES := $(if $(HOMEBREW),-isystem $(HOMEBREW)/include)
  TEST_LIBS := $(if $(HOMEBREW),-L$(HOMEBREW)/lib) $(TEST_LIBS)
endif

TEST_datamodel := datamodel/test/test_datamodel.cc
TEST_adaptor := adaptor/test/test_adaptor.cc
TEST_flow := test/test_flow.cc
TEST_util := util/test/test_util.cc
TEST_constraint := datamodel/test/test_constraint.cc
TEST_option := test/test_option.cc
TEST_viz := visualization/test/test_viz.cc
TEST_detail := detailPlacer/test/test_detail.cc
TEST_ntuplace1 := globalPlacer/ntuplace1/test/test_ntuplace1.cc
TEST_abacus := legalizer/abacus/test/test_abacus.cc
TEST_tcl := tcl/test/test_tcl.cc

TEST_BINS := $(BIN_DIR)/test_datamodel $(BIN_DIR)/test_adaptor $(BIN_DIR)/test_flow \
             $(BIN_DIR)/test_util $(BIN_DIR)/test_constraint $(BIN_DIR)/test_option $(BIN_DIR)/test_viz \
             $(BIN_DIR)/test_detail $(BIN_DIR)/test_ntuplace1 $(BIN_DIR)/test_abacus \
             $(BIN_DIR)/test_tcl

# SimPL's suite, appended rather than listed above so the line other suites add
# themselves to stays untouched.
TEST_simpl := globalPlacer/simpl/test/test_simpl.cc
TEST_BINS += $(BIN_DIR)/test_simpl

TEST_geometry := geometry/test/test_geometry.cc
TEST_BINS += $(BIN_DIR)/test_geometry

TEST_tetris := legalizer/tetris/test/test_tetris.cc
TEST_BINS += $(BIN_DIR)/test_tetris

TEST_ripplelg := legalizer/ripplelg/test/test_ripplelg.cc
TEST_BINS += $(BIN_DIR)/test_ripplelg

TEST_multirow := legalizer/multirow/test/test_multirow.cc
TEST_BINS += $(BIN_DIR)/test_multirow

# Builds the test binaries without running them. `make coverage` needs this:
# the coverage driver wants to run the binaries itself, once, under the
# instrumented build, rather than have make run them before gcov is ready.
.PHONY: test-build
test-build: $(TEST_BINS)

.PHONY: test check
test check: $(TEST_BINS)
	@fail=0; \
	for t in $(TEST_BINS); do \
	    echo "--- $$(basename $$t) ---"; \
	    $$t --log_level=test_suite || fail=1; \
	done; \
	if [ $$fail -ne 0 ]; then echo "TESTS FAILED"; exit 1; fi; \
	echo "All unit tests passed."

# Each test binary: its own source plus the engine objects (no main()).
$(BIN_DIR)/test_simpl: $(TEST_simpl) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building test_simpl..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(TEST_INCLUDES) -o $@ $(TEST_simpl) $(LIB_OBJS) $(LIBS) $(COVERAGE_LDFLAGS) $(TEST_LIBS)

$(BIN_DIR)/test_geometry: $(TEST_geometry) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building test_geometry..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(TEST_INCLUDES) -o $@ $(TEST_geometry) $(LIB_OBJS) $(LIBS) $(COVERAGE_LDFLAGS) $(TEST_LIBS)

$(BIN_DIR)/test_datamodel: $(TEST_datamodel) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building test_datamodel..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(TEST_INCLUDES) -o $@ $(TEST_datamodel) $(LIB_OBJS) $(LIBS) $(COVERAGE_LDFLAGS) $(TEST_LIBS)

$(BIN_DIR)/test_adaptor: $(TEST_adaptor) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building test_adaptor..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(TEST_INCLUDES) -o $@ $(TEST_adaptor) $(LIB_OBJS) $(LIBS) $(COVERAGE_LDFLAGS) $(TEST_LIBS)

$(BIN_DIR)/test_flow: $(TEST_flow) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building test_flow..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(TEST_INCLUDES) -o $@ $(TEST_flow) $(LIB_OBJS) $(LIBS) $(COVERAGE_LDFLAGS) $(TEST_LIBS)

$(BIN_DIR)/test_util: $(TEST_util) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building test_util..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(TEST_INCLUDES) -o $@ $(TEST_util) $(LIB_OBJS) $(LIBS) $(COVERAGE_LDFLAGS) $(TEST_LIBS)

$(BIN_DIR)/test_constraint: $(TEST_constraint) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building test_constraint..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(TEST_INCLUDES) -o $@ $(TEST_constraint) $(LIB_OBJS) $(LIBS) $(COVERAGE_LDFLAGS) $(TEST_LIBS)

$(BIN_DIR)/test_option: $(TEST_option) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building test_option..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(TEST_INCLUDES) -o $@ $(TEST_option) $(LIB_OBJS) $(LIBS) $(COVERAGE_LDFLAGS) $(TEST_LIBS)

$(BIN_DIR)/test_viz: $(TEST_viz) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building test_viz..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(TEST_INCLUDES) -o $@ $(TEST_viz) $(LIB_OBJS) $(LIBS) $(COVERAGE_LDFLAGS) $(TEST_LIBS)

$(BIN_DIR)/test_detail: $(TEST_detail) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building test_detail..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(TEST_INCLUDES) -o $@ $(TEST_detail) $(LIB_OBJS) $(LIBS) $(COVERAGE_LDFLAGS) $(TEST_LIBS)

$(BIN_DIR)/test_ntuplace1: $(TEST_ntuplace1) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building test_ntuplace1..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(TEST_INCLUDES) -o $@ $(TEST_ntuplace1) $(LIB_OBJS) $(LIBS) $(COVERAGE_LDFLAGS) $(TEST_LIBS)

$(BIN_DIR)/test_abacus: $(TEST_abacus) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building test_abacus..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(TEST_INCLUDES) -o $@ $(TEST_abacus) $(LIB_OBJS) $(LIBS) $(COVERAGE_LDFLAGS) $(TEST_LIBS)

$(BIN_DIR)/test_tetris: $(TEST_tetris) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building test_tetris..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(TEST_INCLUDES) -o $@ $(TEST_tetris) $(LIB_OBJS) $(LIBS) $(COVERAGE_LDFLAGS) $(TEST_LIBS)

$(BIN_DIR)/test_ripplelg: $(TEST_ripplelg) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building test_ripplelg..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(TEST_INCLUDES) -o $@ $(TEST_ripplelg) $(LIB_OBJS) $(LIBS) $(COVERAGE_LDFLAGS) $(TEST_LIBS)

$(BIN_DIR)/test_multirow: $(TEST_multirow) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building test_multirow..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(TEST_INCLUDES) -o $@ $(TEST_multirow) $(LIB_OBJS) $(LIBS) $(COVERAGE_LDFLAGS) $(TEST_LIBS)

# The Tcl tests read the example scripts next to them, so the source tree's
# location is compiled in rather than guessed from the working directory the
# binary happens to be run from.
$(BIN_DIR)/test_tcl: $(TEST_tcl) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building test_tcl..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(TEST_INCLUDES) -DKTPLACE_SOURCE_ROOT='"$(abspath $(CURDIR))"' -o $@ $(TEST_tcl) \
		$(LIB_OBJS) $(LIBS) $(COVERAGE_LDFLAGS) $(TEST_LIBS)

# ============================================================================
# GUI: `make GUI=1` links the Qt window into ktplace for `ktplace --gui`;
# without it gui/kt_noGui.cc is linked instead, and --gui says how to get the
# window.
# `make gui-test` runs the GUI suite offscreen. Only these need Qt 6, found
# through pkg-config. Qt's headers require position-independent code, and its
# `emit` keyword would rename Logger::emit.
# ============================================================================

.PHONY: gui-test
gui-test: $(BIN_DIR)/test_gui
	@QT_QPA_PLATFORM=offscreen $(BIN_DIR)/test_gui --log_level=test_suite

$(GUI_OBJS) $(GUI_ENTRY_OBJ): $(OBJ_DIR)/gui/%.o: gui/%.cc
	@mkdir -p $(dir $@)
	@echo "Compiling $<..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(QT_CFLAGS) -MMD -MP -c $< -o $@

$(BIN_DIR)/test_gui: $(TEST_gui) $(GUI_OBJS) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building test_gui..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(TEST_INCLUDES) $(QT_CFLAGS) -o $@ $(TEST_gui) $(GUI_OBJS) \
		$(LIB_OBJS) $(LIBS) $(QT_LIBS) $(TEST_LIBS)

# scripts/gui_demo.sh records the README's GUI demo with this program.
$(BIN_DIR)/gui_demo: ../scripts/gui_demo.cc $(GUI_OBJS) $(LIB_OBJS) $(BUNDLED_LIBS) | dirs
	@echo "  Building gui_demo..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(QT_CFLAGS) -o $@ ../scripts/gui_demo.cc $(GUI_OBJS) \
		$(LIB_OBJS) $(LIBS) $(QT_LIBS)

$(NO_GUI_OBJ): $(OBJ_DIR)/gui/%.o: gui/%.cc
	@mkdir -p $(dir $@)
	@echo "Compiling $<..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) -MMD -MP -c $< -o $@

-include $(GUI_OBJS:.o=.d) $(GUI_ENTRY_OBJ:.o=.d) $(NO_GUI_OBJ:.o=.d)

# ============================================================================
# Line coverage
# ============================================================================
#
# Built and reported by scripts/coverage_report.py, which reads gcov's JSON and
# prints per-file and per-directory figures. gcov is used directly rather than
# lcov because it ships with gcc: a coverage gate that needs an extra package
# installed is a coverage gate that silently does not run.

.PHONY: coverage coverage-clean
coverage:
	@python3 ../scripts/coverage_report.py --clean --build \
		--min $(or $(COVERAGE_MIN),0)

coverage-clean:
	@rm -rf $(BUILD_DIR)-cov

# Clean
# The env wrappers point at $(BIN_DIR)/ktplace, so leaving them behind would
# leave a ktplace.sh that reports a missing binary until the next build.
clean:
	@echo "Cleaning $(BUILD_DIR)..."
	@rm -f $(ENV_SCRIPTS)
	@rm -rf $(BUILD_DIR)

# Rebuild
rebuild: clean all

# Help
help:
	@echo "KTPlace Build System"
	@echo "===================="
	@echo "Targets:"
	@echo "  all       - Build executable (default)"
	@echo "  lib       - Build static library"
	@echo "  test      - Build and run the unit tests (alias: check)"
	@echo "  gui-test  - Build and run the GUI tests offscreen (needs Qt 6)"
	@echo "  clean     - Remove build artifacts"
	@echo "  rebuild   - Clean and rebuild"
	@echo "  help      - Show this help message"
	@echo ""
	@echo "Variables:"
	@echo "  GUI=1     - Link the Qt 6 window in, for 'ktplace --gui'"
	@echo "  STATIC=1  - Link glibc and libstdc++ in too (not with GUI=1)"
	@echo ""
	@echo "Configuration:"
	@echo "  CXX       = $(CXX)"
	@echo "  CXXFLAGS  = $(CXXFLAGS)"
	@echo "  LIBS      = $(LIBS)"
	@echo "  GUI       = $(GUI)"
	@echo "  STATIC    = $(STATIC)"
	@echo "  Build dir = $(BUILD_DIR)"

# Object list for dependency tracking (used by parent makefiles)
objlist:
	@echo "$(LOCAL_OBJS)"

