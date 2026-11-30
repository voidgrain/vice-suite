LLVM_PREFIX := $(shell brew --prefix llvm 2>/dev/null)
ifeq ($(origin CXX), default)
CXX := $(if $(LLVM_PREFIX),$(LLVM_PREFIX)/bin/clang++,clang++)
endif
ifeq ($(origin LD), default)
LD  := $(if $(LLVM_PREFIX),$(LLVM_PREFIX)/bin/ld.lld,ld.lld)
endif
LLVM_INC    := $(shell $(CXX) -print-file-name=include)

SEMVER    := $(shell tr -d ' \t\r\n' < VERSION)
GIT_SHA   := $(shell git rev-parse --short HEAD 2>/dev/null || echo dev)
GIT_DIRTY := $(shell git rev-parse --is-inside-work-tree >/dev/null 2>&1 && (git diff --quiet 2>/dev/null && git diff --cached --quiet 2>/dev/null || echo -dirty))
FULL_VER  := v$(SEMVER)+$(GIT_SHA)$(GIT_DIRTY)

CXXFLAGS := --target=x86_64-unknown-freebsd13 -msse4.1 -std=c++17 -fPIC -O2 -Wall -Wextra \
            -ffreestanding -fno-exceptions -fno-rtti -fno-threadsafe-statics \
            -fno-builtin -nostdinc++ -Iinclude -Isrc -Ibuild -isystem $(LLVM_INC)

LDFLAGS  := -shared -Bsymbolic -z max-page-size=0x4000 -z separate-loadable-segments \
            -e pad_bootstrap --export-dynamic

MENU_SRCS := src/main.cpp $(wildcard src/core/*.cpp src/game/*.cpp src/menu/*.cpp src/overlay/*.cpp)
MENU_OBJS := $(patsubst src/%.cpp,build/obj/%.o,$(MENU_SRCS))

LOADER_COMMON_SRCS := loader/ps5debug.cpp loader/injector.cpp
LOADER_COMMON_OBJS := $(patsubst loader/%.cpp,build/loader/%.o,$(LOADER_COMMON_SRCS))
LOADER_OBJS        := build/loader/main_oneshot.o $(LOADER_COMMON_OBJS) build/loader/menu_blob.o
AUTOLOADER_OBJS    := build/loader/main_daemon.o build/loader/mailbox.o $(LOADER_COMMON_OBJS) build/loader/menu_blob.o

VERSION_HDR       := build/version_gen.h
MENU_TARGET       := build/vice_suite.elf
LOADER_TARGET     := build/ViceSuiteLoader.elf
AUTOLOADER_TARGET := build/ViceSuiteAutoLoader.elf

all: $(VERSION_HDR) $(MENU_TARGET) $(LOADER_TARGET) $(AUTOLOADER_TARGET)

$(VERSION_HDR): FORCE
	@mkdir -p build
	@printf '#pragma once\n#define VICE_SUITE_SEMVER "%s"\n#define VICE_SUITE_VERSION "%s"\n' \
		"$(SEMVER)" "$(FULL_VER)" > build/version_gen.h.tmp
	@cmp -s build/version_gen.h.tmp $@ && rm -f build/version_gen.h.tmp || mv build/version_gen.h.tmp $@

build/obj/%.o: src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/obj/main.o build/obj/menu/PageWorldSettings.o: $(VERSION_HDR)

$(MENU_TARGET): $(MENU_OBJS)
	$(LD) $(LDFLAGS) $(MENU_OBJS) -o $@

build/loader/%.o: loader/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -Iloader -c $< -o $@

build/loader/main_oneshot.o: loader/main.cpp $(VERSION_HDR)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -Iloader -c $< -o $@

build/loader/main_daemon.o: loader/main.cpp $(VERSION_HDR)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -Iloader -DAUTOLOAD_DAEMON -c $< -o $@

build/loader/menu_blob.o: loader/menu_blob.S $(MENU_TARGET)
	@mkdir -p $(dir $@)
	$(CXX) --target=x86_64-unknown-freebsd13 -c $< -o $@

$(LOADER_TARGET): $(LOADER_OBJS) loader/linker.ld
	$(LD) -shared -Bsymbolic -z max-page-size=0x4000 -T loader/linker.ld -e _start $(LOADER_OBJS) -o $@

$(AUTOLOADER_TARGET): $(AUTOLOADER_OBJS) loader/linker.ld
	$(LD) -shared -Bsymbolic -z max-page-size=0x4000 -T loader/linker.ld -e _start $(AUTOLOADER_OBJS) -o $@

# macOS only: regenerate baked 4K fonts & vector icons into src/overlay/UiAssets.h
assets:
	clang++ -std=c++17 -O2 -ObjC++ -framework CoreGraphics -framework CoreText -framework CoreFoundation -framework ImageIO \
		tools/bake_assets.mm -o tools/bake_assets
	./tools/bake_assets src/overlay/UiAssets.h

release: all
	@./tools/release.sh archive

list-releases:
	@./tools/release.sh list

deploy:
	@./tools/release.sh deploy $(if $(VER),$(VER),latest)

rollback:
	@./tools/release.sh rollback

clean:
	rm -rf build

FORCE:

.PHONY: all clean assets release list-releases deploy rollback FORCE
