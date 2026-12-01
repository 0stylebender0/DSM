#pragma once

#include "dsm.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <future>
#include <string>
#include <thread>
#include <vector>

namespace app_auto {
    // Sin nombres de region, se toma la mas pequena que quepa en lo que pide la app.
    // Las consultas van en paralelo: un par lento no debe agotar el plazo antes
    // de llegar al dueno de la region.
    inline DSMRegion attach(std::size_t required, std::string& error) {
        using Clock = std::chrono::steady_clock;
        const auto deadline = Clock::now() + std::chrono::seconds(5);
        const DSMNodeId self = DSM::get_local_node().id;

        struct Result {
            std::vector<DSMRegionInfo> regions;
            std::string error;
        };

        do {
            std::vector<std::future<Result>> pending;
            for (const auto& node : DSM::get_nodes()) {
                if (node.id == self) continue;
                pending.push_back(std::async(std::launch::async, [node]() {
                    Result result;
                    DSMThread guard;
                    if (!guard.valid()) {
                        result.error = DSM::last_error_message();
                        return result;
                    }
                    result.regions = DSM::get_remote_regions(node.id);
                    if (DSM::last_error() != DSMError::SUCCESS) {
                        result.error = DSM::last_error_message();
                        result.regions.clear();
                    }
                    return result;
                }));
            }

            std::vector<DSMRegionInfo> candidates;
            std::string last_error;
            for (auto& query : pending) {
                const Result result = query.get();
                if (!result.error.empty()) last_error = result.error;
                for (const auto& info : result.regions) {
                    if (info.size >= required) candidates.push_back(info);
                }
            }
            error = last_error;

            if (!candidates.empty()) {
                const auto best = std::min_element(candidates.begin(), candidates.end(),
                    [](const DSMRegionInfo& a, const DSMRegionInfo& b) {
                        return a.size != b.size ? a.size < b.size : a.id < b.id;
                    });
                auto region = DSM::attach_region(best->id, best->owner_id);
                if (region.valid()) return region;
                error = DSM::last_error_message();
            }
            if (Clock::now() >= deadline) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        } while (Clock::now() < deadline);

        if (error.empty()) error = "no hay regiones remotas donde adjuntar";
        return {};
    }
}
