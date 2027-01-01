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

target_link_libraries(i2c.library PRIVATE gcc)
target_compile_definitions(i2c.library PRIVATE __USE_INLINE__ __NOGLOBALIFACE__)
target_compile_options(i2c.library PRIVATE -O2 -ffreestanding -fno-common -fno-pic -msdata=none
    -fno-unwind-tables -fno-asynchronous-unwind-tables -Wall -Wextra -Werror -Wno-unused-parameter)
target_link_options(i2c.library PRIVATE -Wl,--emit-relocs,-e,doNotExecute)
install(TARGETS i2c.library RUNTIME DESTINATION Libs)
