cmake_minimum_required(VERSION 3.21)

set(BOREALIS_LIBRARY ${CMAKE_CURRENT_SOURCE_DIR}/third_party/borealis/library)
set(USBHSFS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/libusbhsfs)

set(PLATFORM_SWITCH ON CACHE BOOL "" FORCE)
set(USE_DEKO3D ON CACHE BOOL "" FORCE)
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif ()

include(${BOREALIS_LIBRARY}/cmake/commonOption.cmake)
include(${BOREALIS_LIBRARY}/cmake/toolchain.cmake) # project()'ten önce olmalı

project(toplu-yukleyici VERSION 0.10.0 LANGUAGES C CXX ASM)

add_subdirectory(${BOREALIS_LIBRARY} borealis)
# Yazı dokusu 512'den başlayıp her dolduğunda büyür ve bütün harfler yeniden çizilirdi: gezinirken takılma.
target_compile_definitions(borealis PRIVATE NVG_INIT_FONTIMAGE_SIZE=2048)
include(cmake/zstd.cmake)

set(APP_SOURCES
    main.cpp
    core/container.cpp
    core/file_name.cpp
    core/game_list.cpp
    core/game_view.cpp
    core/installed.cpp
    core/library.cpp
    core/listing.cpp
    core/matching.cpp
    core/ncz.cpp
    core/patch.cpp
    core/plan.cpp
    core/title.cpp
    install/content_meta.cpp
    install/copy.cpp
    install/forward_reader.cpp
    install/installer.cpp
    install/package_receiver.cpp
    install/ncz_decoder.cpp
    install/queue.cpp
    install/removal.cpp
    mtp/dataset.cpp
    mtp/responder.cpp
    platform/alert.cpp
    platform/crash_guard.cpp
    platform/crash_report.cpp
    platform/directory_reader.cpp
    platform/file_ops.cpp
    platform/installed_games.cpp
    platform/keyboard.cpp
    platform/ncm_target.cpp
    platform/package_reader.cpp
    platform/patch_copy.cpp
    platform/queue_file.cpp
    platform/scanner.cpp
    platform/storage_space.cpp
    platform/text_file.cpp
    platform/title_names.cpp
    platform/title_records.cpp
    platform/usb_device.cpp
    platform/usb_monitor.cpp
    shortcut/installer.cpp
    shortcut/package_builder.cpp
    ui/app_state.cpp
    ui/busy_activity.cpp
    ui/error_text.cpp
    ui/files_activity.cpp
    ui/frame.cpp
    ui/game_activity.cpp
    ui/game_text.cpp
    ui/home_activity.cpp
    ui/install_activity.cpp
    ui/install_text.cpp
    ui/installed_activity.cpp
    ui/library_activity.cpp
    ui/list_activity.cpp
    ui/list_save.cpp
    ui/lists_activity.cpp
    ui/logo.cpp
    ui/match_activity.cpp
    ui/patch_flow.cpp
    ui/patches_activity.cpp
    ui/pc_link_activity.cpp
    ui/queue_activity.cpp
    ui/scan_activity.cpp
    ui/settings_activity.cpp
    ui/summary_activity.cpp
    ui/theme.cpp)
add_executable(toplu-yukleyici
    ${APP_SOURCES}
    # romfs, ekran, ağ ve sistem ayarı servislerini açıp kapatır
    ${BOREALIS_LIBRARY}/lib/platforms/switch/switch_wrapper.c)

set_target_properties(toplu-yukleyici PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
target_compile_definitions(toplu-yukleyici PRIVATE APP_VERSION="${PROJECT_VERSION}")
# Logo .incbin ile koda girer; resim değişince yeniden derlensin.
file(GLOB LOGO_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/logo/*.png)
set_source_files_properties(ui/logo.cpp PROPERTIES OBJECT_DEPENDS "${LOGO_FILES}"
    COMPILE_DEFINITIONS LOGO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/logo")
target_include_directories(toplu-yukleyici PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(toplu-yukleyici SYSTEM PRIVATE ${USBHSFS_DIR}/include)
target_link_options(toplu-yukleyici PRIVATE -Wl,-wrap,diagAbortWithResult) # platform/crash_guard.cpp
target_link_libraries(toplu-yukleyici PRIVATE borealis zstd-decoder ${USBHSFS_DIR}/lib/libusbhsfs.a z nx)
set_source_files_properties(${APP_SOURCES} PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra")

# Ana ekran kısayolunun yükleyicisi: ayrı küçük program, .nro'nun içine konur.
find_program(NX_ELF2NSO_EXE NAMES elf2nso HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
find_program(NX_NPDMTOOL_EXE NAMES npdmtool HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
set(LOADER ${CMAKE_CURRENT_SOURCE_DIR}/shortcut/loader)
add_executable(shortcut-loader ${LOADER}/main.c ${LOADER}/trampoline.s)
set_target_properties(shortcut-loader PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
target_link_libraries(shortcut-loader PRIVATE nx)
target_link_options(shortcut-loader PRIVATE -Wl,-wrap,exit)

# romfs: kendi kaynaklarımız + borealis'in simgeleri + deko3d shader'ları
set(ROMFS ${CMAKE_BINARY_DIR}/romfs)
set(BRLS_RES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/borealis/resources)
gen_dksh("${ROMFS}/shaders")
file(GLOB_RECURSE APP_RES CONFIGURE_DEPENDS resources/*)

set(NRO ${CMAKE_BINARY_DIR}/toplu-yukleyici.nro)
nx_generate_nacp(OUTPUT app.nacp NAME "HeyKur" AUTHOR "heyaliriza" VERSION "${PROJECT_VERSION}")
set(ICON ${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.jpg)
add_custom_command(OUTPUT ${NRO}
    # Silinen kaynaklar eski derlemeden kalmasın
    COMMAND ${CMAKE_COMMAND} -E rm -rf ${ROMFS}/xml ${ROMFS}/i18n
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/resources ${ROMFS}
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${BRLS_RES}/img/sys ${ROMFS}/img/sys
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${BRLS_RES}/material ${ROMFS}/material
    COMMAND ${CMAKE_COMMAND} -E make_directory ${ROMFS}/shortcut
    COMMAND ${NX_ELF2NSO_EXE} $<TARGET_FILE:shortcut-loader> ${ROMFS}/shortcut/main
    COMMAND ${NX_NPDMTOOL_EXE} ${LOADER}/loader.json ${ROMFS}/shortcut/main.npdm
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_BINARY_DIR}/app.nacp ${ROMFS}/shortcut/control.nacp
    COMMAND ${CMAKE_COMMAND} -E copy ${ICON} ${ROMFS}/shortcut/icon.jpg
    COMMAND ${NX_ELF2NRO_EXE} $<TARGET_FILE:toplu-yukleyici> ${NRO}
        --icon=${ICON} --nacp=${CMAKE_BINARY_DIR}/app.nacp --romfsdir=${ROMFS}
    DEPENDS toplu-yukleyici shortcut-loader ${LOADER}/loader.json ${ICON} ${CMAKE_BINARY_DIR}/app.nacp ${APP_RES}
    VERBATIM)
add_custom_target(nro ALL DEPENDS ${NRO})
