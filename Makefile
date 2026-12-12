# Kerosene - Cross-compiling Kerosene.asi for Windows from Linux
# Requires the Windows SDK downloaded to .xwin/ using https://github.com/Jake-Shadle/xwin
# Requires lld
#
# Usage:
#   make              # build
#   make clean        # remove build artifacts
#   make vicehook.lib # force rebuild ViceHook.lib
#
# Environment overrides:
#   CLANG       - clang binary (default: clang)
#   VICEHOOK_SDK - path to ViceHook SDK (default: ./sdk/vicehook)

# ---- Configuration ---------------------------------------------------------------------------
CLANG       ?= clang
BUILD_DIR   := build

# Windows SDK paths
XWIN_SDK_INC    := .xwin/sdk/include/10.0.26100
XWIN_SDK_LIB_UM := .xwin/sdk/lib/um/x86_64
XWIN_SDK_LIB_UCRT := .xwin/sdk/lib/ucrt/x86_64
XWIN_CRT_INC    := .xwin/crt/include
XWIN_CRT_LIB    := .xwin/crt/lib/x86_64

# ViceHook SDK
VICEHOOK_SDK ?= $(CURDIR)/sdk/vicehook

# Output
OUTPUT := $(BUILD_DIR)/Kerosene.asi

SRC_FILES := $(sort $(wildcard src/*.cpp))
OBJ_FILES := $(patsubst src/%.cpp,$(BUILD_DIR)/%.o,$(SRC_FILES))

# ViceHook.lib resolution (pre-built or generated from .def)
VICEHOOK_LIB_DIR := $(VICEHOOK_SDK)
ifeq ($(wildcard $(VICEHOOK_SDK)/ViceHook.lib),)
    VICEHOOK_LIB_DIR := $(VICEHOOK_SDK)/lib
endif
ifeq ($(wildcard $(VICEHOOK_LIB_DIR)/ViceHook.lib),)
    VICEHOOK_LIB_DIR := $(BUILD_DIR)
    VICEHOOK_LIB := $(BUILD_DIR)/ViceHook.lib
else
    VICEHOOK_LIB := $(VICEHOOK_LIB_DIR)/ViceHook.lib
endif

# compiler/linker flags
CXXFLAGS = -std=c++17 -O2 -fno-rtti -fms-extensions -fms-compatibility -fms-compatibility-version=19.40
CXXFLAGS += -D_CRT_SECURE_NO_WARNINGS -D_CRT_NONSTDC_NO_WARNINGS -D_HAS_EXCEPTIONS=0
CXXFLAGS += -DUNICODE -D_UNICODE

INCLUDES = -I$(VICEHOOK_SDK)/inc -Isrc
INCLUDES += -I$(XWIN_SDK_INC)/um -I$(XWIN_SDK_INC)/shared -I$(XWIN_SDK_INC)/ucrt
INCLUDES += -I$(XWIN_CRT_INC) -I$(XWIN_SDK_INC)/um/winrt

WARN_FILTER = -Wno-nonportable-include-path -Wno-pragma-pack -Wno-ignored-pragma-intrinsic -Wno-ignored-attributes

TARGET = --target=x86_64-pc-windows-msvc
LDFLAGS = -fuse-ld=lld-link

.PHONY: all clean vicehook.lib
all: $(OUTPUT)

clean:
	@echo "Cleaning build artifacts..."
	rm -rf $(BUILD_DIR)
	@echo "Done."


# Check if .xwin/ exists
ifeq ($(wildcard .xwin),)
    $(error Windows SDK not found in .xwin/ Install xwin first: cargo install xwin --locked, then run: xwin --accept-license splat --output .xwin)
endif


# ViceHook.lib generation
$(BUILD_DIR)/ViceHook.lib: $(VICEHOOK_SDK)/ViceHook.def | $(BUILD_DIR)
	@echo "Generating ViceHook.lib from ViceHook.def..."
	@llvm-lib /nologo /machine:x64 /def:"$<" /out:"$@"

vicehook.lib: $(VICEHOOK_LIB)


# compile
$(BUILD_DIR)/%.o: src/%.cpp | $(BUILD_DIR)
	@echo "  Compiling $<..."
	@$(CLANG) $(TARGET) $(LDFLAGS) $(CXXFLAGS) $(INCLUDES) $(WARN_FILTER) -c "$<" -o "$@"

# link
$(OUTPUT): $(OBJ_FILES) $(VICEHOOK_LIB) | $(BUILD_DIR)
	@echo ""
	@echo "  Linking $@..."
	@$(CLANG) $(TARGET) $(LDFLAGS) $(CXXFLAGS) $(INCLUDES) $(WARN_FILTER) \
		-shared \
		-Xlinker /DLL \
		-Xlinker /INCLUDE:kerosene_version_marker \
		-Xlinker /LIBPATH:"$(BUILD_DIR)" \
		-Xlinker /LIBPATH:"$(VICEHOOK_LIB_DIR)" \
		-Xlinker /LIBPATH:"$(XWIN_CRT_LIB)" \
		-Xlinker /LIBPATH:"$(XWIN_SDK_LIB_UM)" \
		-Xlinker /LIBPATH:"$(XWIN_SDK_LIB_UCRT)" \
		-o "$@" $(OBJ_FILES) \
		-lViceHook -lMSVCRT -lvcruntime -lucrt -luser32 -lgdi32
	@if [ -f "$@" ]; then \
		SIZE=$$(du -h "$@" | cut -f1); \
		echo ""; \
		echo "Built $@ ($$SIZE)"; \
		echo "  Compiled: $$(echo $(OBJ_FILES) | wc -w) files"; \
		echo ""; \
	else \
		echo "Error: Build failed"; \
		exit 1; \
	fi

$(BUILD_DIR):
	@mkdir -p "$@"
