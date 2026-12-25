/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/proc/elf.c
 * Description: The checks on an ELF file's header
 * ============================================================================ */

#include <aeos/elf.h>
#include <aeos/kprintf.h>
#include <aeos/types.h>

int elf_validate(const unsigned char *buf, uint64_t size)
{
    if (size < sizeof(Elf64_Ehdr)) {
        klog_error("elf_validate: too small (%llu < %llu)",
                   (unsigned long long)size,
                   (unsigned long long)sizeof(Elf64_Ehdr));
        return -1;
    }

    const Elf64_Ehdr *e = (const Elf64_Ehdr *)buf;

    if (e->e_ident[EI_MAG0] != ELFMAG0 || e->e_ident[EI_MAG1] != ELFMAG1 ||
        e->e_ident[EI_MAG2] != ELFMAG2 || e->e_ident[EI_MAG3] != ELFMAG3) {
        klog_error("elf_validate: bad magic");
        return -2;
    }

    if (e->e_ident[EI_CLASS] != ELFCLASS64) {
        klog_error("elf_validate: not ELFCLASS64 (e_ident[EI_CLASS]=%u)",
                   (unsigned)e->e_ident[EI_CLASS]);
        return -3;
    }

    if (e->e_ident[EI_DATA] != ELFDATA2LSB) {
        klog_error("elf_validate: not ELFDATA2LSB (e_ident[EI_DATA]=%u)",
                   (unsigned)e->e_ident[EI_DATA]);
        return -4;
    }

    /* A PIE file is ET_DYN and needs relocations, which nothing here does. */
    if (e->e_type != ET_EXEC) {
        klog_error("elf_validate: not ET_EXEC (e_type=%u)", (unsigned)e->e_type);
        return -5;
    }

    if (e->e_machine != EM_AARCH64) {
        klog_error("elf_validate: not EM_AARCH64 (e_machine=%u)",
                   (unsigned)e->e_machine);
        return -6;
    }

    if (e->e_phentsize != sizeof(Elf64_Phdr)) {
        klog_error("elf_validate: bad e_phentsize (%u, want %llu)",
                   (unsigned)e->e_phentsize,
                   (unsigned long long)sizeof(Elf64_Phdr));
        return -7;
    }
    if (e->e_phnum == 0 || e->e_phnum > 64) {
        klog_error("elf_validate: bad e_phnum (%u)", (unsigned)e->e_phnum);
        return -8;
    }
    if (e->e_phoff > size) {
        klog_error("elf_validate: e_phoff past buffer (%llu > %llu)",
                   (unsigned long long)e->e_phoff,
                   (unsigned long long)size);
        return -9;
    }
    /* This can't wrap: e_phoff is at most size, and the table at most 64 rows. */
    if (e->e_phoff + (uint64_t)e->e_phnum * e->e_phentsize > size) {
        klog_error("elf_validate: phdr table runs past buffer "
                   "(e_phoff=%llu e_phnum=%u > %llu)",
                   (unsigned long long)e->e_phoff,
                   (unsigned)e->e_phnum,
                   (unsigned long long)size);
        return -10;
    }

    return 0;
}
