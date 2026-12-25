.PHONY: all release debug test sanitizers clean

BUILD_DIR ?= build

all: release

release:
	cmake -S . -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=Release
	cmake --build $(BUILD_DIR) --parallel

debug:
	cmake -S . -B $(BUILD_DIR)-debug -DCMAKE_BUILD_TYPE=Debug
	cmake --build $(BUILD_DIR)-debug --parallel

test: release
	ctest --test-dir $(BUILD_DIR) --output-on-failure

sanitizers:
	cmake -S . -B $(BUILD_DIR)-asan -DCMAKE_BUILD_TYPE=Debug -DDRAGON_ENABLE_SANITIZERS=ON
	cmake --build $(BUILD_DIR)-asan --parallel
	ctest --test-dir $(BUILD_DIR)-asan --output-on-failure

clean:
	rm -rf $(BUILD_DIR) $(BUILD_DIR)-debug $(BUILD_DIR)-asan dragon src/*.o
