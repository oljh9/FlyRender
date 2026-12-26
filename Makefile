APP = build/FlyRender.app
BIN = $(APP)/Contents/MacOS/FlyRender
OBJ = $(patsubst src/%,build/%.o,$(wildcard src/*.cpp src/*.mm))
FLAGS = -std=c++20 -O3 -mcpu=apple-m1 -fobjc-arc -mmacosx-version-min=14.0 -Wall -Wno-unused-variable -Wno-missing-braces
LIBS = -framework AppKit -framework Metal -framework MetalKit -framework QuartzCore -framework ImageIO -framework UniformTypeIdentifiers -lcompression -lz

$(BIN): $(OBJ) Info.plist
	mkdir -p $(dir $@) && cp Info.plist $(APP)/Contents/
	clang++ -mmacosx-version-min=14.0 $(OBJ) $(LIBS) -o $@
	codesign -s - -f $(APP) 2>/dev/null
build/%.o: src/% src/core.hpp src/engine.hpp src/shaders.inc src/ui.hpp src/pt.hpp src/core_engine.hpp src/plat.hpp src/simd_shim.hpp
	@mkdir -p build
	clang++ $(FLAGS) -c $< -o $@
clean:
	rm -rf build
.PHONY: clean
