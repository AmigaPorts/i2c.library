# SPDX-License-Identifier: MPL-2.0
if(NOT TARGET devicetree)
    find_path(I2C_TREE_SDK inline4/devicetree.h REQUIRED)
    add_library(devicetree INTERFACE)
    target_include_directories(devicetree INTERFACE "${I2C_TREE_SDK}")
endif()
if(NOT TARGET pcie)
    find_path(I2C_PCI_SDK inline4/pcie.h REQUIRED)
    add_library(pcie INTERFACE)
    target_include_directories(pcie INTERFACE "${I2C_PCI_SDK}")
endif()

add_executable(i2c.library resident.c ../controller.c ../designware.c ../devicetree_address.c ../acpi_i2c.c
    ../lib_functions/alloc_i2c.c ../lib_functions/free_i2c.c ../lib_functions/init_i2c.c
    ../lib_functions/get_i2c_opponent.c ../lib_functions/set_i2c_delay.c ../lib_functions/i2c_err_text.c
    ../lib_functions/send_i2c.c ../lib_functions/receive_i2c.c)
target_include_directories(i2c.library PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(i2c.library PRIVATE i2c devicetree pcie gcc)
target_compile_definitions(i2c.library PRIVATE
    __USE_INLINE__ __NOGLOBALIFACE__ LIBRARY_NAME="i2c.library" VERSION_STRING="${VERSTRING}"
    LIBRARY_VERSION=${PROJECT_VERSION_MAJOR} LIBRARY_REVISION=${PROJECT_VERSION_MINOR})
target_compile_options(i2c.library PRIVATE -O2 -ffreestanding -fno-common -fno-pic -msdata=none
    -fno-unwind-tables -fno-asynchronous-unwind-tables -Wall -Wextra -Werror -Wno-unused-parameter)
target_link_options(i2c.library PRIVATE -nostdlib -nostartfiles -Wl,--emit-relocs,-e,doNotExecute)
install(TARGETS i2c.library RUNTIME DESTINATION Libs)
install(FILES "${PROJECT_SOURCE_DIR}/sfd/i2c_lib.sfd" DESTINATION Developer/sfd)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/include/interfaces" "${PROJECT_SOURCE_DIR}/include/libraries"
    DESTINATION Developer/include)
