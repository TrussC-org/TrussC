#pragma once
// Linux desktop implementation, included only by tcProfiler.cpp. All loader,
// file, allocation and demangling work runs after capture on the sampler thread.
#include <elf.h>
#include <bit>
#include <cstdio>
#include <fstream>
#include <memory>
#include <string_view>
#include <sys/stat.h>
#include <sys/sysmacros.h>

namespace trussc::internal {
std::atomic<void(*)()> profileElfBeforeReadForTest{nullptr};
namespace {
bool elfRange(std::span<const uint8_t> bytes, uint64_t offset, uint64_t size) {
    return offset <= bytes.size() && size <= bytes.size() - offset;
}
template<class T> bool elfRead(std::span<const uint8_t> bytes, uint64_t offset, T& value) {
    if (!elfRange(bytes, offset, sizeof(T))) return false;
    std::memcpy(&value, bytes.data() + offset, sizeof(T));
    return true;
}
bool elfHeader(const Elf64_Ehdr& header) {
#if defined(__x86_64__)
    constexpr auto machine = EM_X86_64;
#else
    constexpr auto machine = EM_AARCH64;
#endif
    constexpr auto endian = std::endian::native == std::endian::little ? ELFDATA2LSB : ELFDATA2MSB;
    return std::memcmp(header.e_ident, ELFMAG, SELFMAG) == 0 &&
        header.e_ident[EI_CLASS] == ELFCLASS64 && header.e_ident[EI_DATA] == endian &&
        header.e_ident[EI_VERSION] == EV_CURRENT && header.e_version == EV_CURRENT &&
        header.e_machine == machine && (header.e_type == ET_DYN || header.e_type == ET_EXEC) &&
        header.e_ehsize == sizeof(Elf64_Ehdr);
}
}

namespace {
// The span reader used by synthetic tests and the descriptor reader share all
// structural checks. Only the header, section headers and naming tables are read.
template<class Read>
ProfileElfImage readProfileElfTables(uint64_t fileSize, uintptr_t bias, Read&& read) {
    const auto range = [&](uint64_t offset, uint64_t size) {
        return offset <= fileSize && size <= fileSize - offset && size <= SIZE_MAX;
    };
    Elf64_Ehdr header{};
    if (!range(0, sizeof(header)) || !read(0, &header, sizeof(header)) ||
        !elfHeader(header) ||
        !header.e_shoff || header.e_shentsize != sizeof(Elf64_Shdr)) return {};
    Elf64_Shdr first{};
    if (!range(header.e_shoff, sizeof(first)) || !read(header.e_shoff, &first, sizeof(first))) return {};
    const uint64_t count = header.e_shnum ? header.e_shnum : first.sh_size;
    if (!count || count > (fileSize - header.e_shoff) / sizeof(Elf64_Shdr) ||
        count > SIZE_MAX / sizeof(Elf64_Shdr)) return {};
    std::vector<Elf64_Shdr> sections(static_cast<size_t>(count));
    if (!read(header.e_shoff, sections.data(), sections.size() * sizeof(Elf64_Shdr))) return {};
    for (size_t i = 1; i < sections.size(); ++i) {
        const auto& section = sections[i];
        if ((section.sh_type != SHT_NOBITS && !range(section.sh_offset, section.sh_size)) ||
            section.sh_size > UINT64_MAX - section.sh_addr) return {};
    }
    struct Candidate { uintptr_t start, end; std::string_view name; };
    std::vector<Candidate> candidates;
    // Keep string views alive until aliases have been selected, without copying
    // or demangling a name for every alias referencing the same string.
    std::vector<std::vector<uint8_t>> stringTables;
    for (const auto& table : sections) {
        if (table.sh_type != SHT_SYMTAB && table.sh_type != SHT_DYNSYM) continue;
        if (table.sh_entsize != sizeof(Elf64_Sym) || table.sh_size % sizeof(Elf64_Sym) ||
            !range(table.sh_offset, table.sh_size) || table.sh_link >= sections.size()) return {};
        const auto& strings = sections[table.sh_link];
        if (strings.sh_type != SHT_STRTAB || !range(strings.sh_offset, strings.sh_size)) return {};
        std::vector<uint8_t> entries(static_cast<size_t>(table.sh_size));
        auto& names = stringTables.emplace_back(static_cast<size_t>(strings.sh_size));
        if (!read(table.sh_offset, entries.data(), entries.size()) ||
            !read(strings.sh_offset, names.data(), names.size())) return {};
        for (size_t offset = 0; offset < entries.size(); offset += sizeof(Elf64_Sym)) {
            Elf64_Sym symbol{};
            if (!elfRead(entries, offset, symbol) || symbol.st_name >= strings.sh_size) return {};
            const char* name = reinterpret_cast<const char*>(names.data() + symbol.st_name);
            const auto* endName = static_cast<const char*>(std::memchr(name, 0, names.size() - symbol.st_name));
            if (!endName) return {};
            const auto type = ELF64_ST_TYPE(symbol.st_info);
            if ((type != STT_FUNC && type != STT_GNU_IFUNC) || !*name ||
                symbol.st_shndx == SHN_UNDEF || symbol.st_shndx >= SHN_LORESERVE ||
                symbol.st_shndx >= sections.size()) continue;
            const auto& section = sections[symbol.st_shndx];
            if (!(section.sh_flags & SHF_EXECINSTR) || !(section.sh_flags & SHF_ALLOC) ||
                symbol.st_value < section.sh_addr || symbol.st_value - section.sh_addr >= section.sh_size ||
                symbol.st_size > section.sh_size - (symbol.st_value - section.sh_addr) ||
                section.sh_addr > UINTPTR_MAX - bias || section.sh_size > UINTPTR_MAX - bias - section.sh_addr)
                continue;
            const uintptr_t start = bias + symbol.st_value;
            const uintptr_t end = symbol.st_size ? start + symbol.st_size : bias + section.sh_addr + section.sh_size;
            candidates.push_back({start, end, {name, static_cast<size_t>(endName - name)}});
        }
    }
    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        if (a.start != b.start) return a.start < b.start;
        if (a.end != b.end) return a.end < b.end; // Prefer the narrower alias.
        return a.name < b.name;
    });
    candidates.erase(std::unique(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        return a.start == b.start;
    }), candidates.end());
    ProfileElfImage result;
    result.symbols.reserve(candidates.size());
    for (const auto& symbol : candidates)
        result.symbols.push_back({symbol.start, symbol.end, demangleTypeName(symbol.name.data())});
    // Bound zero-size functions as well as overlaps at the next distinct start.
    for (size_t i = 1; i < result.symbols.size(); ++i)
        result.symbols[i - 1].end = std::min(result.symbols[i - 1].end, result.symbols[i].start);
    return result;
}
}

ProfileElfImage parseProfileElf(std::span<const uint8_t> bytes, uintptr_t bias) {
    return readProfileElfTables(bytes.size(), bias, [&](uint64_t offset, void* data, size_t size) {
        if (!elfRange(bytes, offset, size)) return false;
        if (size) std::memcpy(data, bytes.data() + offset, size);
        return true;
    });
}

const ProfileElfSymbol* findProfileElfSymbol(const ProfileElfImage& image, uintptr_t lookup) {
    const auto after = std::upper_bound(image.symbols.begin(), image.symbols.end(), lookup,
        [](uintptr_t pc, const auto& symbol) { return pc < symbol.start; });
    if (after == image.symbols.begin()) return nullptr;
    const auto& symbol = *(after - 1);
    return lookup < symbol.end ? &symbol : nullptr;
}

namespace {
// /proc maps records the mapped file's identity even after rename/unlink. A
// pathname stat alone could accept a newer guest/build output at the same path.
bool elfMappedFile(uintptr_t pc, const struct stat& file) {
    std::ifstream maps("/proc/self/maps");
    std::string line;
    while (std::getline(maps, line)) {
        unsigned long long begin = 0, end = 0, offset = 0, inode = 0;
        unsigned deviceMajor = 0, deviceMinor = 0;
        char permissions[5]{};
        if (std::sscanf(line.c_str(), "%llx-%llx %4s %llx %x:%x %llu", &begin, &end,
                permissions, &offset, &deviceMajor, &deviceMinor, &inode) == 7 && pc >= begin && pc < end)
            return inode == file.st_ino &&
                deviceMajor == major(file.st_dev) && deviceMinor == minor(file.st_dev);
    }
    return false;
}
struct ElfLoadedImage {
    std::string path;
    uintptr_t bias = 0, base = UINTPTR_MAX;
    std::vector<ProfileCodeRange> loads, executable;
};
ProfileElfImage readProfileElf(const ElfLoadedImage& image) {
    // Descriptor identity survives pathname replacement. Short preads reject a
    // truncated table; in-place replacement on the same inode may give wrong names.
    struct CloseFile { void operator()(FILE* file) const { std::fclose(file); } };
    std::unique_ptr<FILE, CloseFile> file(std::fopen(image.path.c_str(), "rb"));
    struct stat info{};
    if (!file || fstat(fileno(file.get()), &info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 0 ||
        !elfMappedFile(image.base, info)) return {};
    if (auto hook = profileElfBeforeReadForTest.exchange(nullptr)) hook();
    size_t bytesRead = 0;
    auto parsed = readProfileElfTables(static_cast<uint64_t>(info.st_size), image.bias,
        [&](uint64_t offset, void* data, size_t size) {
            // All offsets/ranges were checked against st_size before allocation.
            auto* output = static_cast<uint8_t*>(data);
            while (size) {
                const size_t chunk = std::min(size, static_cast<size_t>(SSIZE_MAX));
                const auto got = pread(fileno(file.get()), output, chunk, static_cast<off_t>(offset));
                if (got < 0 && errno == EINTR) continue;
                if (got <= 0) return false;
                bytesRead += static_cast<size_t>(got);
                output += got; offset += got; size -= static_cast<size_t>(got);
            }
            return true;
        });
    parsed.bytesRead = bytesRead;
    std::erase_if(parsed.symbols, [&](const auto& symbol) {
        for (const auto& range : image.executable)
            if (symbol.start >= range.begin && symbol.end <= range.end) return false;
        return true;
    });
    return parsed;
}
}

ProfileFunction symbolizeProfileElf(uintptr_t lookup, ProfileSymbols& cache) {
    struct Search { uintptr_t pc; ElfLoadedImage image; } search{lookup, {}};
    dl_iterate_phdr([](dl_phdr_info* image, size_t, void* context) {
        auto& search = *static_cast<Search*>(context);
        bool contains = false;
        for (size_t i = 0; i < image->dlpi_phnum; ++i) {
            const auto& segment = image->dlpi_phdr[i];
            if (segment.p_type != PT_LOAD || !(segment.p_flags & PF_X) ||
                segment.p_vaddr > UINTPTR_MAX - image->dlpi_addr) continue;
            const uintptr_t begin = image->dlpi_addr + segment.p_vaddr;
            if (segment.p_memsz <= UINTPTR_MAX - begin && search.pc >= begin && search.pc - begin < segment.p_memsz)
                contains = true;
        }
        if (!contains) return 0;
        // Copy only: no file I/O, maps scan, parsing or demangling under the loader lock.
        auto& copy = search.image;
        copy.path = image->dlpi_name && *image->dlpi_name ? image->dlpi_name : "/proc/self/exe";
        copy.bias = image->dlpi_addr;
        for (size_t i = 0; i < image->dlpi_phnum; ++i) {
            const auto& segment = image->dlpi_phdr[i];
            if (segment.p_type != PT_LOAD || segment.p_vaddr > UINTPTR_MAX - copy.bias) continue;
            const uintptr_t begin = copy.bias + segment.p_vaddr;
            if (segment.p_memsz > UINTPTR_MAX - begin) continue;
            copy.base = std::min(copy.base, begin);
            copy.loads.push_back({begin, begin + segment.p_memsz});
            if (segment.p_flags & PF_X) copy.executable.push_back({begin, begin + segment.p_memsz});
        }
        return 1;
    }, &search);
    const auto& image = search.image;
    if (image.path.empty()) return {"[unresolved]", "", 0, 0, 0};
    Dl_info dynamic{};
    const bool hasDynamic = dladdr(reinterpret_cast<void*>(lookup), &dynamic) != 0;
    const std::string module = hasDynamic && dynamic.dli_fname ? dynamic.dli_fname : image.path;
    auto found = cache.elfImages.find(image.base);
    if (found == cache.elfImages.end()) {
        found = cache.elfImages.emplace(image.base, readProfileElf(image)).first;
        if (found->second.symbols.empty())
            logNotice("Profiler") << module << ": ELF symbols missing or rejected; nearest-symbol fallback";
    }
    if (const auto* symbol = findProfileElfSymbol(found->second, lookup))
        return {symbol->name, module, symbol->start, 0, 0};
    const auto symbolAddress = reinterpret_cast<uintptr_t>(dynamic.dli_saddr);
    bool validDynamic = false;
    for (const auto& range : image.executable)
        validDynamic |= symbolAddress >= range.begin && symbolAddress < range.end;
    return nameProfileFunction(lookup, module, image.base,
        validDynamic && dynamic.dli_sname ? demangleTypeName(dynamic.dli_sname) : "",
        validDynamic ? symbolAddress : 0, false);
}
} // namespace trussc::internal
