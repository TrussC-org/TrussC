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

std::vector<uintptr_t> parseProfileElfStarts(std::span<const uint8_t> bytes, uintptr_t address) {
    // Only fixed-width, direct encodings: no CFI, LEB128, indirection or memory reads.
    if (bytes.size() < 4 || bytes[0] != 1 || bytes.size() > UINTPTR_MAX - address) return {};
    const auto width = [](uint8_t encoding) -> size_t {
        if (encoding & 0x80) return 0; // DW_EH_PE_indirect.
        const auto application = encoding & 0x70;
        if (application != 0 && application != 0x10 && application != 0x30) return 0;
        switch (encoding & 0x0f) {
            case 0: return sizeof(uintptr_t); // absptr
            case 3: case 0x0b: return 4; // udata4 / sdata4
            case 4: case 0x0c: return 8; // udata8 / sdata8
            default: return 0;
        }
    };
    size_t cursor = 4;
    const auto decode = [&](uint8_t encoding, uintptr_t& value) {
        const size_t size = width(encoding);
        if (!size || !elfRange(bytes, cursor, size)) return false;
        const uintptr_t base = (encoding & 0x70) == 0x10 ? address + cursor :
            (encoding & 0x70) == 0x30 ? address : 0;
        uint64_t magnitude = 0;
        bool negative = false;
        if ((encoding & 0x0f) == 0x0b) {
            int32_t data; elfRead(bytes, cursor, data);
            negative = data < 0;
            magnitude = negative ? -static_cast<int64_t>(data) : data;
        } else if ((encoding & 0x0f) == 0x0c) {
            int64_t data; elfRead(bytes, cursor, data);
            negative = data < 0;
            magnitude = negative ? uint64_t{0} - static_cast<uint64_t>(data) : static_cast<uint64_t>(data);
        } else if (size == 4) {
            uint32_t data; elfRead(bytes, cursor, data); magnitude = data;
        } else {
            elfRead(bytes, cursor, magnitude);
        }
        cursor += size;
        if (negative ? magnitude > base : magnitude > UINTPTR_MAX - base) return false;
        value = negative ? base - magnitude : base + magnitude;
        return true;
    };
    uintptr_t ehFrame = 0, count = 0;
    // Counts are unsigned absolute values, never relative pointers.
    if ((bytes[2] != 0 && bytes[2] != 3 && bytes[2] != 4) ||
        !decode(bytes[1], ehFrame) || !decode(bytes[2], count)) return {};
    const size_t entryWidth = width(bytes[3]);
    if (!entryWidth || count > (bytes.size() - cursor) / (2 * entryWidth)) return {};
    std::vector<uintptr_t> starts;
    starts.reserve(count);
    for (uintptr_t i = 0; i < count; ++i) {
        uintptr_t initialLocation = 0, fde = 0;
        if (!decode(bytes[3], initialLocation) || !decode(bytes[3], fde) ||
            (!starts.empty() && initialLocation < starts.back())) return {};
        starts.push_back(initialLocation);
    }
    return starts;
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
    // RELA contents are optional naming data; reject malformed ranges locally below.
    for (size_t i = 1; i < sections.size(); ++i) {
        const auto& section = sections[i];
        if ((section.sh_type != SHT_NOBITS && section.sh_type != SHT_RELA && !range(section.sh_offset, section.sh_size)) ||
            section.sh_size > UINT64_MAX - section.sh_addr) return {};
    }
    ProfileElfImage result;
    const uint64_t namesIndex = header.e_shstrndx == SHN_XINDEX ? first.sh_link : header.e_shstrndx;
    std::vector<uint8_t> sectionNames;
    if (namesIndex < sections.size() && sections[namesIndex].sh_type == SHT_STRTAB &&
        range(sections[namesIndex].sh_offset, sections[namesIndex].sh_size)) {
        const auto& names = sections[namesIndex];
        sectionNames.resize(static_cast<size_t>(names.sh_size));
        if (!read(names.sh_offset, sectionNames.data(), sectionNames.size())) sectionNames.clear();
    }
    const auto sectionName = [&](const Elf64_Shdr& section) -> std::string_view {
        if (section.sh_name >= sectionNames.size()) return {};
        const char* name = reinterpret_cast<const char*>(sectionNames.data() + section.sh_name);
        const auto* end = static_cast<const char*>(std::memchr(name, 0, sectionNames.size() - section.sh_name));
        return end ? std::string_view(name, end - name) : std::string_view{};
    };
    const Elf64_Shdr* relocations = nullptr;
    for (const auto& section : sections) {
        const auto name = sectionName(section);
        if (name == ".rela.plt" && section.sh_type == SHT_RELA && range(section.sh_offset, section.sh_size) &&
            section.sh_entsize == sizeof(Elf64_Rela) && section.sh_size % sizeof(Elf64_Rela) == 0)
            relocations = &section;
        if ((name == ".plt" || name == ".plt.sec" || name == ".plt.got") &&
            section.sh_type == SHT_PROGBITS && (section.sh_flags & SHF_ALLOC) && (section.sh_flags & SHF_EXECINSTR) &&
            section.sh_addr <= UINTPTR_MAX - bias && section.sh_size <= UINTPTR_MAX - bias - section.sh_addr) {
            const size_t headerSize = name == ".plt" ? (header.e_machine == EM_X86_64 ? 16 : 32) : 0;
            result.plt.push_back({bias + section.sh_addr, bias + section.sh_addr + section.sh_size, headerSize, {}});
        }
    }
    // Establish a usable slot layout and uniform relocation order before naming targets.
    std::vector<size_t> usablePlt;
    if (relocations) {
        const auto targetCount = relocations->sh_size / sizeof(Elf64_Rela);
        for (size_t i = 0; i < result.plt.size(); ++i) {
            const auto& plt = result.plt[i];
            const auto section = std::find_if(sections.begin(), sections.end(), [&](const auto& value) {
                return value.sh_addr == plt.start - bias &&
                    (sectionName(value) == ".plt" || sectionName(value) == ".plt.sec");
            });
            if (section != sections.end() && (sectionName(*section) != ".plt.sec" || header.e_machine == EM_X86_64) &&
                (section->sh_entsize == 0 || section->sh_entsize == 16) &&
                plt.end - plt.start >= plt.headerSize &&
                (plt.end - plt.start - plt.headerSize) / 16 == targetCount &&
                (plt.end - plt.start - plt.headerSize) % 16 == 0) usablePlt.push_back(i);
        }
    }
    std::vector<Elf64_Rela> pltRelocations;
    if (!usablePlt.empty()) {
        pltRelocations.resize(static_cast<size_t>(relocations->sh_size / sizeof(Elf64_Rela)));
        if (!read(relocations->sh_offset, pltRelocations.data(), pltRelocations.size() * sizeof(Elf64_Rela)) ||
            !std::all_of(pltRelocations.begin(), pltRelocations.end(), [&](const auto& relocation) {
                return ELF64_R_TYPE(relocation.r_info) ==
                    (header.e_machine == EM_X86_64 ? R_X86_64_JUMP_SLOT : R_AARCH64_JUMP_SLOT);
            })) pltRelocations.clear();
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
        if (!pltRelocations.empty() && table.sh_type == SHT_DYNSYM &&
            relocations->sh_link == static_cast<size_t>(&table - sections.data())) {
            std::vector<size_t> targets;
            std::unordered_map<size_t, size_t> nameIndices;
            for (const auto& relocation : pltRelocations) {
                Elf64_Sym symbol{};
                if (ELF64_R_SYM(relocation.r_info) >= entries.size() / sizeof(symbol) ||
                    !elfRead(entries, ELF64_R_SYM(relocation.r_info) * sizeof(symbol), symbol) ||
                    symbol.st_name >= names.size()) break;
                const char* name = reinterpret_cast<const char*>(names.data() + symbol.st_name);
                if (!*name || !std::memchr(name, 0, names.size() - symbol.st_name)) break;
                const auto [found, inserted] = nameIndices.emplace(symbol.st_name, result.pltNames.size());
                if (inserted) result.pltNames.push_back(demangleTypeName(name));
                if (result.pltNames[found->second].empty()) break;
                targets.push_back(found->second);
            }
            // A section has either all entry names or one section row, so keys cannot alias.
            if (targets.size() == pltRelocations.size()) {
                for (const auto i : usablePlt) result.plt[i].targets = targets;
            } else result.pltNames.clear();
        }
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
    result.symbols.reserve(candidates.size());
    for (const auto& symbol : candidates)
        result.symbols.push_back({symbol.start, symbol.end, demangleTypeName(symbol.name.data())});
    // Bound (symbol extent): zero-size functions and overlaps end at the next distinct start.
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

std::optional<ProfileFunction> nameProfileElfStub(const ProfileElfImage& image, uintptr_t lookup,
    const std::string& module, uintptr_t base) {
    for (const auto& plt : image.plt) {
        if (lookup < plt.start || lookup >= plt.end) continue;
        const auto offset = lookup - plt.start;
        if (offset >= plt.headerSize && (offset - plt.headerSize) / 16 < plt.targets.size()) {
            const auto index = (offset - plt.headerSize) / 16;
            return ProfileFunction{"[stub] " + image.pltNames[plt.targets[index]], {}, module,
                plt.start + plt.headerSize + index * 16, 0, 0};
        }
        return nameProfileFunction(plt.start, module, base, "", plt.start, true);
    }
    return std::nullopt;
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
    Elf64_Phdr ehFrameHeader{};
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
    const auto read = [&](uint64_t offset, void* data, size_t size) {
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
    };
    auto parsed = readProfileElfTables(static_cast<uint64_t>(info.st_size), image.bias, read);
    const auto& eh = image.ehFrameHeader;
    if (eh.p_type == PT_GNU_EH_FRAME && eh.p_offset <= static_cast<uint64_t>(info.st_size) &&
        eh.p_filesz <= static_cast<uint64_t>(info.st_size) - eh.p_offset && eh.p_filesz <= SIZE_MAX &&
        eh.p_vaddr <= UINTPTR_MAX - image.bias && eh.p_filesz <= UINTPTR_MAX - image.bias - eh.p_vaddr) {
        std::vector<uint8_t> bytes(static_cast<size_t>(eh.p_filesz));
        if (read(eh.p_offset, bytes.data(), bytes.size()))
            parsed.starts = parseProfileElfStarts(bytes, image.bias + eh.p_vaddr);
        std::erase_if(parsed.starts, [&](uintptr_t start) {
            return std::none_of(image.executable.begin(), image.executable.end(),
                [=](const auto& range) { return start >= range.begin && start < range.end; });
        });
    }
    parsed.bytesRead = bytesRead;
    std::erase_if(parsed.plt, [&](const auto& plt) {
        return std::none_of(image.executable.begin(), image.executable.end(), [&](const auto& range) {
            return plt.start >= range.begin && plt.end <= range.end;
        });
    });
    std::erase_if(parsed.symbols, [&](const auto& symbol) {
        for (const auto& range : image.executable)
            if (symbol.start >= range.begin && symbol.end <= range.end) return false;
        return true;
    });
    return parsed;
}
}

ProfileResolvedFunction symbolizeProfileElf(uintptr_t lookup, ProfileSymbols& cache) {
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
            if (segment.p_type == PT_GNU_EH_FRAME) copy.ehFrameHeader = segment;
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
    if (image.path.empty()) return {{"[unresolved]", {}, "", 0, 0, 0}, false};
    Dl_info dynamic{};
    const bool hasDynamic = dladdr(reinterpret_cast<void*>(lookup), &dynamic) != 0;
    const std::string module = hasDynamic && dynamic.dli_fname ? dynamic.dli_fname : image.path;
    auto found = cache.elfImages.find(image.base);
    if (found == cache.elfImages.end()) {
        cache.addElfImage(image.base, readProfileElf(image));
        found = cache.elfImages.find(image.base);
        if (found->second.symbols.empty())
            logNotice("Profiler") << module << ": ELF symbols missing or rejected; unnamed start/PC fallback";
    }
    if (auto stub = nameProfileElfStub(found->second, lookup, module, image.base)) return {*stub, false};
    if (const auto* symbol = findProfileElfSymbol(found->second, lookup))
        return {{symbol->name, {}, module, symbol->start, 0, 0}, true};
    // dladdr supplies the module path only: its nearest export has no extent.
    const auto& starts = found->second.starts;
    const auto after = std::upper_bound(starts.begin(), starts.end(), lookup);
    const uintptr_t start = after == starts.begin() ? lookup : *(after - 1);
    return nameProfileFunction(start, module, image.base, "", start, false);
}
} // namespace trussc::internal
