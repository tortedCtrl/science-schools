#pragma once

#include <httplib.h>

#include "common/config.hpp"
#include "service/query_service.hpp"

namespace schools::api {

// Registers the endpoints expected by the existing frontend. The handler code
// only maps HTTP to QueryService; SQL and JSON construction live below it.
void RegisterRoutes(httplib::Server& server, service::QueryService& query,
                    const Config& config);

}  // namespace schools::api
