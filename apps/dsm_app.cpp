#include "dsm.hpp"
#include "auto_attach.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    uint64_t parse_id(const char* text) {
        const std::string value(text);
        if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos) {
            throw std::invalid_argument("el identificador debe ser un entero positivo");
        }
        const auto id = std::stoull(value);
        if (id == 0) throw std::invalid_argument("el identificador no puede ser cero");
        return id;
    }

    int fail() {
        std::cerr << "DSM: " << DSM::last_error_message() << '\n';
        DSM::shutdown();
        return 1;
    }
}

int main(int argc, char** argv) {
    if (argc < 2 || argc > 4) {
        std::cerr << "Uso: " << argv[0] << " <config> [--auto | <region_id> <owner_id>]\n";
        return 1;
    }
    const bool automatic = argc == 3 && std::string(argv[2]) == "--auto";
    if (argc == 3 && !automatic) {
        std::cerr << "Modo desconocido: " << argv[2] << '\n';
        return 1;
    }
    DSMRegionId region_id = 0;
    DSMNodeId owner_id = 0;
    try {
        if (argc == 4) {
            region_id = parse_id(argv[2]);
            owner_id = parse_id(argv[3]);
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    if (DSM::initialize(argv[1]) != DSMError::SUCCESS) return fail();
    const auto local = DSM::get_local_node();
    DSMRegion region;
    if (automatic) {
        std::string error;
        region = app_auto::attach(sizeof(uint64_t), error);
        if (!region.valid()) {
            std::cerr << "DSM: " << error << '\n';
            DSM::shutdown();
            return 1;
        }
    } else if (argc == 2) {
        region = DSM::create_region(local.page_size);
    } else {
        region = DSM::attach_region(region_id, owner_id);
    }
    if (!region.valid()) return fail();

    uint64_t value = 0;
    auto load = [&] { return region.read(0, &value, sizeof(value)); };
    auto store = [&](uint64_t next) { return region.write(0, &next, sizeof(next)); };
    if (argc == 2) {
        if (!store(42) || !load()) return fail();
        std::cout << "Nodo: " << DSM::get_region_layout(region.get_id()).front().owner_id << "\nRegion: " << region.get_id()
                  << "\nValor inicial: " << value
                  << "\nPuedes adjuntar esta region desde otra app. Enter para terminar.\n" << std::flush;
        std::string line;
        std::getline(std::cin, line);
        if (!load()) return fail();
        std::cout << "Valor final: " << value << '\n';
    } else {
        if (!load()) return fail();
        std::cout << "Valor remoto: " << value << '\n';
        if (!store(43) || !load()) return fail();
        std::cout << "Nuevo valor: " << value << '\n';
    }
    if (DSM::release_region(region.get_id()) != DSMError::SUCCESS) return fail();
    if (DSM::shutdown() != DSMError::SUCCESS) return fail();
    return 0;
}
