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

# Cross-language fixture: generator tool and the drift check.
add_executable(astra_make_fixtures tools/make_fixtures.cpp)
target_link_libraries(astra_make_fixtures PRIVATE astra_options astra_broker)
astra_test(fixture_test unit/fixture_test.cpp)
target_include_directories(fixture_test PRIVATE tools)
target_compile_definitions(fixture_test PRIVATE ASTRA_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
