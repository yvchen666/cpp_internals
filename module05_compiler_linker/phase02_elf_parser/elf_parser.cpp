#include <string>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

// ============================================================
// Phase 02: 手写 ELF64 Parser
// 只用标准 POSIX API，不依赖 libelf
// ============================================================

// ELF64 数据类型（来自 elf.h，这里自己定义避免依赖）
typedef uint64_t Elf64_Addr;
typedef uint64_t Elf64_Off;
typedef uint16_t Elf64_Half;
typedef uint32_t Elf64_Word;
typedef int32_t  Elf64_Sword;
typedef uint64_t Elf64_Xword;
typedef int64_t  Elf64_Sxword;

// ELF Header (64 bytes)
struct Elf64_Ehdr {
    uint8_t    e_ident[16];  // Magic + class + data + version + OS/ABI
    Elf64_Half e_type;       // Object type (ET_EXEC=2, ET_REL=1, ET_DYN=3)
    Elf64_Half e_machine;    // Architecture (EM_X86_64=62)
    Elf64_Word e_version;    // ELF version
    Elf64_Addr e_entry;      // Entry point
    Elf64_Off  e_phoff;      // Program header table offset
    Elf64_Off  e_shoff;      // Section header table offset
    Elf64_Word e_flags;
    Elf64_Half e_ehsize;     // ELF header size (64 for 64-bit)
    Elf64_Half e_phentsize;  // Program header entry size
    Elf64_Half e_phnum;      // Number of program headers
    Elf64_Half e_shentsize;  // Section header entry size (64 bytes)
    Elf64_Half e_shnum;      // Number of section headers
    Elf64_Half e_shstrndx;   // Index of section name string table
};

// Section Header (64 bytes each)
struct Elf64_Shdr {
    Elf64_Word  sh_name;      // Offset into section name string table
    Elf64_Word  sh_type;      // SHT_NULL=0, SHT_PROGBITS=1, SHT_SYMTAB=2, SHT_STRTAB=3
    Elf64_Xword sh_flags;     // SHF_WRITE, SHF_ALLOC, SHF_EXECINSTR
    Elf64_Addr  sh_addr;      // Virtual address (0 for relocatable)
    Elf64_Off   sh_offset;    // Offset in file
    Elf64_Xword sh_size;      // Section size in bytes
    Elf64_Word  sh_link;      // Link to another section (e.g., symtab→strtab)
    Elf64_Word  sh_info;
    Elf64_Xword sh_addralign;
    Elf64_Xword sh_entsize;   // Entry size (for fixed-size tables)
};

// Symbol Table Entry (24 bytes each)
struct Elf64_Sym {
    Elf64_Word  st_name;   // Index into string table
    uint8_t     st_info;   // Type + binding: (binding<<4)|type
    uint8_t     st_other;
    Elf64_Half  st_shndx;  // Section index (SHN_UNDEF=0, SHN_ABS=0xfff1)
    Elf64_Addr  st_value;  // Symbol value (address or offset)
    Elf64_Xword st_size;   // Symbol size
};

// ST_BIND and ST_TYPE macros
#define ELF64_ST_BIND(i)  ((i) >> 4)
#define ELF64_ST_TYPE(i)  ((i) & 0xf)
#define STB_LOCAL  0
#define STB_GLOBAL 1
#define STB_WEAK   2
#define STT_NOTYPE 0
#define STT_OBJECT 1
#define STT_FUNC   2

static const char* sh_type_name(uint32_t t) {
    switch(t) {
        case 0: return "NULL";
        case 1: return "PROGBITS";
        case 2: return "SYMTAB";
        case 3: return "STRTAB";
        case 4: return "RELA";
        case 8: return "NOBITS";
        case 9: return "REL";
        default: return "OTHER";
    }
}

static const char* sym_bind_name(uint8_t b) {
    switch(b) {
        case STB_LOCAL:  return "LOCAL";
        case STB_GLOBAL: return "GLOBAL";
        case STB_WEAK:   return "WEAK";
        default: return "?";
    }
}

static const char* sym_type_name(uint8_t t) {
    switch(t) {
        case STT_NOTYPE: return "NOTYPE";
        case STT_OBJECT: return "OBJECT";
        case STT_FUNC:   return "FUNC";
        default: return "?";
    }
}

int main(int argc, char* argv[]) {
    const char* filename = (argc > 1) ? argv[1] : "elf_parser";

    int fd = open(filename, O_RDONLY);
    if (fd < 0) { perror("open"); return 1; }

    // Read ELF header
    Elf64_Ehdr ehdr;
    if (read(fd, &ehdr, sizeof(ehdr)) != sizeof(ehdr)) {
        fprintf(stderr, "Failed to read ELF header\n"); return 1;
    }

    // Verify magic
    if (memcmp(ehdr.e_ident, "\x7f" "ELF", 4) != 0) {
        fprintf(stderr, "Not an ELF file!\n"); return 1;
    }

    printf("=== ELF Header ===\n");
    printf("  Class:     %s\n", ehdr.e_ident[4] == 2 ? "ELF64" : "ELF32");
    printf("  Type:      %s\n", ehdr.e_type == 1 ? "Relocatable (.o)" :
                                 ehdr.e_type == 2 ? "Executable" :
                                 ehdr.e_type == 3 ? "Shared object (.so)" : "Other");
    printf("  Machine:   %s\n", ehdr.e_machine == 62 ? "x86-64" : "Other");
    printf("  Entry:     0x%lx\n", ehdr.e_entry);
    printf("  Sections:  %d\n", ehdr.e_shnum);
    printf("\n");

    // Read section headers
    Elf64_Shdr* shdrs = new Elf64_Shdr[ehdr.e_shnum];
    lseek(fd, ehdr.e_shoff, SEEK_SET);
    read(fd, shdrs, ehdr.e_shnum * sizeof(Elf64_Shdr));

    // Read section name string table
    Elf64_Shdr& shstrtab = shdrs[ehdr.e_shstrndx];
    char* shstr = new char[shstrtab.sh_size];
    lseek(fd, shstrtab.sh_offset, SEEK_SET);
    read(fd, shstr, shstrtab.sh_size);

    printf("=== Section Headers ===\n");
    printf("  %-20s %-10s %10s %10s\n", "Name", "Type", "Offset", "Size");
    printf("  %s\n", std::string(55, '-').c_str());
    for (int i = 0; i < ehdr.e_shnum; i++) {
        printf("  %-20s %-10s 0x%08lx %10lu\n",
               shstr + shdrs[i].sh_name,
               sh_type_name(shdrs[i].sh_type),
               shdrs[i].sh_offset,
               shdrs[i].sh_size);
    }

    // Find and dump symbol table
    for (int i = 0; i < ehdr.e_shnum; i++) {
        if (shdrs[i].sh_type != 2) continue;  // SHT_SYMTAB

        // Read symbol string table
        Elf64_Shdr& strtab_hdr = shdrs[shdrs[i].sh_link];
        char* strtab = new char[strtab_hdr.sh_size];
        lseek(fd, strtab_hdr.sh_offset, SEEK_SET);
        read(fd, strtab, strtab_hdr.sh_size);

        // Read symbols
        int nsyms = shdrs[i].sh_size / sizeof(Elf64_Sym);
        Elf64_Sym* syms = new Elf64_Sym[nsyms];
        lseek(fd, shdrs[i].sh_offset, SEEK_SET);
        read(fd, syms, shdrs[i].sh_size);

        printf("\n=== Symbol Table (%d symbols) ===\n", nsyms);
        printf("  %-30s %-8s %-8s %s\n", "Name", "Bind", "Type", "Value");
        printf("  %s\n", std::string(60, '-').c_str());
        for (int j = 0; j < nsyms; j++) {
            if (syms[j].st_name == 0) continue;
            printf("  %-30s %-8s %-8s 0x%lx\n",
                   strtab + syms[j].st_name,
                   sym_bind_name(ELF64_ST_BIND(syms[j].st_info)),
                   sym_type_name(ELF64_ST_TYPE(syms[j].st_info)),
                   syms[j].st_value);
        }
        delete[] strtab;
        delete[] syms;
    }

    delete[] shdrs;
    delete[] shstr;
    close(fd);
    return 0;
}
