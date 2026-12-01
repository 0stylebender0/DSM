#include "memory_manager.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <limits>

namespace {
    uint64_t round_up(uint64_t value, uint64_t multiple) {
        return ((value + multiple - 1) / multiple) * multiple;
    }
}  // namespace

MemoryManager::MemoryManager(uint64_t size, uint32_t page_size, uint64_t window)
    : size_(size), window_(window), page_size_(page_size) {}

MemoryManager::~MemoryManager() {
    if (base_ != nullptr) munmap(base_, window_);
    if (alias_ != nullptr) munmap(alias_, window_);
    if (fd_ != -1) close(fd_);
}

bool MemoryManager::reserve(std::string& error) {
    if (base_ != nullptr) {
        error = "la memoria ya esta reservada";
        return false;
    }
    if (size_ == 0) {
        error = "el tamano de memoria debe ser mayor que 0";
        return false;
    }

    if (page_size_ == 0) {
        error = "el tamano de pagina debe ser mayor que 0";
        return false;
    }

    const long os_page_raw = sysconf(_SC_PAGESIZE);
    if (os_page_raw <= 0) {
        error = "no se pudo obtener el tamano de pagina del sistema";
        return false;
    }

    const uint64_t os_page = static_cast<uint64_t>(os_page_raw);

    if (page_size_ % os_page != 0) {
        error = "el tamano de pagina del DSM debe ser multiplo de " +
                std::to_string(os_page) + " bytes";
        return false;
    }

    if (size_ > std::numeric_limits<std::size_t>::max() - (page_size_ - 1)) {
        error = "el tamano de memoria excede el espacio de direcciones";
        return false;
    }
    size_ = round_up(size_, page_size_);
    if (window_ > static_cast<uint64_t>(std::numeric_limits<off_t>::max()) - (page_size_ - 1) ||
        size_ > static_cast<uint64_t>(std::numeric_limits<off_t>::max())) {
        error = "la ventana virtual excede el espacio de direcciones";
        return false;
    }
    window_ = std::max(size_, round_up(window_, page_size_));

    // El archivo anonimo es disperso: solo ocupa RAM por las paginas escritas.
    fd_ = memfd_create("dsm", MFD_CLOEXEC);
    if (fd_ == -1 || ftruncate(fd_, static_cast<off_t>(window_)) == -1) {
        error = std::string("memfd fallo: ") + std::strerror(errno);
        if (fd_ != -1) { close(fd_); fd_ = -1; }
        return false;
    }
    void* view = mmap(nullptr, window_, PROT_NONE, MAP_SHARED | MAP_NORESERVE, fd_, 0);
    void* alias = view == MAP_FAILED ? MAP_FAILED :
        mmap(nullptr, window_, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_NORESERVE, fd_, 0);
    if (alias == MAP_FAILED) {
        error = std::string("mmap fallo: ") + std::strerror(errno);
        if (view != MAP_FAILED) munmap(view, window_);
        close(fd_);
        fd_ = -1;
        return false;
    }
    base_ = view;
    alias_ = alias;
    page_count_ = size_ / page_size_;
    virtual_page_count_ = window_ / page_size_;
    return true;
}

void* MemoryManager::page_address(PageId page_id) const {
    if (base_ == nullptr || page_id >= virtual_page_count_) return nullptr;
    return static_cast<char*>(base_) + page_id * page_size_;
}

PageId MemoryManager::page_id_from_address(const void* address) const {
    const uintptr_t value = reinterpret_cast<uintptr_t>(address);
    const uintptr_t begin = reinterpret_cast<uintptr_t>(base_);
    if (base_ == nullptr || value < begin || value - begin >= window_) return UINT64_MAX;
    return (value - begin) / page_size_;
}

bool MemoryManager::protect_page(PageId page_id, int prot, std::string& error) {
    void* address = page_address(page_id);
    if (address == nullptr) {
        error = "pagina fuera de la memoria reservada";
        return false;
    }
    if (mprotect(address, page_size_, prot) == -1) {
        error = std::string("mprotect fallo: ") + std::strerror(errno);
        return false;
    }
    return true;
}

bool MemoryManager::install_page(PageId page_id, const std::vector<uint8_t>& data,
                                 int prot, std::string& error) {
    void* target = page_address(page_id);
    if (target == nullptr || data.size() != page_size_) {
        error = "contenido o destino de pagina invalido";
        return false;
    }
    // Nadie puede leer la pagina a medio copiar: se escribe por el alias y los
    // permisos se otorgan al final. Las paginas contiguas con igual permiso
    // comparten VMA, asi el limite vm.max_map_count no acota la memoria.
    if (mprotect(target, page_size_, PROT_NONE) == -1) {
        error = std::string("instalacion de pagina fallo: ") + std::strerror(errno);
        return false;
    }
    std::memcpy(static_cast<char*>(alias_) + page_id * page_size_, data.data(), data.size());
    if (mprotect(target, page_size_, prot) == -1) {
        error = std::string("instalacion de pagina fallo: ") + std::strerror(errno);
        return false;
    }
    return true;
}

bool MemoryManager::reset_pages(PageId first, uint64_t count, std::string& error) {
    if (count == 0 || first >= virtual_page_count_ || count > virtual_page_count_ - first) {
        error = "rango de paginas invalido";
        return false;
    }
    void* address = page_address(first);
    const std::size_t length = count * page_size_;
    if (mprotect(address, length, PROT_NONE) == -1 ||
        fallocate(fd_, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE,
                  static_cast<off_t>(first * page_size_), static_cast<off_t>(length)) == -1) {
        error = std::string("liberacion de paginas fallo: ") + std::strerror(errno);
        return false;
    }
    return true;
}
