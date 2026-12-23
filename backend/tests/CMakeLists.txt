include("${catch2_SOURCE_DIR}/extras/Catch.cmake")

option(BUILD_UNIT_TESTS "Build unit tests" ON)
option(BUILD_INTEGRATION_TESTS "Build integration tests" OFF)

if(BUILD_UNIT_TESTS)
    add_subdirectory(unit)
endif()

if(BUILD_INTEGRATION_TESTS)
    add_subdirectory(integration)
endif()
