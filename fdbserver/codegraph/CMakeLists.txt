fdb_find_sources(FDBSERVER_CODEGRAPH_SRCS)

add_flow_target(STATIC_LIBRARY NAME fdbserver_codegraph SRCS ${FDBSERVER_CODEGRAPH_SRCS})
add_fdbserver_link_test(fdbserver_codegraphlinktest
  fdbserver_codegraph
  fdbserver_core)

configure_fdbserver_common_includes(fdbserver_codegraph)
target_include_directories(fdbserver_codegraph
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE
    # The generated kernels include their own headers by bare name.
    ${CMAKE_CURRENT_SOURCE_DIR}/include/fdbserver/codegraph)
target_link_libraries(fdbserver_codegraph PRIVATE fdbserver_core)
