# Sanitizer triplet (address). Used only for the test dependencies listed in
# third_party/vcpkg/sanitizer; never for anything that ships.
include("${CMAKE_CURRENT_LIST_DIR}/x64-linux-astra.cmake")
# Match the compiler our sanitizer presets use, so one runtime is linked.
set(ENV{CC} clang)
set(ENV{CXX} clang++)
set(VCPKG_C_FLAGS "-fsanitize=address -fno-omit-frame-pointer")
set(VCPKG_CXX_FLAGS "-fsanitize=address -fno-omit-frame-pointer")
set(VCPKG_LINKER_FLAGS "-fsanitize=address")
