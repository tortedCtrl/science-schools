add_test(NAME neo4j_smoke COMMAND backend_server --test-neo4j)
set_tests_properties(neo4j_smoke PROPERTIES LABELS "integration"
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../..")
