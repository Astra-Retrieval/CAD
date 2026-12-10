# libFuzzer harnesses for every parser that touches untrusted bytes in M0 and M1.
# Build with the "fuzz" preset (Clang, ASan + UBSan). CI runs each harness for
# a bounded time; any crash, leak, or undefined behaviour fails the stage.
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "The fuzz harnesses need Clang (libFuzzer).")
endif()

function(astra_fuzzer name)
  add_executable(${name} ${ARGN})
  target_link_libraries(${name} PRIVATE astra_options astra_broker)
  target_compile_options(${name} PRIVATE -fsanitize=fuzzer)
  target_link_options(${name} PRIVATE -fsanitize=fuzzer)
endfunction()

astra_fuzzer(session_fuzz session_fuzz.cpp)
astra_fuzzer(mesh_decode_fuzz mesh_decode_fuzz.cpp)
astra_fuzzer(http_fuzz http_fuzz.cpp)
astra_fuzzer(value_json_fuzz value_json_fuzz.cpp)
astra_fuzzer(command_fuzz command_fuzz.cpp)
astra_fuzzer(container_fuzz container_fuzz.cpp)
astra_fuzzer(payload_fuzz payload_fuzz.cpp)
