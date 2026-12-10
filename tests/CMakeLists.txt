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
