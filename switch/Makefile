ifeq ($(strip $(DEVKITPRO)),)
$(error Set DEVKITPRO to your devkitPro installation)
endif

include $(DEVKITPRO)/libnx/switch_rules

TARGET := fiber-test
ARCH := -march=armv8-a+crc -mtune=cortex-a57 -mtp=soft -fPIE
FLAGS := $(ARCH) -O2 -g -Wall -Wextra -std=c++17 -D__SWITCH__ -DWP_ASM_FIBERS \
	-isystem $(DEVKITPRO)/libnx/include -I../engine/include
LDFLAGS := $(ARCH) -specs=$(DEVKITPRO)/libnx/switch.specs \
	-L$(DEVKITPRO)/libnx/lib

.PHONY: all clean
all: $(TARGET).nro graphics-test.nro

# This object is a compile check only; a Switch video backend is still needed.
.PHONY: renderer-check
renderer-check: build/gx_render_gl.o

build:
	mkdir -p $@

build/main.o: fiber_test.cpp | build
	$(CXX) $(FLAGS) -MMD -MP -c $< -o $@

build/fiber.o: ../engine/src/core/fiber.cpp | build
	$(CXX) $(FLAGS) -MMD -MP -c $< -o $@

$(TARGET).elf: build/main.o build/fiber.o
	$(CXX) $(LDFLAGS) $^ -lnx -o $@

$(TARGET).nacp:
	$(DEVKITPRO)/tools/bin/nacptool --create "Fiber diagnostic" "WondersBeyondRecomp" "0.1.0" $@

$(TARGET).nro: $(TARGET).elf $(TARGET).nacp
	$(DEVKITPRO)/tools/bin/elf2nro $< $@ --nacp=$(TARGET).nacp

build/graphics_shaders.h: extract_shaders.py ../engine/src/gpu/gx_render_gl.cpp | build
	python3 extract_shaders.py ../engine/src/gpu/gx_render_gl.cpp $@

build/graphics_test.o: graphics_test.cpp build/graphics_shaders.h | build
	$(CXX) $(FLAGS) -isystem $(DEVKITPRO)/portlibs/switch/include -Ibuild -MMD -MP -c $< -o $@

build/switch_egl_window.o: ../engine/src/platform/switch_egl_window.cpp | build
	$(CXX) $(FLAGS) -isystem $(DEVKITPRO)/portlibs/switch/include -MMD -MP -c $< -o $@

build/gx_render_gl.o: ../engine/src/gpu/gx_render_gl.cpp | build
	$(CXX) $(FLAGS) -isystem $(DEVKITPRO)/portlibs/switch/include -MMD -MP -c $< -o $@

graphics-test.elf: build/graphics_test.o build/switch_egl_window.o
	$(CXX) $(LDFLAGS) -L$(DEVKITPRO)/portlibs/switch/lib $^ -lEGL -lGLESv2 -lglapi -ldrm_nouveau -lnx -o $@

graphics-test.nacp:
	$(DEVKITPRO)/tools/bin/nacptool --create "Graphics diagnostic" "WondersBeyondRecomp" "0.1.0" $@

graphics-test.nro: graphics-test.elf graphics-test.nacp
	$(DEVKITPRO)/tools/bin/elf2nro $< $@ --nacp=graphics-test.nacp

clean:
	rm -f build/main.o build/fiber.o build/main.d build/fiber.d build/graphics_test.o build/graphics_test.d build/switch_egl_window.o build/switch_egl_window.d build/graphics_shaders.h build/gx_render_gl.o build/gx_render_gl.d $(TARGET).elf $(TARGET).nacp $(TARGET).nro graphics-test.elf graphics-test.nacp graphics-test.nro

-include build/main.d build/fiber.d build/graphics_test.d build/switch_egl_window.d build/gx_render_gl.d
