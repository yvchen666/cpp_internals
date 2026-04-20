CXX = g++-10
CXXFLAGS = -O2 -g -masm=intel

all: example example_O0.s example_O2.s example_O3.s example.i

# Preserve all intermediate files
example: example.cpp
	$(CXX) -save-temps $(CXXFLAGS) $< -o $@

# Preprocess only
example.i: example.cpp
	$(CXX) -E $< -o $@

# Compile to assembly at different optimization levels
example_O0.s: example.cpp
	$(CXX) -O0 -S -masm=intel $< -o $@

example_O2.s: example.cpp
	$(CXX) -O2 -S -masm=intel $< -o $@

example_O3.s: example.cpp
	$(CXX) -O3 -S -masm=intel $< -o $@

# Show pipeline steps visually
pipeline: example.cpp
	@echo "=== Step 1: Preprocess ==="
	$(CXX) -E $< -o example.i
	@wc -l example.i
	@echo ""
	@echo "=== Step 2: Compile to ASM ==="
	$(CXX) -S -masm=intel -O2 $< -o example.s
	@wc -l example.s
	@echo ""
	@echo "=== Step 3: Assemble ==="
	$(CXX) -c example.s -o example.o
	@ls -la example.o
	@echo ""
	@echo "=== Step 4: Link ==="
	$(CXX) example.o -o example
	@ls -la example
	@echo ""
	@echo "=== Final: ELF sections ==="
	objdump -h example | grep -E "Idx|\.text|\.data|\.bss|\.rodata"

diff: example_O0.s example_O2.s
	@echo "=== O0 vs O2 assembly diff for main() ==="
	diff <(grep -A 30 "^main:" example_O0.s) <(grep -A 30 "^main:" example_O2.s) || true

clean:
	rm -f example example.i example.s example.o example_O*.s

.PHONY: all pipeline diff clean
