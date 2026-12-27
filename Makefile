APP = build/FlyRender.app
BIN = $(APP)/Contents/MacOS/FlyRender
OBJ = $(patsubst src/%,build/%.o,$(wildcard src/*.cpp src/*.mm))
FLAGS = -std=c++20 -O3 -mcpu=apple-m1 -fobjc-arc -mmacosx-version-min=14.0 -Wall -Wno-unused-variable -Wno-missing-braces
LIBS = -framework AppKit -framework Metal -framework MetalKit -framework QuartzCore -framework ImageIO -framework UniformTypeIdentifiers -lcompression -lz

$(BIN): $(OBJ) Info.plist assets/AppIcon.icns
	mkdir -p $(dir $@) $(APP)/Contents/Resources && cp Info.plist $(APP)/Contents/ && cp assets/AppIcon.icns $(APP)/Contents/Resources/
	clang++ -mmacosx-version-min=14.0 $(OBJ) $(LIBS) -o $@
	codesign -s - -f $(APP) 2>/dev/null
build/%.o: src/% src/edit.hpp src/core.hpp src/engine.hpp src/shaders.inc src/ui.hpp src/pt.hpp src/pt_core.hpp src/core_engine.hpp src/plat.hpp src/simd_shim.hpp
	@mkdir -p build
	clang++ $(FLAGS) -c $< -o $@
clean:
	rm -rf build
.PHONY: clean

# FlyEditor: 같은 엔진을 쓰는 건축 도구 (make editor)
EAPP = build/FlyEditor.app
EBIN = $(EAPP)/Contents/MacOS/FlyEditor
EOBJ = $(filter-out build/main.mm.o build/ui.mm.o build/pt.mm.o,$(OBJ)) build/editor.o
editor: $(EBIN)
$(EBIN): $(EOBJ) Info.plist
	mkdir -p $(dir $@) $(EAPP)/Contents/Resources && sed -e 's/FlyRender/FlyEditor/g' -e 's/local.flyrender/local.flyeditor/' -e 's/0\.4\.0/0.1.0/' Info.plist > $(EAPP)/Contents/Info.plist && cp assets/AppIcon.icns $(EAPP)/Contents/Resources/
	clang++ -mmacosx-version-min=14.0 $(EOBJ) $(LIBS) -o $@
	codesign -s - -f $(EAPP) 2>/dev/null
build/editor.o: src/editor/editor.mm src/core.hpp src/engine.hpp src/edit.hpp src/core_engine.hpp src/plat.hpp
	@mkdir -p build
	clang++ $(FLAGS) -c $< -o $@
.PHONY: editor
