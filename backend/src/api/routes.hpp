#pragma once

#include <httplib.h>

#include "common/config.hpp"
#include "service/query_service.hpp"
#include "service/ai/ai_service.hpp"

namespace schools::api {

// Registers API endpoints using query, AI, and runtime configuration services.
void RegisterRoutes(httplib::Server& server, service::QueryService& query,
                    service::AIService& ai,const Config& config);

}  // namespace schools::api
