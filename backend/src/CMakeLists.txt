add_library(backend_core STATIC)

target_sources(
    backend_core
    PRIVATE
    graph_engine/neighborhood_bfs.cpp
    service/community_topic_aggregator.cpp
    api/routes.cpp
    common/config.cpp
    common/rate_limiter.cpp
    common/url.cpp
    graph_engine/leiden_wrapper.cpp
    graph_engine/graphchi_wrapper.cpp
    openalex/client.cpp
    openalex/parser.cpp
    openalex/snapshot_manifest.cpp
    openalex/snapshot_reader.cpp
    repository/author_repository.cpp
    repository/article_search_repository.cpp
    repository/community_repository.cpp
    repository/community_write.cpp
    repository/database.cpp
    repository/graph_repository.cpp
    repository/graphchi_job.cpp
    repository/ingest_repository.cpp
    repository/schema.cpp
    service/ingest_service.cpp
    service/openalex_ingest_source.cpp
    service/query_service.cpp
    graph_engine/bigclam_wrapper.cpp
    service/ai/ai_service.cpp
    service/ai/providers/gigachat/gigachat_token_provider.cpp
    service/ai/providers/gigachat/gigachat_provider.cpp
    service/ai/ai_provider_factory.cpp    
)

target_include_directories(
    backend_core
    PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(
    backend_core
    PUBLIC
        fmt::fmt
        spdlog::spdlog
        SOCI::SOCI
        httplib::httplib
        anyanylib

    PRIVATE
        CURL::libcurl
        ZLIB::ZLIB
        nlohmann_json::nlohmann_json
        gve_leiden
        snap_bigclam_bridge
)

add_dependencies(backend_core graphchi_worker)
set_source_files_properties(graph_engine/graphchi_wrapper.cpp PROPERTIES
    COMPILE_DEFINITIONS "GRAPHCHI_WORKER_PATH=\"$<TARGET_FILE:graphchi_worker>\"")
