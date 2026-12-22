foreach(kind IN ITEMS SHARED STATIC)
    string(TOLOWER "${kind}" name)
    set(target vgm_player_${name})
    add_library(${target} ${kind} src/player/player.cpp)
    add_library(libvgmplay::${name} ALIAS ${target})
    target_include_directories(${target} PUBLIC "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>"
                                                "$<INSTALL_INTERFACE:include>")
    target_link_libraries(${target} PRIVATE vgm_engine)
    set_target_properties(${target} PROPERTIES EXPORT_NAME ${name})
endforeach()
set_target_properties(vgm_player_static PROPERTIES OUTPUT_NAME vgmplay_static)
set_target_properties(vgm_player_shared PROPERTIES OUTPUT_NAME vgmplay SOVERSION 1
    RUNTIME_OUTPUT_DIRECTORY "$<1:${PROJECT_BINARY_DIR}/bin>")
target_compile_definitions(vgm_player_shared PRIVATE VGM_PLAYER_EXPORTS)
if(APPLE)
    target_link_options(vgm_player_shared PRIVATE "LINKER:-exported_symbol,_vgm_get_player_api")
elseif(UNIX)
    file(CONFIGURE OUTPUT player.map CONTENT "{ global: vgm_get_player_api; local: *; };")
    target_link_options(vgm_player_shared PRIVATE "LINKER:--version-script=${PROJECT_BINARY_DIR}/player.map")
    set_property(TARGET vgm_player_shared APPEND PROPERTY LINK_DEPENDS "${PROJECT_BINARY_DIR}/player.map")
endif()

install(FILES include/vgm/player.h include/vgm/player.hpp DESTINATION include/vgm)
install(TARGETS vgm_player_shared vgm_player_static vgm_engine vgm_format vgm_samplerate vgm_zlib
    EXPORT libvgmplay RUNTIME DESTINATION bin LIBRARY DESTINATION lib ARCHIVE DESTINATION lib)
set(player_version_file "${PROJECT_BINARY_DIR}/libvgmplayConfigVersion.cmake")
if(VGM_PRERELEASE)
    file(CONFIGURE OUTPUT "${player_version_file}" CONTENT [=[
set(PACKAGE_VERSION "@VGM_PRODUCT_VERSION@")
set(PACKAGE_VERSION_COMPATIBLE FALSE)
set(PACKAGE_VERSION_EXACT FALSE)
]=] @ONLY)
else()
    write_basic_package_version_file("${player_version_file}"
        VERSION "${PROJECT_VERSION}" COMPATIBILITY SameMajorVersion)
endif()
install(FILES "${player_version_file}" DESTINATION lib/cmake/libvgmplay)
install(EXPORT libvgmplay FILE libvgmplayConfig.cmake NAMESPACE libvgmplay::
    DESTINATION lib/cmake/libvgmplay)
