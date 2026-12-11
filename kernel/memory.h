/* MistiOS - gestion de memoria: marcos fisicos, paginacion y heap del kernel */
#ifndef MEMORY_H
#define MEMORY_H
#include "types.h"

#define PAGE_SIZE      4096
#define KHEAP_START    0x200000      /* 2 MB: heap del kernel (kmalloc)          */
#define KHEAP_END      0x400000      /* 4 MB                                     */
#define FRAMES_START   0x400000      /* desde 4 MB: marcos para paginas/procesos */
#define USER_BASE      0x40000000    /* region virtual privada de cada proceso   */
#define MAX_MEM        (64u * 1024 * 1024)

#define PTE_PRESENT 0x1
#define PTE_WRITE   0x2
#define PTE_USER    0x4

extern u32 mem_total_bytes;
extern u32 frames_total, frames_used, frames_first;
extern u32 page_faults_total;
extern u32 heap_used, heap_allocs, heap_frees;

void memory_init(void);
void paging_init(void);
void heap_init(void);

u32  frame_alloc(void);            /* devuelve la direccion fisica de un marco libre (0 = sin memoria) */
void frame_free(u32 paddr);
int  frame_is_used(u32 index);

void* kmalloc(u32 size);
void  kfree(void* p);
u32   heap_free_bytes(void);
u32   heap_block_count(void);

u32* kernel_pd_get(void);
u32* vmm_create_space(void);       /* nuevo espacio de direcciones para un proceso */
void vmm_destroy_space(u32* pd);
int  vmm_map(u32* pd, u32 vaddr, u32 paddr, u32 flags);
int  vmm_translate(u32* pd, u32 vaddr, u32* paddr, u32* pde, u32* pte);
void load_cr3(u32* pd);

struct regs;
u32 page_fault_handler(struct regs* r);

#endif
