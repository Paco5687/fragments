# Builds the DSP laboratory for ONE engine or effect.  Run through scripts/lab.sh.
#   make -f tests/lab/Makefile LAB_KIND=ENGINE|EFFECT LAB_CLASS=Name LAB_HEADER=audio/x.h LAB_SRC="src/audio/x.cpp" [LAB_DEFS="-DLAB_DEF_A=0.3 ..."]
# Objects are kept, so an edit to the engine's .cpp only recompiles that file.
CXX ?= g++
ifeq ($(shell uname -m),armv7l)
ARCH_FLAGS ?= -mcpu=cortex-a8 -mfpu=neon -mfloat-abi=hard
endif
CXXFLAGS := -std=c++11 -fno-exceptions -fno-rtti -O2 -g -Wall -Wextra $(ARCH_FLAGS) -Isrc -MMD -MP

LAB_KIND ?= ENGINE
LAB_DEFS ?=
COMMON_OBJS := build/lab/tables.o build/lab/scale.o
SRC_OBJS := $(patsubst %.cpp,build/lab/%.o,$(LAB_SRC))

lab: build/lab/lab.o $(SRC_OBJS) $(COMMON_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ -lm

# lab.cpp includes the engine's header and the class name: it depends on the
# build configuration as well as on its includes.
build/lab/lab.o: tests/lab/lab.cpp build/lab/config.stamp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -DLAB_$(LAB_KIND)=$(LAB_CLASS) '-DLAB_HEADER="$(LAB_HEADER)"' $(LAB_DEFS) -c -o $@ $<

build/lab/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

build/lab/tables.o: src/audio/tables.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

build/lab/scale.o: src/core/scale.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

-include $(wildcard build/lab/*.d build/lab/src/*/*.d build/lab/src/*/*/*.d)

.PHONY: lab
