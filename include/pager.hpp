#pragma once

#include "memory_manager.hpp"
#include "page.hpp"
#include "protocol.hpp"
#include "statistics.hpp"

#include <semaphore.h>

#include <functional>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <memory>
#include <map>
#include <string>
#include <vector>

struct RemotePageQuery {
    PageId page_id = 0;
    RegionId region_id = 0;
    uint64_t region_offset = 0;
    NodeId owner_id = 0;
    bool write = false;
};

using PageFetcher =
    std::function<bool(const RemotePageQuery&, PageData&, std::string&)>;
using PageInvalidator = std::function<bool(
    NodeId, const InvalidateMessage&, PageData&, std::string&)>;
// true si el nodo salio o el heartbeat lo da por UNAVAILABLE.
using PeerGone = std::function<bool(NodeId)>;
using PageReleaser = std::function<bool(NodeId, const PageData&, std::string&)>;

class Pager {
public:
    // cache_pages limita las copias remotas residentes; 0 = max(16, aporte local).
    Pager(MemoryManager& memory, NodeId local_id, uint32_t timeout_ms = 5000,
          uint64_t cache_pages = 0);
    ~Pager();

    Pager(const Pager&) = delete;
    Pager& operator=(const Pager&) = delete;

    // Se configura antes de que el FaultWorker pueda atender un fallo remoto.
    void set_page_fetcher(PageFetcher fetcher);
    void set_page_invalidator(PageInvalidator invalidator);
    void set_page_releaser(PageReleaser releaser);
    void set_peer_gone(PeerGone check);

    bool create_region(uint64_t size, RegionId& region_id, std::string& error);
    bool attach_region(const RegionDescriptor& descriptor, std::string& error);
    // discard omite la red: el contenido y las copias ya no interesan.
    // skip no recibe INVALIDATE: es quien pidio liberar y descarta sus copias.
    bool release_region(RegionId region_id, std::string& error, bool discard = false, NodeId skip = 0);
    // Un nodo volvio: invalida las copias que no se le pudieron retirar.
    void peer_recovered(NodeId node);

    // Memoria distribuida. host_region concede hasta max_pages de este nodo a otro.
    bool host_region(uint64_t max_pages, NodeId creator, uint32_t creator_pid,
                     RegionDescriptor& out, std::string& error);
    bool free_hosted(RegionId region_id, NodeId creator, std::string& error);
    // Mapea en direcciones contiguas local_pages propias y luego los tramos remotos.
    bool map_extents(uint64_t local_pages, const std::vector<RegionDescriptor>& remote,
                     std::vector<RegionDescriptor>& extents, std::string& error);
    uint64_t owned_pages() const;
    uint64_t free_pages() const;
    bool accept_page_release(const PageData& data, NodeId sender, std::string& error);
    bool resolve_fault(PageId page_id, bool write, std::string& error);

    bool serve_page_request(const PageRequest& request, NodeId requester,
                            PageData& response, std::string& error);
    bool invalidate_page(const InvalidateMessage& message, NodeId sender,
                         PageData& writeback, std::string& error);
    bool control_info(PageId page_id, GlobalPageControl& out) const;
    StatisticsSnapshot statistics() const;

    bool page_info(PageId page_id, PageInfo& out) const;
    std::vector<PageInfo> page_snapshot() const;

    bool region_info(RegionId region_id, RegionInfo& out) const;
    std::vector<RegionInfo> region_snapshot() const;

    NodeId local_id() const { return local_id_; }
    uint32_t page_size() const { return memory_.page_size(); }

private:
    struct PageEntry;
    std::shared_ptr<PageEntry> find_page(PageId page_id) const;
    std::shared_ptr<PageEntry> find_region_page(RegionId region_id, uint64_t offset) const;
    bool attach_locked(RegionInfo region, std::string& error);
    bool allocate_locked(std::vector<RegionInfo> regions, std::string& error);
    bool unique_id_locked(RegionId& id, std::string& error) const;
    bool resolve_page(PageId page_id, bool write, std::string& error);
    void cache_page(const std::shared_ptr<PageEntry>& entry);
    void trim_cache();
    bool evict(const std::shared_ptr<PageEntry>& entry);
    bool serve_locked(const PageRequest& request, NodeId requester, PageEntry& entry,
                      PageData& response, std::unique_lock<std::mutex>& lock,
                      std::string& error, NodeId skip = 0);
    bool gone(NodeId node) const;

    struct PageSync {
        uint64_t epoch = 0;
        uint64_t invalidation_version = 0;
        NodeId grant_recipient = 0;
        PageData writeback;
        bool dirty = false;  // writeback tiene cambios que el dueno no confirmo.
    };

    struct PendingFault {
        std::condition_variable ready;
        bool done = false;
        bool success = false;
        std::string error;
    };

    struct PageEntry {
        mutable std::mutex mutex;
        std::condition_variable ready;
        PageInfo page;
        RegionInfo region;
        PageSync sync;
        GlobalPageControl control;
        std::vector<uint8_t> backing;
        std::set<NodeId> missed;  // Copias sin invalidar de nodos inalcanzables.
        std::shared_ptr<PendingFault> pending;
        bool releasing = false;
        bool cached = false;
        bool retired = false;
    };

    MemoryManager& memory_;
    NodeId local_id_;
    PageFetcher fetcher_;
    PageInvalidator invalidator_;
    PageReleaser releaser_;
    PeerGone peer_gone_;
    uint32_t timeout_ms_;

    // El semaforo POSIX y el mutex se toman siempre en ese orden; ninguno se
    // mantiene durante llamadas de red ni al tomar el mutex de una pagina.
    mutable std::mutex mutex_;
    mutable sem_t table_semaphore_;
    uint64_t next_allocation_order_ = 0;
    uint64_t owned_pages_ = 0;
    std::unordered_map<PageId, std::shared_ptr<PageEntry>> pages_;
    RegionTable regions_;
    std::set<RegionId> releasing_;
    std::map<PageId, uint64_t> free_ranges_;
    Statistics statistics_;

    // Cola FIFO de copias remotas. Su mutex es hoja: puede tomarse con el de una pagina, nunca al reves.
    uint64_t cache_limit_;
    std::mutex cache_mutex_;
    std::deque<std::weak_ptr<PageEntry>> cache_;
};
