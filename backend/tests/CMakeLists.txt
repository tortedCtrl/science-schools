add_executable(query_service_tests query_service_tests.cpp)
target_link_libraries(query_service_tests PRIVATE
    backend_core
    Catch2::Catch2WithMain
    nlohmann_json::nlohmann_json
)
include("${catch2_SOURCE_DIR}/extras/Catch.cmake")
catch_discover_tests(query_service_tests)

add_executable(openalex_parser_tests openalex_parser_tests.cpp)
target_link_libraries(openalex_parser_tests PRIVATE
    backend_core
    Catch2::Catch2WithMain
    nlohmann_json::nlohmann_json
)
catch_discover_tests(openalex_parser_tests TEST_PREFIX "parser: ")

add_executable(ingest_service_tests ingest_service_tests.cpp)
target_link_libraries(ingest_service_tests PRIVATE
    backend_core
    Catch2::Catch2WithMain
)
catch_discover_tests(ingest_service_tests TEST_PREFIX "ingest: ")

add_executable(community_topic_aggregator_tests community_topic_aggregator_tests.cpp)
target_link_libraries(community_topic_aggregator_tests PRIVATE
    backend_core
    Catch2::Catch2WithMain
)
catch_discover_tests(community_topic_aggregator_tests)

add_executable(algorithm_comparison_tests algorithm_comparison_tests.cpp)
target_link_libraries(algorithm_comparison_tests PRIVATE
    backend_core
    Catch2::Catch2WithMain
)
catch_discover_tests(algorithm_comparison_tests
    TEST_PREFIX "algorithm: "
    ADD_TAGS_AS_LABELS
)
