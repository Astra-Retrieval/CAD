# Astra triplet: everything static except LGPL libraries, which must be
# dynamically linked and user-replaceable (THIRD_PARTY_LICENSES.md section 3).
set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Linux)
set(VCPKG_BUILD_TYPE release)
if(PORT STREQUAL "opencascade")
  set(VCPKG_LIBRARY_LINKAGE dynamic)
endif()
