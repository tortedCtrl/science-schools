add_executable(postgres_repository_tests postgres_repository_tests.cpp)
target_link_libraries(postgres_repository_tests PRIVATE
    backend_core
    Catch2::Catch2WithMain
    ZLIB::ZLIB
)
catch_discover_tests(postgres_repository_tests
    TEST_PREFIX "postgres: "
    PROPERTIES LABELS "integration"
)
