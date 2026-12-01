#include "network.hpp"
#include "pager.hpp"
#include "status_report.hpp"

#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace {
    const uint64_t page = static_cast<uint64_t>(sysconf(_SC_PAGESIZE));

    void require(bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "FALLO: " << message << std::endl;
            std::exit(1);
        }
    }

    // Pagers conectados en memoria. Un nodo en down no responde a nadie.
    struct Cluster {
        struct Node {
            MemoryManager memory;
            Pager pager;
            static MemoryManager& reserved(MemoryManager& manager) {
                std::string error;
                require(manager.reserve(error), error);
                return manager;
            }
            explicit Node(NodeId id) : memory(8 * page, static_cast<uint32_t>(page)),
                                       pager(reserved(memory), id, 1000) {}
        };
        std::map<NodeId, std::unique_ptr<Node>> nodes;
        std::set<NodeId> down;
        std::set<NodeId> detected;

        bool reachable(NodeId a, NodeId b, std::string& error) const {
            if (!down.count(a) && !down.count(b)) return true;
            error = "nodo caido";
            return false;
        }

        Cluster() {
            for (NodeId id = 1; id <= 3; ++id) nodes[id] = std::make_unique<Node>(id);
            for (NodeId id = 1; id <= 3; ++id) {
                Pager& pager = nodes[id]->pager;
                pager.set_page_fetcher([this, id](const RemotePageQuery& query, PageData& data, std::string& error) {
                    if (!reachable(id, query.owner_id, error)) return false;
                    PageRequest request;
                    request.page_id = query.page_id;
                    request.region_id = query.region_id;
                    request.region_offset = query.region_offset;
                    request.access_type = query.write ? 1 : 0;
                    return at(query.owner_id).serve_page_request(request, id, data, error);
                });
                pager.set_page_invalidator([this, id](NodeId target, const InvalidateMessage& message,
                                                      PageData& data, std::string& error) {
                    return reachable(id, target, error) && at(target).invalidate_page(message, id, data, error);
                });
                pager.set_page_releaser([this, id](NodeId owner, const PageData& data, std::string& error) {
                    return reachable(id, owner, error) && at(owner).accept_page_release(data, id, error);
                });
                pager.set_peer_gone([this](NodeId node) { return detected.count(node) != 0; });
            }
        }

        Pager& at(NodeId id) { return nodes[id]->pager; }
        void fall(NodeId id) { down.insert(id); detected.insert(id); }
        void rise(NodeId id) { down.erase(id); detected.erase(id); }

        volatile uint64_t& word(NodeId id, RegionId region, uint64_t index) {
            RegionInfo info;
            require(at(id).region_info(region, info), "region conocida");
            return *static_cast<volatile uint64_t*>(nodes[id]->memory.page_address(info.first_page + index));
        }
        bool fault(NodeId id, RegionId region, uint64_t index, bool write) {
            RegionInfo info;
            std::string error;
            return at(id).region_info(region, info) && at(id).resolve_fault(info.first_page + index, write, error);
        }
        uint64_t read(NodeId id, RegionId region, uint64_t index) {
            require(fault(id, region, index, false), "lectura");
            return word(id, region, index);
        }
        void write(NodeId id, RegionId region, uint64_t index, uint64_t value) {
            require(fault(id, region, index, true), "escritura");
            word(id, region, index) = value;
        }
        MSIState state(NodeId id, RegionId region) {
            RegionInfo info;
            PageInfo out;
            require(at(id).region_info(region, info) && at(id).page_info(info.first_page, out), "pagina conocida");
            return out.state;
        }
        RegionId region() {
            std::string error;
            RegionId id = 0;
            RegionInfo info;
            require(at(1).create_region(2 * page, id, error) && at(1).region_info(id, info), error);
            require(at(2).attach_region(info.descriptor, error) && at(3).attach_region(info.descriptor, error), error);
            return id;
        }
    };

    void dead_reader() {
        Cluster c;
        std::string error;
        const RegionId id = c.region();
        c.write(1, id, 0, 5);
        require(c.read(3, id, 0) == 5, "el lector tiene copia S");
        c.down.insert(3);
        require(!c.fault(1, id, 0, true), "sin deteccion del heartbeat se conserva la coherencia");
        c.detected.insert(3);
        c.write(2, id, 0, 6);
        require(c.read(1, id, 0) == 6, "un lector caido no bloquea escrituras");

        // Solo estaba aislado: al volver no puede seguir leyendo el valor viejo.
        require(c.word(3, id, 0) == 5, "copia obsoleta mientras esta aislado");
        c.rise(3);
        c.at(1).peer_recovered(3);
        require(c.state(3, id) == MSIState::INVALID && c.read(3, id, 0) == 6, "resincronizacion al volver");

        // Sin aviso de recuperacion, la siguiente escritura tambien lo invalida.
        c.fall(3);
        c.write(1, id, 0, 7);
        c.rise(3);
        c.write(2, id, 0, 8);
        require(c.state(3, id) == MSIState::INVALID && c.read(3, id, 0) == 8, "la escritura alcanza al que volvio");

        c.fall(3);
        require(c.at(1).release_region(id, error), error);
        c.rise(3);
        require(c.at(3).release_region(id, error) == false, "el dueno rechaza lo que ya no conoce");
        std::cout << "Lector caido y resincronizacion: OK\n";
    }

    void dead_writer() {
        Cluster c;
        std::string error;
        const RegionId id = c.region();
        c.write(3, id, 0, 9);
        c.fall(3);
        require(!c.fault(1, id, 0, false), "los datos de un escritor caido no se inventan");
        require(c.at(1).release_region(id, error), "la region si se puede liberar");
        std::cout << "Escritor caido: OK\n";
    }

    void dead_owner() {
        Cluster c;
        std::string error;
        const RegionId id = c.region();
        require(c.read(2, id, 0) == 0, "copia limpia");
        c.write(3, id, 0, 4);
        require(c.read(2, id, 0) == 4, "copia S");
        c.write(3, id, 1, 4);
        c.fall(1);
        require(c.at(2).release_region(id, error), "una copia limpia se suelta sin dueno");
        require(!c.at(3).release_region(id, error) && !c.at(3).release_region(id, error),
                "los cambios sin guardar se informan");
        c.rise(1);
        require(c.at(3).release_region(id, error), error);
        require(c.read(1, id, 1) == 4, "write-back tras volver el dueno");
        // El dueno aun cree que 2 tiene copia: no debe bloquearlo.
        c.write(1, id, 0, 10);
        std::cout << "Dueno caido: OK\n";
    }

    void failed_free() {
        Cluster c;
        std::string error;
        RegionDescriptor lent;
        std::vector<RegionDescriptor> extents;
        require(c.at(1).host_region(2, 2, 1, lent, error), error);
        require(c.at(2).map_extents(0, {lent}, extents, error), error);
        require(c.at(3).attach_region(lent, error), error);
        const RegionId id = lent.region_id;
        c.write(2, id, 0, 777);
        c.write(2, id, 1, 5);
        require(c.read(3, id, 1) == 5, "tercer nodo con copia S");
        c.down.insert(3);
        require(!c.at(1).free_hosted(id, 2, error), "liberacion fallida");
        c.down.erase(3);
        require(c.read(1, id, 0) == 777, "el directorio conserva al escritor");
        c.write(1, id, 1, 6);
        require(c.read(2, id, 1) == 6 && c.read(3, id, 1) == 6, "coherencia tras la reversion");
        require(c.at(1).free_hosted(id, 2, error), error);
        std::cout << "Liberacion fallida de memoria prestada: OK\n";
    }

    void truncated_pages() {
        Cluster c;
        c.region();
        require(status_report::pages(c.at(1)).find("pages_truncated=") == std::string::npos, "detalle completo");
        require(status_report::pages(c.at(1), 1).find("pages_truncated=2\n") != std::string::npos, "detalle cortado");
        std::cout << "Detalle de paginas acotado: OK\n";
    }

    int dial(uint16_t port) {
        const int fd = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(port);
        inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
        require(connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0, "conexion");
        return fd;
    }

    std::string ask(const NetworkManager& network) {
        MessageHeader header{};
        header.magic = DSM_MAGIC;
        header.version = DSM_PROTOCOL_VERSION;
        header.type = static_cast<uint16_t>(MessageType::STATUS_REQUEST);
        std::vector<uint8_t> reply;
        std::string error;
        const int fd = dial(network.port());
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
        const bool ok = send_message(fd, header, {}, error, deadline) &&
                        recv_message(fd, header, reply, error, deadline);
        close(fd);
        return ok ? "" : error;
    }

    void connections() {
        Config config;
        config.tcp_port = 0;
        config.worker_count = 1;
        config.max_connections = 4;
        config.request_timeout_ms = 3000;
        NetworkManager network(config, 1);
        std::string error;
        require(network.start(error), error);

        std::vector<int> silent;
        for (int i = 0; i < 3; ++i) silent.push_back(dial(network.port()));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        auto begin = std::chrono::steady_clock::now();
        error = ask(network);
        require(error.empty(), error);
        require(std::chrono::steady_clock::now() - begin < std::chrono::milliseconds(400),
                "una conexion muda no ocupa al worker");
        for (int fd : silent) close(fd);

        std::atomic<int> failures{0};
        std::vector<std::thread> clients;
        for (int i = 0; i < 32; ++i) clients.emplace_back([&] { if (!ask(network).empty()) ++failures; });
        for (auto& client : clients) client.join();
        require(failures == 0, "por encima de max_connections se espera, no se rechaza");
        network.stop();
        std::cout << "Conexiones mudas y cupo lleno: OK\n";
    }
}

int main() {
    alarm(25);
    dead_reader();
    dead_writer();
    dead_owner();
    failed_free();
    truncated_pages();
    connections();
    std::cout << "test_recovery: OK\n";
    return 0;
}
