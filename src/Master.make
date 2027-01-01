# KTPlace Master.make - Hierarchical build system for C++23
# Each component's Master.make lists its sources in SRCS; everything is built here.

# ============================================================================
# Configuration
# ============================================================================

# Compiler settings
CXX := g++
ifeq ($(origin CC),default)
  CC := gcc
endif
MACHINE := $(shell $(CXX) -dumpmachine)
SYSTEM := $(if $(findstring mingw,$(MACHINE))$(findstring windows,$(MACHINE)),Windows,Linux)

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
ifeq ($(SYSTEM),Windows)
  CXXFLAGS += -DNOMINMAX -Wa,-mbig-obj
  SYSTEM_LIBS := -lgdi32 -limm32 -Wl,--stack,8388608
  EXE := .exe
endif
# oneTBB, zlib and CImg are git submodules under third_party/. oneTBB and zlib are
# built here into static archives and CImg is header-only, so a clone needs only
# a C++23 compiler and make. The window's libraries are submodules too: see the
# GUI section.
THIRD_PARTY := $(abspath $(CURDIR)/../third_party)
TBB_DIR := $(THIRD_PARTY)/oneTBB
ZLIB_DIR := $(THIRD_PARTY)/zlib
CIMG_DIR := $(THIRD_PARTY)/CImg
ifeq ($(and $(wildcard $(TBB_DIR)/include/oneapi/tbb.h),$(wildcard $(ZLIB_DIR)/zlib.h),$(wildcard $(CIMG_DIR)/CImg.h)),)
  $(error third_party/ is incomplete: run 'git submodule update --init --recursive')
endif

# All quoted includes are project-root-relative (e.g. "datamodel/kt_dm.h").
INCLUDES := -I. -isystem $(TBB_DIR)/include -isystem $(ZLIB_DIR) -isystem $(CIMG_DIR)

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
TBB_FLAGS := -std=c++17 -O2 -w -pthread -D__TBB_BUILD \
             -D__TBB_DYNAMIC_LOAD_ENABLED=0 -D__TBB_SOURCE_DIRECTLY_INCLUDED=1 \
             -I$(TBB_DIR)/include -I$(TBB_DIR)/src
ifneq ($(filter x86_64%,$(MACHINE)),)
  TBB_FLAGS += -mrtm -mwaitpkg
endif
ifeq ($(findstring clang,$(shell $(CXX) --version)),)
  TBB_FLAGS += -flifetime-dse=1
endif

ZLIB_SRCS := adler32 compress crc32 deflate gzclose gzlib gzread gzwrite infback inffast inflate \
             inftrees trees uncompr zutil
ZLIB_FLAGS := -O2 -w -D_LARGEFILE64_SOURCE=1 -DHAVE_UNISTD_H -DHAVE_STDARG_H

BUNDLED_LIBS := $(LIB_DIR)/libtbb.a $(LIB_DIR)/libz.a
LIBS := $(STATIC_LDFLAGS) $(BUNDLED_LIBS) -pthread $(SYSTEM_LIBS)

# Subdirectories
SUBDIRS := datamodel solver io globalPlacer legalizer detailPlacer visualization util tcl geometry

# Source files in current directory
LOCAL_SRCS := kt_place.cc kt_option.cc kt_flowMgr.cc kt_batch.cc kt_shell.cc kt_tclCmd.cc

GUI ?= 0
ifeq ($(SYSTEM)$(GUI)$(STATIC),Linux11)
  $(error GUI=1 cannot be combined with STATIC=1: the window loads X11 and OpenGL at run time)
endif
include gui/Master.make
GUI_OBJS := $(SRCS:%.cc=$(OBJ_DIR)/gui/%.o) $(OBJ_DIR)/gui/fonts.o
GUI_LIBS := $(LIB_DIR)/libimgui.a $(LIB_DIR)/libglfw.a
NO_GUI_OBJ := $(OBJ_DIR)/gui/kt_noGui.o

# ============================================================================
# Derived variables
# ============================================================================

SUBDIR_SRCS :=
define addComponent
include $(1)/Master.make
SUBDIR_SRCS += $$(SRCS:%=$(1)/%)
endef
$(foreach dir,$(SUBDIRS),$(eval $(call addComponent,$(dir))))

ALL_OBJS := $(patsubst %.cc,$(OBJ_DIR)/%.o,$(LOCAL_SRCS) $(SUBDIR_SRCS))
DEPS := $(ALL_OBJS:.o=.d)

# Final targets
TARGET := $(BIN_DIR)/ktplace$(EXE)
STATIC_LIB := $(LIB_DIR)/libktplace.a

# Engine objects without the entry point, so the library and the unit tests
# can link against them (kt_place.cc owns main()).
LIB_OBJS := $(filter-out $(OBJ_DIR)/kt_place.o,$(ALL_OBJS))
MAIN_OBJS := $(OBJ_DIR)/kt_place.o $(if $(EXE),$(OBJ_DIR)/windows.o)

# The executable is the engine plus main() plus one front end for --gui. A
# stamp holding GUI relinks it when GUI changes and nothing else did.
GUI_STAMP := $(OBJ_DIR)/gui.stamp
$(shell mkdir -p $(OBJ_DIR) && (echo $(GUI) | cmp -s - $(GUI_STAMP) || echo $(GUI) > $(GUI_STAMP)))
ifeq ($(GUI),1)
  FRONT := $(GUI_OBJS) $(GUI_LIBS)
else
  FRONT := $(NO_GUI_OBJ)
endif

# ============================================================================
# Phony targets
# ============================================================================

.PHONY: all clean rebuild lib test test-build check dirs help

.DEFAULT_GOAL := all

# Default target
all: dirs $(TARGET) env

# Static library
lib: dirs $(STATIC_LIB)

# Create necessary directories
dirs:
	@mkdir -p $(OBJ_DIR) $(BIN_DIR) $(LIB_DIR)

# Main executable
$(TARGET): $(LIB_OBJS) $(MAIN_OBJS) $(FRONT) $(BUNDLED_LIBS) $(GUI_STAMP) | dirs
	@echo "Linking $@..."
	@$(CXX) $(CXXFLAGS) -o $@ $(LIB_OBJS) $(MAIN_OBJS) $(FRONT) $(LIBS) $(COVERAGE_LDFLAGS)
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
	@$(AR) rcs $@ $(LIB_OBJS)
	@echo "Library created: $@"

# Compile local source files
# Object trees are nested (a module may live in a subdirectory, e.g.
# globalPlacer/simpl/), so the target directory is created before compiling -- gcc has
# to be able to write the generated .d file next to the .o.
$(OBJ_DIR)/%.o: %.cc
	@mkdir -p $(dir $@)
	@echo "Compiling $<..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) -MMD -MP -c $< -o $@

# The program's icon on Windows, and the manifest that makes file names UTF-8.
WINDRES ?= windres
$(OBJ_DIR)/windows.o: $(wildcard ../scripts/windows/*)
	@mkdir -p $(@D)
	@$(WINDRES) -I ../scripts/windows ../scripts/windows/ktplace.rc $@

# $(call bundledLibrary,archive,source directory,suffix,compiler and flags,sources)
define bundledLibrary
$(LIB_DIR)/lib$(1).a: $(5:%=$(OBJ_DIR)/third_party/$(1)/%.o)
	@mkdir -p $$(@D)
	@$(AR) rcs $$@ $$^

$(OBJ_DIR)/third_party/$(1)/%.o: $(2)/%$(3)
	@mkdir -p $$(@D)
	@echo "Compiling $(1) $$(<F)..."
	@$(4) -MMD -MP -c $$< -o $$@

-include $(5:%=$(OBJ_DIR)/third_party/$(1)/%.d)
endef
$(eval $(call bundledLibrary,tbb,$(TBB_DIR)/src/tbb,.cpp,$(CXX) $(TBB_FLAGS),$(TBB_SRCS)))
$(eval $(call bundledLibrary,z,$(ZLIB_DIR),.c,$(CC) $(ZLIB_FLAGS),$(ZLIB_SRCS)))

# Include dependency files
-include $(DEPS)

# ============================================================================
# Unit tests (Boost.Test)
#
# One binary per component; each is a single translation unit that pulls in the
# Boost.Test runner, linked against the engine objects. Run with `make test`
# (alias: `make check`) from the repository root.
# ============================================================================

TEST_LIBS := -lboost_unit_test_framework$(if $(EXE),-mt)

TEST_SRCS := datamodel/test/test_datamodel.cc datamodel/test/test_constraint.cc io/test/test_io.cc \
             test/test_flow.cc test/test_option.cc util/test/test_util.cc visualization/test/test_viz.cc \
             detailPlacer/fastdp/test/test_fastdp.cc globalPlacer/ntuplace1/test/test_ntuplace1.cc \
             globalPlacer/simpl/test/test_simpl.cc globalPlacer/kraftwerk2/test/test_kraftwerk2.cc \
             globalPlacer/eplace/test/test_eplace.cc geometry/test/test_geometry.cc solver/test/test_solver.cc tcl/test/test_tcl.cc \
             legalizer/abacus/test/test_abacus.cc legalizer/tetris/test/test_tetris.cc \
             legalizer/ripplelg/test/test_ripplelg.cc legalizer/multirow/test/test_multirow.cc
TEST_BINS := $(patsubst %.cc,$(BIN_DIR)/%,$(notdir $(TEST_SRCS)))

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

# Each test binary: its own source plus the engine objects (no main()). The Tcl
# tests read the example scripts next to them, so they get the source tree's path.
$(BIN_DIR)/test_tcl: TEST_DEFINES := -DKTPLACE_SOURCE_ROOT='"$(abspath $(CURDIR))"'

define testBinary
$(BIN_DIR)/$(basename $(notdir $(1))): $(1) $$(LIB_OBJS) $$(BUNDLED_LIBS) | dirs
	@echo "  Building $$(@F)..."
	@$$(CXX) $$(CXXFLAGS) $$(INCLUDES) $$(TEST_DEFINES) -o $$@ $$< $$(LIB_OBJS) \
		$$(LIBS) $$(COVERAGE_LDFLAGS) $$(TEST_LIBS)
endef
$(foreach src,$(TEST_SRCS),$(eval $(call testBinary,$(src))))

# ============================================================================
# GUI: `make GUI=1` links the window into ktplace for `ktplace --gui`; without it
# gui/kt_noGui.cc is linked instead, and --gui says how to get the window.
# `make gui-test` runs the GUI suite, which needs no display.
#
# The window is drawn with Dear ImGui in a GLFW window, both compiled here from
# third_party/. X11 and OpenGL themselves are loaded when the window opens. The
# fonts are linked in; scripts/make_gui_fonts.py makes them.
# ============================================================================

GLFW_DIR := $(THIRD_PARTY)/glfw
IMGUI_DIR := $(THIRD_PARTY)/imgui

ifneq ($(filter 1,$(GUI))$(filter gui-test %/test_gui %/gui_demo,$(MAKECMDGOALS)),)
  ifeq ($(and $(wildcard $(GLFW_DIR)/include),$(wildcard $(IMGUI_DIR)/imgui.h)),)
    $(error third_party/ is incomplete: run 'git submodule update --init --recursive')
  endif
endif

GLFW_SRCS := context init input monitor platform vulkan window egl_context osmesa_context \
             null_init null_joystick null_monitor null_window
IMGUI_SRCS := imgui imgui_draw imgui_tables imgui_widgets misc/cpp/imgui_stdlib \
              backends/imgui_impl_glfw backends/imgui_impl_opengl3

GUI_INCLUDES := -DGLFW_INCLUDE_NONE -isystem $(IMGUI_DIR) -isystem $(IMGUI_DIR)/backends \
                -isystem $(GLFW_DIR)/include
GUI_LIB_FLAGS := -std=c++20 -O2 -w $(GUI_INCLUDES)

ifeq ($(SYSTEM),Windows)
  GLFW_SRCS += win32_init win32_joystick win32_module win32_monitor win32_thread win32_time \
               win32_window wgl_context
  GLFW_FLAGS := -O2 -w -D_GLFW_WIN32 -DUNICODE -D_UNICODE
else
  GLFW_SRCS += glx_context linux_joystick posix_module posix_poll posix_thread posix_time \
               x11_init x11_monitor x11_window xkb_unicode

# GLFW includes X11 headers, which X.Org keeps in one repository per library. A
# plain clone leaves these submodules out; the first build of the window fetches
# them. Xcursor.h is there as a template that only lacks the library's version,
# which GLFW does not use.
  XORG_DIR := $(THIRD_PARTY)/xorg
  XORG_INCLUDES := $(patsubst %,$(XORG_DIR)/%/include,xorgproto libx11 libxcursor libxext libxfixes \
                                                      libxi libxinerama libxrandr libxrender)
  XCURSOR_HEADER := $(OBJ_DIR)/xorg/X11/Xcursor/Xcursor.h
  GLFW_FLAGS := -O2 -w -D_GLFW_X11 -D_DEFAULT_SOURCE \
                $(patsubst %,-isystem %,$(OBJ_DIR)/xorg $(XORG_INCLUDES))

$(XORG_INCLUDES) &:
	@echo "Fetching the X11 headers from X.Org..."
	@git -C $(XORG_DIR) submodule --quiet update --init --checkout --jobs 9 .

$(XCURSOR_HEADER): | $(XORG_INCLUDES)
	@mkdir -p $(@D)
	@cp $(XORG_DIR)/libxcursor/include/X11/Xcursor/Xcursor.h.in $@

$(GLFW_SRCS:%=$(OBJ_DIR)/third_party/glfw/%.o): $(XCURSOR_HEADER)
endif
$(eval $(call bundledLibrary,glfw,$(GLFW_DIR)/src,.c,$(CC) $(GLFW_FLAGS),$(GLFW_SRCS)))
$(eval $(call bundledLibrary,imgui,$(IMGUI_DIR),.cpp,$(CXX) $(GUI_LIB_FLAGS),$(IMGUI_SRCS)))

$(GUI_OBJS): INCLUDES += $(GUI_INCLUDES)
$(filter-out %/fonts.o,$(GUI_OBJS)): $(IMGUI_DIR)/imgui.h

$(OBJ_DIR)/gui/fonts.o: $(wildcard gui/fonts/*.ttf)
	@mkdir -p $(@D)
	@cd $(<D) && $(LD) -r -b binary $(if $(EXE),,-z noexecstack) -o $(abspath $@) $(^F)

.PHONY: gui-test
gui-test: $(BIN_DIR)/test_gui
	@$(BIN_DIR)/test_gui --log_level=test_suite

# scripts/gui_demo.sh records the README's GUI demo with gui_demo.
$(BIN_DIR)/test_gui: gui/test/test_gui.cc
$(BIN_DIR)/gui_demo: ../scripts/gui_demo.cc
$(BIN_DIR)/test_gui $(BIN_DIR)/gui_demo: $(GUI_OBJS) $(LIB_OBJS) $(GUI_LIBS) $(BUNDLED_LIBS) | dirs
	@echo "  Building $(@F)..."
	@$(CXX) $(CXXFLAGS) $(INCLUDES) $(GUI_INCLUDES) -o $@ $(filter %.cc,$^) $(GUI_OBJS) $(LIB_OBJS) \
		$(GUI_LIBS) $(LIBS) $(if $(filter test_gui,$(@F)),$(TEST_LIBS))

-include $(GUI_OBJS:.o=.d) $(NO_GUI_OBJ:.o=.d)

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
	@echo "  gui-test  - Build and run the GUI tests (no display needed)"
	@echo "  clean     - Remove build artifacts"
	@echo "  rebuild   - Clean and rebuild"
	@echo "  help      - Show this help message"
	@echo ""
	@echo "Variables:"
	@echo "  GUI=1     - Link the window in, for 'ktplace --gui'"
	@echo "  STATIC=1  - Link glibc and libstdc++ in too (with GUI=1 only on Windows)"
	@echo ""
	@echo "Configuration:"
	@echo "  CXX       = $(CXX)"
	@echo "  CXXFLAGS  = $(CXXFLAGS)"
	@echo "  LIBS      = $(LIBS)"
	@echo "  GUI       = $(GUI)"
	@echo "  STATIC    = $(STATIC)"
	@echo "  Build dir = $(BUILD_DIR)"
