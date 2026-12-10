# Astra triplet for Windows. See x64-linux-astra.cmake.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_BUILD_TYPE release)
if(PORT STREQUAL "opencascade")
  set(VCPKG_LIBRARY_LINKAGE dynamic)
endif()
