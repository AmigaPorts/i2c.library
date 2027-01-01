cmake_minimum_required(VERSION 3.14.0)
project(i2c VERSION 41.0.0) # Compat version with i2clib40 from aminet

include(cmake/verstring.cmake)
include(cmake/CPM-init.cmake)
get_verstring(VERSTRING)

if(AMIGAOS4)
    # The classic I2C_Base name would produce I2C_IFace instead of I2CIFace.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS sfd/i2c_lib.sfd)
    file(READ sfd/i2c_lib.sfd interface)
    string(REPLACE "==base _I2C_Base" "==base _I2CBase" interface "${interface}")
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/i2c_lib.sfd" CONTENT "${interface}")
    file(RELATIVE_PATH sdk "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/i2c_lib.sfd")
    sfdc("${sdk}")
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/i2c_lib.sfd" DESTINATION Developer/sfd)
else()
    sfdc(sfd/i2c_lib.sfd)
    install(FILES sfd/i2c_lib.sfd DESTINATION Developer/sfd)
endif()
target_include_directories(i2c INTERFACE "${PROJECT_SOURCE_DIR}/include")

add_executable(i2c.library)
if(AMIGAOS4)
    target_sources(i2c.library PRIVATE src/os4/resident.c)
    set_target_properties(i2c.library PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/src/os4")
else()
    target_sources(i2c.library PRIVATE src/main.c src/gpio.c src/bsc.c)
endif()

target_sources(i2c.library PRIVATE
    src/controller.c
    src/designware.c
    src/acpi_i2c.c
    src/devicetree_address.c
    src/lib_functions/alloc_i2c.c
    src/lib_functions/free_i2c.c
    src/lib_functions/get_i2c_opponent.c
    src/lib_functions/i2c_err_text.c
    src/lib_functions/init_i2c.c
    src/lib_functions/receive_i2c.c
    src/lib_functions/send_i2c.c
    src/lib_functions/set_i2c_delay.c
)
target_link_libraries(i2c.library PRIVATE i2c devicetree pcie)
target_include_directories(i2c.library PRIVATE src)
target_compile_definitions(i2c.library PRIVATE
    VERSION_STRING="${VERSTRING}"
    LIBRARY_NAME="i2c.library"
    LIBRARY_VERSION=${PROJECT_VERSION_MAJOR}
    LIBRARY_REVISION=${PROJECT_VERSION_MINOR}
)
target_link_options(i2c.library PRIVATE -nostdlib -nostartfiles)

install(DIRECTORY include/libraries DESTINATION Developer/include)
install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/include/" DESTINATION Developer/include)

if(AMIGAOS4)
    include(cmake/os4.cmake)
else()
    include(cmake/m68k.cmake)
endif()
