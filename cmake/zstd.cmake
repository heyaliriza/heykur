# NSZ/XCZ açmak için zstd'nin yalnız açma bölümü.
set(ZSTD_LIB ${CMAKE_CURRENT_LIST_DIR}/../third_party/zstd/lib)
file(GLOB ZSTD_SOURCES ${ZSTD_LIB}/common/*.c ${ZSTD_LIB}/decompress/*.c)
add_library(zstd-decoder STATIC ${ZSTD_SOURCES})
target_compile_definitions(zstd-decoder PRIVATE ZSTD_DISABLE_ASM=1)
target_compile_options(zstd-decoder PRIVATE -O3)
target_include_directories(zstd-decoder SYSTEM PUBLIC ${ZSTD_LIB})
