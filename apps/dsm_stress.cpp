#include "dsm.hpp"

#include <poll.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
    using Clock = std::chrono::steady_clock;

    volatile sig_atomic_t interrupted = 0;
    void on_signal(int) { interrupted = 1; }

    struct Options {
        std::string config;
        uint64_t nodes = 0;
        uint64_t threads = 4;
        uint64_t rounds = 2;
        uint64_t hold_ms = 0;
        bool timed_hold = false;
    };

    uint64_t parse_u64(const std::string& text, const std::string& name, uint64_t minimum, uint64_t maximum) {
        if (text.empty() || text.size() > 18 || text.find_first_not_of("0123456789") != std::string::npos) {
            throw std::invalid_argument(name + " debe ser un entero");
        }
        const uint64_t value = std::stoull(text);
        if (value < minimum || value > maximum) throw std::invalid_argument(name + " fuera de rango");
        return value;
    }

    Options parse(int argc, char** argv) {
        Options options;
        if (argc < 2) throw std::invalid_argument("falta <config>");
        options.config = argv[1];
        for (int i = 2; i < argc; i += 2) {
            const std::string name = argv[i];
            if (i + 1 >= argc) throw std::invalid_argument("falta el valor de " + name);
            const std::string value = argv[i + 1];
            if (name == "--nodes") options.nodes = parse_u64(value, name, 1, 10000);
            else if (name == "--threads") options.threads = parse_u64(value, name, 1, 64);
            else if (name == "--rounds") options.rounds = parse_u64(value, name, 0, 1000000);
            else if (name == "--hold-ms") {
                options.hold_ms = parse_u64(value, name, 0, 86400000);
                options.timed_hold = true;
            } else throw std::invalid_argument("opcion desconocida: " + name);
        }
        return options;
    }

    // El valor depende de la pagina, la palabra y la ronda: una pagina perdida,
    // repetida o atrasada se detecta al verificar.
    uint64_t pattern(uint64_t page, uint64_t word) {
        uint64_t value = page * 0x9E3779B97F4A7C15ULL + word + 1;
        value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
        value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
        return value ^ (value >> 31);
    }

    enum class Phase { WRITE, VERIFY, INCREMENT };

    struct Slot {
        std::size_t region;
        std::size_t offset;
    };

    struct Stress {
        std::vector<DSMRegion> regions;
        std::vector<Slot> slots;
        std::size_t page_size = 0;
        uint64_t threads = 1;

        // Recorre todas las paginas con varios hilos, cada uno sobre su porcion.
        bool run(const std::string& label, Phase phase, uint64_t round) {
            std::atomic<uint64_t> done{0};
            std::atomic<bool> failed{false};
            std::mutex message_mutex;
            std::string message;
            auto fail = [&](const std::string& why) {
                std::lock_guard<std::mutex> lock(message_mutex);
                if (message.empty()) message = why;
                failed = true;
            };
            const auto begin = Clock::now();
            std::vector<std::thread> workers;
            for (uint64_t t = 0; t < threads; ++t) {
                workers.emplace_back([&, t] {
                    DSMThread guard;
                    if (!guard.valid()) return fail(DSM::last_error_message());
                    std::vector<uint64_t> data(page_size / sizeof(uint64_t));
                    const std::size_t first = slots.size() * t / threads;
                    const std::size_t last = slots.size() * (t + 1) / threads;
                    for (std::size_t i = first; i < last && !failed && !interrupted; ++i) {
                        DSMRegion& region = regions[slots[i].region];
                        if (phase == Phase::WRITE) {
                            for (std::size_t w = 0; w < data.size(); ++w) data[w] = pattern(i, w) + round;
                        } else {
                            if (!region.read(slots[i].offset, data.data(), page_size)) return fail(DSM::last_error_message());
                            for (std::size_t w = 0; w < data.size(); ++w) {
                                if (data[w] != pattern(i, w) + round) {
                                    return fail("dato incorrecto en la pagina " + std::to_string(i) +
                                                ", palabra " + std::to_string(w));
                                }
                            }
                        }
                        if (phase == Phase::INCREMENT) for (auto& word : data) ++word;
                        if (phase != Phase::VERIFY && !region.write(slots[i].offset, data.data(), page_size)) {
                            return fail(DSM::last_error_message());
                        }
                        ++done;
                    }
                });
            }
            for (auto& worker : workers) worker.join();
            const double seconds = std::chrono::duration<double>(Clock::now() - begin).count();
            std::cout << "[stress] " << label << ": " << done << "/" << slots.size() << " paginas en "
                      << std::fixed << std::setprecision(2) << seconds << " s ("
                      << static_cast<double>(done * page_size) / (1024.0 * 1024.0) / std::max(seconds, 0.001)
                      << " MB/s)\n" << std::flush;
            if (failed) std::cerr << "[stress] FALLO en " << label << ": " << message << '\n';
            return !failed && !interrupted;
        }
    };

    bool wait_nodes(uint64_t expected) {
        const auto deadline = Clock::now() + std::chrono::seconds(expected ? 60 : 2);
        while (!interrupted && Clock::now() < deadline) {
            if (expected && DSM::get_active_nodes().size() >= expected) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        return !expected && !interrupted;
    }

    // Pide regiones cada vez menores hasta que ni una sola pagina quepa en el cluster.
    bool fill(Stress& stress) {
        for (std::size_t pages = 256; pages > 0 && !interrupted;) {
            auto region = DSM::create_region(pages * stress.page_size);
            if (!region.valid()) {
                if (DSM::last_error() != DSMError::OUT_OF_MEMORY) {
                    std::cerr << "[stress] FALLO reservando: " << DSM::last_error_message() << '\n';
                    return false;
                }
                pages /= 2;
                continue;
            }
            for (std::size_t i = 0; i < pages; ++i) stress.slots.push_back({stress.regions.size(), i * stress.page_size});
            stress.regions.push_back(std::move(region));
        }
        return !interrupted;
    }

    bool report(const Stress& stress, uint64_t& full_nodes) {
        std::map<DSMNodeId, uint64_t> used;
        for (const auto& region : stress.regions) {
            for (const auto& extent : DSM::get_region_layout(region.get_id())) {
                used[extent.owner_id] += extent.size / extent.page_size;
            }
        }
        const auto nodes = DSM::get_active_nodes();
        const DSMNodeId self = DSM::get_local_node().id;
        std::size_t width = 6;
        for (const auto& node : nodes) width = std::max(width, node.node_name.size() + 2);
        std::cout << "\n[stress] memoria usada por esta prueba en cada nodo (* = nodo local)\n"
                  << std::left << std::setw(static_cast<int>(width)) << "Nodo" << std::right
                  << std::setw(12) << "Capacidad" << std::setw(12) << "Usadas" << std::setw(9) << "%" << '\n';
        uint64_t total = 0, capacity_total = 0;
        full_nodes = 0;
        bool every_node = true;
        for (const auto& node : nodes) {
            const uint64_t capacity = (node.memory_size + node.page_size - 1) / node.page_size;
            const uint64_t pages = used[node.id];
            total += pages;
            capacity_total += capacity;
            if (pages == 0) every_node = false;
            if (pages == capacity) ++full_nodes;
            std::cout << std::left << std::setw(static_cast<int>(width))
                      << node.node_name + (node.id == self ? " *" : "") << std::right
                      << std::setw(12) << capacity << std::setw(12) << pages << std::setw(8)
                      << std::fixed << std::setprecision(1) << 100.0 * static_cast<double>(pages) / static_cast<double>(capacity)
                      << "%\n";
        }
        std::cout << std::left << std::setw(static_cast<int>(width)) << "TOTAL" << std::right
                  << std::setw(12) << capacity_total << std::setw(12) << total << "\n\n";
        const auto stats = DSM::get_statistics();
        std::cout << "[stress] regiones=" << stress.regions.size() << " paginas=" << stress.slots.size()
                  << " bytes=" << stress.slots.size() * stress.page_size << " faults=" << stats.page_faults
                  << " transfers=" << stats.page_transfers << " bytes_sent=" << stats.bytes_sent
                  << " bytes_received=" << stats.bytes_received << '\n';
        if (!every_node) std::cerr << "[stress] FALLO: al menos un nodo no aporto paginas\n";
        return every_node && total == stress.slots.size();
    }

    void hold(const Options& options) {
        const auto deadline = Clock::now() + std::chrono::milliseconds(options.hold_ms);
        if (!options.timed_hold) std::cout << "[stress] carga activa; Enter o Ctrl+C para liberar\n";
        std::cout << std::flush;
        bool input = !options.timed_hold;
        while (!interrupted && (!options.timed_hold || Clock::now() < deadline)) {
            pollfd descriptor{input ? STDIN_FILENO : -1, POLLIN, 0};
            if (poll(&descriptor, 1, 100) <= 0) continue;
            char byte;
            // Sin terminal, la espera termina solo con una senal.
            if (::read(STDIN_FILENO, &byte, 1) == 1) { if (byte == '\n') return; }
            else input = false;
        }
    }
}

// Agota la memoria de todo el cluster desde un solo nodo, escribe y verifica
// cada pagina, y mantiene la carga para poder consultarla.
int main(int argc, char** argv) {
    Options options;
    try {
        options = parse(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\nUso: " << argv[0]
                  << " <config> [--nodes N] [--threads T] [--rounds R] [--hold-ms MS]\n"
                     "  --nodes    nodos que deben estar presentes, contando este (espera hasta 60 s)\n"
                     "  --threads  hilos de acceso (default 4)\n"
                     "  --rounds   rondas de incremento y verificacion (default 2)\n"
                     "  --hold-ms  mantener la carga ese tiempo; sin el, hasta Enter o Ctrl+C\n";
        return 1;
    }
    struct sigaction action{};
    action.sa_handler = on_signal;
    action.sa_flags = SA_RESTART;
    sigaction(SIGINT, &action, nullptr);
    sigaction(SIGTERM, &action, nullptr);
    sigaction(SIGHUP, &action, nullptr);

    if (DSM::initialize(options.config) != DSMError::SUCCESS) {
        std::cerr << "DSM: " << DSM::last_error_message() << '\n';
        return 1;
    }
    Stress stress;
    stress.threads = options.threads;
    stress.page_size = DSM::get_local_node().page_size;

    bool ok = wait_nodes(options.nodes);
    if (!ok && !interrupted) std::cerr << "[stress] FALLO: no aparecieron " << options.nodes << " nodos\n";
    if (ok) {
        std::cout << "[stress] nodos=" << DSM::get_active_nodes().size() << ", reservando hasta agotar el cluster...\n" << std::flush;
        ok = fill(stress);
        std::cout << "[stress] reservadas " << stress.slots.size() << " paginas\n" << std::flush;
        if (ok && stress.slots.empty()) {
            std::cerr << "[stress] FALLO: no habia memoria libre\n";
            ok = false;
        }
    }
    uint64_t full_nodes = 0;
    ok = ok && stress.run("escritura", Phase::WRITE, 0) && stress.run("verificacion", Phase::VERIFY, 0);
    for (uint64_t round = 0; ok && round < options.rounds; ++round) {
        const std::string suffix = " ronda " + std::to_string(round + 1);
        ok = stress.run("incremento" + suffix, Phase::INCREMENT, round) &&
             stress.run("verificacion" + suffix, Phase::VERIFY, round + 1);
    }
    if (ok) {
        ok = report(stress, full_nodes);
        std::cout << "[stress] RESULT " << (ok ? "OK" : "FAIL") << " nodos_llenos=" << full_nodes
                  << "/" << DSM::get_active_nodes().size() << '\n' << std::flush;
        hold(options);
    } else {
        std::cout << "[stress] RESULT FAIL" << (interrupted ? " (interrumpido)" : "") << '\n' << std::flush;
    }

    std::cout << "[stress] liberando memoria...\n" << std::flush;
    for (const auto& region : stress.regions) {
        if (DSM::release_region(region.get_id()) != DSMError::SUCCESS) {
            std::cerr << "[stress] FALLO liberando: " << DSM::last_error_message() << '\n';
            ok = false;
        }
    }
    if (DSM::shutdown() != DSMError::SUCCESS) {
        std::cerr << "DSM: " << DSM::last_error_message() << '\n';
        return 1;
    }
    std::cout << "[stress] memoria liberada\n";
    return ok ? 0 : 1;
}
