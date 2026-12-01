#include "dsm_node.hpp"
#include "status_report.hpp"

#include <unistd.h>

#include <cstdlib>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {
    void require(bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "FALLO: " << message << std::endl;
            std::exit(1);
        }
    }

    const uint64_t page = static_cast<uint64_t>(sysconf(_SC_PAGESIZE));

    struct Participant {
        Config config;
        MemoryManager memory;
        NetworkManager network;
        DSMNode node;

        static Config settings(const std::string& name, uint64_t pages, uint16_t bootstrap) {
            Config result;
            result.node_name = name;
            result.memory_size = pages * page;
            result.page_size = static_cast<uint32_t>(page);
            result.tcp_port = 0;
            result.bind_address = "127.0.0.1";
            result.worker_count = 2;
            result.request_timeout_ms = 1000;
            if (bootstrap) result.bootstrap_nodes = "127.0.0.1:" + std::to_string(bootstrap);
            return result;
        }

        // El pager toma el tamano de la ventana al construirse.
        static MemoryManager& reserved(MemoryManager& manager) {
            std::string error;
            require(manager.reserve(error), error);
            return manager;
        }

        Participant(NodeId id, const std::string& name, uint64_t pages, uint16_t bootstrap = 0)
            : config(settings(name, pages, bootstrap)),
              memory(config.memory_size, config.page_size, 4096 * page),
              network(config, id), node(reserved(memory), network, id, 16) {
            std::string error;
            require(network.start(error), error);
        }
        ~Participant() { network.stop(); }

        Pager& pager() { return node.pager(); }

        // El puntero es valido hasta el siguiente acceso.
        volatile uint64_t* at(const std::vector<RegionDescriptor>& extents, uint64_t index, bool write) {
            RegionInfo first;
            std::string error;
            require(pager().region_info(extents.front().region_id, first), "region conocida");
            require(node.resolve_fault(first.first_page + index, write, error), error);
            return static_cast<volatile uint64_t*>(memory.page_address(first.first_page + index));
        }

        uint64_t resident_remote() {
            uint64_t count = 0;
            for (const auto& info : pager().page_snapshot()) {
                if (info.owner_id != pager().local_id() && info.locally_present) ++count;
            }
            return count;
        }
    };

    void release_all(Participant& user, const std::vector<RegionDescriptor>& extents) {
        std::string error;
        for (const auto& extent : extents) require(user.node.release(extent.region_id, error), error);
    }
}

int main() {
    Participant b(222, "B", 32);
    Participant c(333, "C", 32, b.network.port());
    std::string error;
    std::vector<RegionDescriptor> extents;
    {
        Participant a(111, "A", 4, b.network.port());
        require(a.network.nodes().size() == 3, "tres participantes");

        // Cabe localmente: no toca a los demas.
        require(a.node.create_extents(2 * page, extents, error), error);
        require(extents.size() == 1 && extents[0].owner_id == 111, "asignacion local");
        require(b.pager().owned_pages() == 0 && c.pager().owned_pages() == 0, "pares sin uso");
        release_all(a, extents);

        // Excede lo local: 4 propias y 60 repartidas en partes iguales.
        require(a.node.create_extents(64 * page, extents, error), error);
        require(a.pager().owned_pages() == 4, "memoria local agotada");
        require(b.pager().owned_pages() == 30 && c.pager().owned_pages() == 30, "reparto parejo");
        std::cout << "Asignacion repartida entre nodos: OK\n";

        // El tramo prestado registra quien lo pidio y no aparece como region del par.
        for (const auto& info : b.pager().page_snapshot()) {
            require(info.creator_node == 111 && info.creator_pid == static_cast<uint32_t>(getpid()),
                    "nodo y proceso solicitante");
        }
        std::vector<RegionDescriptor> listed;
        NodeInfo peer;
        require(a.network.find_node(222, peer), "B conocido");
        require(a.network.query_regions(peer, listed, error) && listed.empty(), "lista sin regiones prestadas");

        // Sin espacio: falla y devuelve todo lo obtenido en el intento.
        std::vector<RegionDescriptor> none;
        require(!a.node.create_extents(5 * page, none, error), "cluster agotado");
        require(b.pager().owned_pages() == 30 && c.pager().owned_pages() == 30, "reversion tras OOM");
        require(a.node.create_extents(4 * page, none, error), error);
        require(b.pager().free_pages() == 0 && c.pager().free_pages() == 0, "cluster lleno");
        release_all(a, none);
        std::cout << "Agotamiento con reversion: OK\n";

        for (uint64_t i = 0; i < 64; ++i) *a.at(extents, i, true) = 1000 + i;
        require(a.resident_remote() <= 16, "cache remota acotada");
        uint64_t stored = 0;
        for (auto* owner : {&b, &c}) {
            for (const auto& info : owner->pager().page_snapshot()) if (info.stored) ++stored;
        }
        require(stored >= 44, "los duenos guardan lo desalojado: " + std::to_string(stored));
        for (int round = 0; round < 3; ++round) {
            for (uint64_t i = 0; i < 64; ++i) {
                require(*a.at(extents, i, false) == 1000 + i + static_cast<uint64_t>(round), "dato tras desalojo");
                ++*a.at(extents, i, true);
            }
        }
        std::cout << "Desalojo y recuperacion de datos: OK\n";

        // Otro nodo adjunta un tramo y la coherencia se mantiene.
        RegionDescriptor shared;
        for (const auto& extent : extents) if (extent.owner_id == 222) shared = extent;
        require(c.node.attach_region_from(222, shared.region_id, error), error);
        uint64_t offset = 0;
        for (const auto& extent : extents) {
            if (extent.region_id == shared.region_id) break;
            offset += extent.size / page;
        }
        const std::vector<RegionDescriptor> view{shared};
        require(*c.at(view, 0, false) == 1003 + offset, "lectura desde otro nodo");
        *a.at(extents, offset, true) = 7;
        require(*c.at(view, 0, false) == 7, "C ve la escritura de A");
        *c.at(view, 0, true) = 8;
        require(*a.at(extents, offset, false) == 8, "A ve la escritura de C");
        require(c.node.release(shared.region_id, error), error);
        require(!b.pager().free_hosted(shared.region_id, 333, error), "solo el solicitante libera");
        std::cout << "Coherencia sobre memoria prestada: OK\n";

        release_all(a, extents);
        require(a.pager().owned_pages() == 0 && b.pager().owned_pages() == 0 &&
                c.pager().owned_pages() == 0, "liberacion completa");
        require(a.pager().page_snapshot().empty(), "sin paginas mapeadas");
        std::cout << "Liberacion remota: OK\n";

        // A saldra sin devolver esta memoria.
        require(a.node.create_extents(68 * page, extents, error), error);
        require(b.pager().free_pages() == 0 && c.pager().free_pages() == 0, "cluster lleno antes de salir");
    }
    require(b.pager().free_pages() == 0, "lo huerfano no se borra sin necesidad");
    require(c.node.create_extents(64 * page, extents, error), error);
    release_all(c, extents);
    require(b.pager().owned_pages() == 0 && c.pager().owned_pages() == 0, "huerfanas recuperadas");
    std::cout << "Recuperacion de memoria huerfana: OK\n";
    return 0;
}
