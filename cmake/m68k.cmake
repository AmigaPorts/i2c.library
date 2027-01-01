if(NOT TARGET devicetree)
    add_subdirectory(devicetree.resource EXCLUDE_FROM_ALL)
endif()

if(NOT TARGET pcie)
    include(FetchContent)
    FetchContent_Declare(i2c_pcie
        GIT_REPOSITORY https://github.com/AmigaPorts/pcie.library.git
        GIT_TAG 7936f2a2a4a8e37eb648fff1921afd20fdb74929
    )
    FetchContent_GetProperties(i2c_pcie)
    if(NOT i2c_pcie_POPULATED)
        FetchContent_Populate(i2c_pcie)
        add_subdirectory("${i2c_pcie_SOURCE_DIR}" "${i2c_pcie_BINARY_DIR}" EXCLUDE_FROM_ALL)
    endif()
endif()

target_sources(i2c.library PRIVATE src/lib_functions/bring_back_i2c.c src/lib_functions/shutdown_i2c.c src/end.c)
target_compile_definitions(i2c.library PRIVATE LIBRARY_PRIORITY=0)
target_link_options(i2c.library PRIVATE -ffreestanding -s -Wl,-e,__start)
target_compile_options(i2c.library PRIVATE -Os -m68040 -fomit-frame-pointer)
target_link_libraries(i2c.library PRIVATE amiga)
install(PROGRAMS ${CMAKE_CURRENT_BINARY_DIR}/i2c.library DESTINATION I2C/)
