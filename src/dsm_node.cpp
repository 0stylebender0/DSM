#include "dsm_node.hpp"
#include "status_report.hpp"

#include <unistd.h>

#include <algorithm>
#include <utility>

DSMNode::DSMNode(MemoryManager& memory, NetworkManager& network, NodeId local_id,
                 uint64_t cache_pages)
    : memory_(memory), network_(network),
      pager_(memory, local_id, network.request_timeout_ms(), cache_pages) {
    network_.set_memory_handlers(
        [this](const MemoryAllocRequest& request, NodeId requester,
               RegionDescriptor& granted, std::string& error) {
            if (pager_.free_pages() < request.max_pages) reclaim_orphans();
            return pager_.host_region(request.max_pages, requester, request.creator_pid,
                                      granted, error);
        },
        [this](RegionId region_id, NodeId requester, std::string& error) {
            return pager_.free_hosted(region_id, requester, error);
        });
    pager_.set_page_releaser([this](NodeId owner_id, const PageData& data, std::string& error) {
        NodeInfo owner;
        if (!network_.find_node(owner_id, owner)) {
            error = "nodo dueno desconocido al liberar la pagina";
            return false;
        }
        return network_.release_page(owner, data, error);
    });
    pager_.set_peer_gone([this](NodeId id) {
        NodeInfo node;
        return !network_.find_node(id, node) || !network_.node_available(id);
    });
    network_.set_recovery_handler([this](NodeId id) { pager_.peer_recovered(id); });
    network_.set_page_release_handler([this](const PageData& data, NodeId sender, std::string& error) {
        return pager_.accept_page_release(data, sender, error);
    });
    pager_.set_page_invalidator(
        [this](NodeId target_id, const InvalidateMessage& request,
               PageData& writeback, std::string& error) {
            NodeInfo target;
            if (!network_.find_node(target_id, target)) {
                error = "nodo a invalidar desconocido: " + std::to_string(target_id);
                return false;
            }
            return network_.invalidate(target, request, writeback, error);
        });
    network_.set_invalidation_handler(
        [this](const InvalidateMessage& request, NodeId sender,
               PageData& writeback, std::string& error) {
            return pager_.invalidate_page(request, sender, writeback, error);
        });
    pager_.set_page_fetcher(
        [this](const RemotePageQuery& query, PageData& response, std::string& error) {
            NodeInfo owner;
            if (!network_.find_node(query.owner_id, owner)) {
                error = "nodo dueno desconocido: " + std::to_string(query.owner_id);
                return false;
            }
            PageRequest request;
            request.page_id = query.page_id;
            request.region_id = query.region_id;
            request.region_offset = query.region_offset;
            request.access_type = query.write ? 1 : 0;
            return network_.fetch_page(owner, request, response, error);
        });

    network_.set_page_request_handler(
        [this](const PageRequest& request, NodeId requester,
               PageData& response, std::string& error) {
            return pager_.serve_page_request(request, requester, response, error);
        });

    network_.set_region_info_handler(
        [this](RegionId region_id, RegionDescriptor& descriptor, std::string& error) {
            RegionInfo info;
            if (!pager_.region_info(region_id, info)) {
                error = "region desconocida: " + std::to_string(region_id);
                return false;
            }
            descriptor = info.descriptor;
            return true;
        });

    network_.set_region_list_handler(
        [this](std::vector<RegionDescriptor>& regions, std::string& error) {
            (void)error;
            regions.clear();
            for (const auto& info : pager_.region_snapshot()) {
                // La memoria prestada pertenece a los procesos de otro nodo.
                if (info.creator_node != 0 && info.creator_node != info.descriptor.owner_id) continue;
                regions.push_back(info.descriptor);
            }
            return true;
        });

    network_.set_status_handler(
        [this](uint8_t flags) {
            return status_report::sections(pager_, network_, memory_, flags);
        });
}

bool DSMNode::attach_region_from(NodeId owner_id, RegionId region_id,
                                 std::string& error) {
    NodeInfo owner;
    if (!network_.find_node(owner_id, owner)) {
        error = "nodo dueno desconocido: " + std::to_string(owner_id);
        return false;
    }
    RegionDescriptor descriptor;
    if (!network_.query_region(owner, region_id, descriptor, error)) {
        return false;
    }
    if (descriptor.owner_id != owner_id) {
        error = "REGION_INFO_RESPONSE con dueno inesperado";
        return false;
    }
    return pager_.attach_region(descriptor, error);
}

bool DSMNode::create_extents(uint64_t size, std::vector<RegionDescriptor>& extents,
                             std::string& error) {
    const uint64_t page_size = memory_.page_size();
    const uint64_t pages = size / page_size + (size % page_size != 0);
    if (pages > pager_.free_pages()) reclaim_orphans();
    if (pages <= pager_.free_pages()) {
        RegionId id = 0;
        RegionInfo info;
        if (!pager_.create_region(size, id, error) || !pager_.region_info(id, info)) return false;
        extents = {info.descriptor};
        return true;
    }

    const uint64_t local_pages = std::min(pages, pager_.free_pages());
    uint64_t missing = pages - local_pages;
    std::vector<RegionDescriptor> remote;
    std::vector<NodeInfo> peers;
    for (const auto& node : network_.active_nodes()) {
        if (node.id != network_.node_id()) peers.push_back(node);
    }
    // Cada ronda reparte lo pendiente por igual; se descarta a quien no concede.
    while (missing > 0 && !peers.empty()) {
        std::vector<NodeInfo> willing;
        for (std::size_t i = 0; i < peers.size() && missing > 0; ++i) {
            const uint64_t left = peers.size() - i;
            MemoryAllocRequest request;
            request.max_pages = missing / left + (missing % left != 0);
            request.creator_pid = static_cast<uint32_t>(getpid());
            RegionDescriptor granted;
            std::string why;
            if (!network_.alloc_memory(peers[i], request, granted, why)) {
                error = why;
                continue;
            }
            const uint64_t count = granted.size / page_size;
            if (count == 0) continue;
            remote.push_back(granted);
            missing -= count;
            if (count == request.max_pages) willing.push_back(peers[i]);
        }
        peers = std::move(willing);
    }
    if (missing > 0) {
        error = "memoria insuficiente en el cluster: faltan " + std::to_string(missing) +
                " paginas" + (error.empty() ? "" : " (" + error + ")");
    } else if (pager_.map_extents(local_pages, remote, extents, error)) {
        return true;
    }
    for (const auto& extent : remote) {
        std::string ignored;
        free_remote(extent, ignored);
    }
    return false;
}

bool DSMNode::free_remote(const RegionDescriptor& extent, std::string& error) {
    NodeInfo owner;
    // Si el dueno salio o cayo, su memoria ya no existe.
    if (!network_.find_node(extent.owner_id, owner) || !network_.node_available(owner.id)) return true;
    return network_.free_memory(owner, extent.region_id, error);
}

bool DSMNode::release(RegionId region_id, std::string& error) {
    RegionInfo info;
    if (!pager_.region_info(region_id, info)) {
        error = "region desconocida";
        return false;
    }
    const NodeId local = pager_.local_id();
    const bool borrowed = info.creator_node == local && info.descriptor.owner_id != local;
    const bool hosted = info.creator_node != 0 && info.creator_node != local;
    if (borrowed && !free_remote(info.descriptor, error)) return false;
    return pager_.release_region(region_id, error, borrowed || hosted);
}

// Un nodo que cayo no devolvio la memoria prestada. Solo se recupera cuando
// hace falta espacio, para no perder datos por un heartbeat tardio.
void DSMNode::reclaim_orphans() {
    for (const auto& info : pager_.region_snapshot()) {
        const NodeId creator = info.creator_node;
        if (creator == 0 || creator == pager_.local_id() ||
            info.descriptor.owner_id != pager_.local_id()) continue;
        NodeInfo node;
        if (network_.find_node(creator, node) && network_.node_available(creator)) continue;
        std::string ignored;
        pager_.free_hosted(info.descriptor.region_id, creator, ignored);
    }
}
