include("${CMAKE_CURRENT_LIST_DIR}/CPM.cmake")
set(CPM_SOURCE_CACHE "${PROJECT_SOURCE_DIR}/external")
CPMUsePackageLock(package-lock.cmake)
CPMGetPackage(CMakeAmigaCommon)
