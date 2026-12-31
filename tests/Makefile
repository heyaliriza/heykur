# run.sh buradan derler; yalnız değişen dosyalar yeniden derlenir.
OUT := build/tests
CXX ?= clang++
CC ?= clang
SOURCES := $(wildcard core/*.cpp install/*.cpp mtp/*.cpp tests/test_*.cpp) shortcut/package_builder.cpp platform/directory_reader.cpp \
    platform/crash_report.cpp platform/file_ops.cpp platform/package_reader.cpp platform/patch_copy.cpp platform/queue_file.cpp platform/scanner.cpp platform/text_file.cpp platform/title_names.cpp
# Testler kendi NSZ'lerini üretir; sıkıştırma da gerekir.
ZSTD := $(wildcard third_party/zstd/lib/common/*.c third_party/zstd/lib/compress/*.c third_party/zstd/lib/decompress/*.c)
OBJECTS := $(SOURCES:%.cpp=$(OUT)/obj/%.o) $(ZSTD:third_party/%.c=$(OUT)/obj/%.o)
SANITIZE := -fsanitize=address,undefined

$(OUT)/core_tests: $(OBJECTS)
	$(CXX) $(SANITIZE) $^ -lz -o $@
$(OUT)/obj/%.o: %.cpp tests/Makefile
	@mkdir -p $(@D)
	$(CXX) -std=c++20 -Wall -Wextra -Wno-missing-field-initializers -Werror -g -O1 $(SANITIZE) -MMD -MP -I. -isystem third_party/borealis/library/include \
	    -isystem third_party/zstd/lib -c $< -o $@
$(OUT)/obj/zstd/%.o: third_party/zstd/%.c
	@mkdir -p $(@D)
	$(CC) -O2 -DZSTD_DISABLE_ASM=1 -c $< -o $@
-include $(SOURCES:%.cpp=$(OUT)/obj/%.d)
