# Module layering (ARCHITECTURE.md 2):
#   base <- crypto;  base <- geom <- doc <- format (also crypto) <- engine <- broker <- app
# Only astra_geom may see OCCT, and only privately.

# --- Generated protobuf code (not subject to our warning set) ---------------
set(ASTRA_PROTO_DIR ${PROJECT_SOURCE_DIR}/proto)
file(GLOB ASTRA_PROTO_FILES CONFIGURE_DEPENDS ${ASTRA_PROTO_DIR}/astra/cad/v1/*.proto)
add_library(astra_proto STATIC ${ASTRA_PROTO_FILES})
target_link_libraries(astra_proto PUBLIC protobuf::libprotobuf)
set(ASTRA_PROTO_OUT ${CMAKE_CURRENT_BINARY_DIR}/proto_gen)
file(MAKE_DIRECTORY ${ASTRA_PROTO_OUT})
protobuf_generate(TARGET astra_proto LANGUAGE cpp
  IMPORT_DIRS ${ASTRA_PROTO_DIR} PROTOC_OUT_DIR ${ASTRA_PROTO_OUT})
target_include_directories(astra_proto SYSTEM PUBLIC ${ASTRA_PROTO_OUT})

# --- base -------------------------------------------------------------------
add_library(astra_base STATIC base/secret.cpp base/log.cpp base/fs.cpp)
target_include_directories(astra_base PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(astra_base PRIVATE astra_options unofficial-sodium::sodium)

# --- geom: the kernel adapter. OCCT is a PRIVATE dependency. ---------------
add_library(astra_geom STATIC
  geom/occt/shape.cpp geom/occt/ops.cpp geom/occt/tessellate.cpp)
target_link_libraries(astra_geom PUBLIC astra_base PRIVATE astra_options
  TKernel TKMath TKG2d TKG3d TKGeomBase TKBRep TKGeomAlgo TKTopAlgo TKPrim TKMesh TKShHealing)
target_include_directories(astra_geom SYSTEM PRIVATE ${OpenCASCADE_INCLUDE_DIR})

# --- doc: document model, transactions, recompute, command pipeline --------
add_library(astra_doc STATIC
  doc/value.cpp doc/value_proto.cpp doc/document.cpp doc/builtin_types.cpp doc/command.cpp doc/serialize.cpp)
target_link_libraries(astra_doc PUBLIC astra_base astra_geom astra_proto
  PRIVATE astra_options nlohmann_json::nlohmann_json)

# --- crypto: libsodium wrappers and the key service -----------------------
add_library(astra_crypto STATIC crypto/crypto.cpp crypto/key_service.cpp)
target_link_libraries(astra_crypto PUBLIC astra_base PRIVATE astra_options unofficial-sodium::sodium)

# --- format: the encrypted native file and autosave ------------------------
add_library(astra_format STATIC
  format/container.cpp format/native_file.cpp format/migrations.cpp format/autosave.cpp)
target_link_libraries(astra_format PUBLIC astra_base astra_doc astra_crypto
  PRIVATE astra_options nlohmann_json::nlohmann_json zstd::libzstd)

# --- engine -----------------------------------------------------------------
add_library(astra_engine STATIC engine/mesh_codec.cpp engine/inprocess_engine.cpp)
target_link_libraries(astra_engine PUBLIC astra_base astra_geom astra_doc astra_format astra_proto
  PRIVATE astra_options zstd::libzstd)

# --- broker -----------------------------------------------------------------
add_library(astra_broker STATIC broker/session.cpp broker/http.cpp broker/server.cpp)
target_link_libraries(astra_broker PUBLIC astra_base astra_engine astra_proto
  PRIVATE astra_options Boost::asio Boost::beast OpenSSL::SSL OpenSSL::Crypto unofficial-sodium::sodium)
target_compile_definitions(astra_broker PRIVATE BOOST_ASIO_NO_DEPRECATED BOOST_BEAST_USE_STD_STRING_VIEW)

# --- the core binary --------------------------------------------------------
add_executable(astracad-core app/main.cpp)
target_link_libraries(astracad-core PRIVATE astra_options astra_broker)
# OCCT shared libraries are shipped next to the binary in ./lib and stay
# user-replaceable (THIRD_PARTY_LICENSES.md section 3).
if(APPLE)
  set_target_properties(astracad-core PROPERTIES INSTALL_RPATH "@executable_path/lib")
elseif(UNIX)
  set_target_properties(astracad-core PROPERTIES INSTALL_RPATH "$ORIGIN/lib")
endif()
install(TARGETS astracad-core RUNTIME DESTINATION .)
