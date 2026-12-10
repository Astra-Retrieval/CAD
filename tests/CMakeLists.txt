include(GoogleTest)

function(astra_test name)
  add_executable(${name} ${ARGN})
  target_link_libraries(${name} PRIVATE astra_options astra_broker GTest::gtest GTest::gtest_main)
  gtest_discover_tests(${name} DISCOVERY_TIMEOUT 60)
endfunction()

astra_test(base_test unit/base_test.cpp)
astra_test(geom_golden_test unit/geom_golden_test.cpp)
astra_test(mesh_codec_test unit/mesh_codec_test.cpp)
astra_test(session_test unit/session_test.cpp)
astra_test(http_test unit/http_test.cpp)
astra_test(doc_value_test unit/doc_value_test.cpp)
astra_test(doc_document_test unit/doc_document_test.cpp)
astra_test(doc_command_test unit/doc_command_test.cpp)
astra_test(crypto_test unit/crypto_test.cpp)
astra_test(format_test unit/format_test.cpp)
target_compile_definitions(format_test PRIVATE ASTRA_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")

# Compile-fail tests: the control must build as part of the normal build; each
# mutation variant is built on demand by ctest and must fail to compile with
# an error about constness (not for any other reason).
add_library(view_is_read_only_control OBJECT compile_fail/view_is_read_only.cpp)
target_link_libraries(view_is_read_only_control PRIVATE astra_options astra_doc)
foreach(variant REVISION OBJECT STATE FOUND)
  add_library(view_mutation_${variant} OBJECT EXCLUDE_FROM_ALL compile_fail/view_is_read_only.cpp)
  target_link_libraries(view_mutation_${variant} PRIVATE astra_options astra_doc)
  target_compile_definitions(view_mutation_${variant} PRIVATE ASTRA_TRY_TO_MUTATE_${variant})
  add_test(NAME CompileFail.DocumentViewIsReadOnly.${variant}
    COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target view_mutation_${variant})
  set_tests_properties(CompileFail.DocumentViewIsReadOnly.${variant} PROPERTIES
    PASS_REGULAR_EXPRESSION "returns a const value|not marked const|read-only|discards qualifiers" RESOURCE_LOCK compile_fail_build)
endforeach()

# Cross-language fixture: generator tool and the drift check.
add_executable(astra_make_fixtures tools/make_fixtures.cpp)
target_link_libraries(astra_make_fixtures PRIVATE astra_options astra_broker)
astra_test(fixture_test unit/fixture_test.cpp)
target_include_directories(fixture_test PRIVATE tools)
target_compile_definitions(fixture_test PRIVATE ASTRA_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
