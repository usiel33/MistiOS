/* =============================================================================
 *  MistiOS - Gestion de memoria
 *
 *  Mapa de la memoria fisica:
 *     0x000000 - 0x0FFFFF   BIOS, VGA (0xB8000), bootloader
 *     0x100000 - 0x1FFFFF   imagen del kernel (codigo + datos + bss)
 *     0x200000 - 0x3FFFFF   heap del kernel (kmalloc / kfree)
 *     0x400000 - fin        marcos de 4 KB administrados con un mapa de bits
 *
 *  Paginacion (x86, 2 niveles: directorio de paginas -> tablas de paginas):
 *   - El kernel se mapea con identidad (virtual = fisica) en todos los procesos.
 *   - Cada proceso de usuario tiene su PROPIO directorio de paginas y una region
 *     privada a partir de 0x40000000. Esas paginas se asignan BAJO DEMANDA:
 *     el primer acceso provoca un fallo de pagina (#PF, excepcion 14) y el
 *     manejador asigna un marco libre y lo mapea.
 * ===========================================================================*/
#include "memory.h"
#include "io.h"
#include "lib.h"
#include "console.h"
#include "interrupts.h"
#include "process.h"

u32 mem_total_bytes;
u32 frames_total, frames_used, frames_first;
u32 page_faults_total;
u32 heap_used, heap_allocs, heap_frees;

static u32 frame_bitmap[MAX_MEM / PAGE_SIZE / 32];
static u32 nframes;                      /* marcos de toda la memoria fisica */

static u32 kernel_pd[1024] __attribute__((aligned(4096)));
static u32 kernel_pts[MAX_MEM / (4 * 1024 * 1024)][1024] __attribute__((aligned(4096)));

/* ---------------------------- Marcos fisicos ----------------------------- */
static u8 cmos(u8 reg) { outb(0x70, reg); return inb(0x71); }

void memory_init(void) {
    u32 ext_kb  = cmos(0x30) | (cmos(0x31) << 8);      /* KB por encima de 1 MB */
    u32 above16 = cmos(0x34) | (cmos(0x35) << 8);      /* bloques de 64 KB sobre 16 MB */
    mem_total_bytes = 0x100000 + ext_kb * 1024;
    if (above16) mem_total_bytes = 16 * 1024 * 1024 + above16 * 65536;
    if (mem_total_bytes > MAX_MEM) mem_total_bytes = MAX_MEM;
    if (mem_total_bytes < 8 * 1024 * 1024) panic("Se requieren al menos 8 MB de RAM");

    nframes = mem_total_bytes / PAGE_SIZE;
    frames_first = FRAMES_START / PAGE_SIZE;
    frames_total = nframes - frames_first;
    frames_used = 0;
    /* los marcos por debajo de 4 MB pertenecen al kernel: se marcan ocupados */
    for (u32 i = 0; i < frames_first; i++) frame_bitmap[i / 32] |= 1u << (i % 32);
}

int frame_is_used(u32 i) { return (frame_bitmap[i / 32] >> (i % 32)) & 1; }

u32 frame_alloc(void) {
    u32 f = irq_save();
    for (u32 i = frames_first; i < nframes; i++) {
        if (!frame_is_used(i)) {
            frame_bitmap[i / 32] |= 1u << (i % 32);
            frames_used++;
            irq_restore(f);
            u32 addr = i * PAGE_SIZE;
            memset((void*)addr, 0, PAGE_SIZE);
            return addr;
        }
    }
    irq_restore(f);
    return 0;
}

void frame_free(u32 addr) {
    u32 i = addr / PAGE_SIZE;
    if (i < frames_first || i >= nframes) return;
    u32 f = irq_save();
    if (frame_is_used(i)) {
        frame_bitmap[i / 32] &= ~(1u << (i % 32));
        frames_used--;
    }
    irq_restore(f);
}

/* ------------------------------ Paginacion ------------------------------- */
void load_cr3(u32* pd) { __asm__ volatile("mov %0, %%cr3" :: "r"(pd) : "memory"); }
u32* kernel_pd_get(void) { return kernel_pd; }

void paging_init(void) {
    u32 ntables = (mem_total_bytes + 0x3FFFFF) / 0x400000;
    for (u32 t = 0; t < ntables; t++) {
        for (u32 j = 0; j < 1024; j++) {
            u32 addr = (t * 1024 + j) * PAGE_SIZE;
            kernel_pts[t][j] = addr < mem_total_bytes ? (addr | PTE_PRESENT | PTE_WRITE) : 0;
        }
        kernel_pd[t] = (u32)kernel_pts[t] | PTE_PRESENT | PTE_WRITE;
    }
    kernel_pts[0][0] = 0;   /* pagina 0 sin mapear: detecta accesos a punteros NULL */

    load_cr3(kernel_pd);
    u32 cr0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000000;      /* bit PG: activar paginacion */
    __asm__ volatile("mov %0, %%cr0" :: "r"(cr0));
}

u32* vmm_create_space(void) {
    u32* pd = (u32*)frame_alloc();
    if (!pd) return NULL;
    for (int i = 0; i < 1024; i++) pd[i] = kernel_pd[i];   /* comparte el kernel */
    return pd;
}

void vmm_destroy_space(u32* pd) {
    if (!pd || pd == kernel_pd) return;
    for (int i = USER_BASE >> 22; i < 1024; i++) {
        if ((pd[i] & PTE_PRESENT) && pd[i] != kernel_pd[i]) {
            u32* pt = (u32*)(pd[i] & ~0xFFF);
            for (int j = 0; j < 1024; j++)
                if (pt[j] & PTE_PRESENT) frame_free(pt[j] & ~0xFFF);
            frame_free((u32)pt);
        }
    }
    frame_free((u32)pd);
}

int vmm_map(u32* pd, u32 vaddr, u32 paddr, u32 flags) {
    u32 pdi = vaddr >> 22, pti = (vaddr >> 12) & 0x3FF;
    if (!(pd[pdi] & PTE_PRESENT)) {
        u32 pt = frame_alloc();
        if (!pt) return 0;
        pd[pdi] = pt | PTE_PRESENT | PTE_WRITE | PTE_USER;
    }
    u32* pt = (u32*)(pd[pdi] & ~0xFFF);
    pt[pti] = (paddr & ~0xFFF) | flags;
    __asm__ volatile("invlpg (%0)" :: "r"(vaddr) : "memory");
    return 1;
}

/* Recorre el directorio y la tabla de paginas como lo hace la MMU */
int vmm_translate(u32* pd, u32 vaddr, u32* paddr, u32* pde, u32* pte) {
    u32 d = pd[vaddr >> 22];
    if (pde) *pde = d;
    if (pte) *pte = 0;
    if (!(d & PTE_PRESENT)) return 0;
    u32 t = ((u32*)(d & ~0xFFF))[(vaddr >> 12) & 0x3FF];
    if (pte) *pte = t;
    if (!(t & PTE_PRESENT)) return 0;
    if (paddr) *paddr = (t & ~0xFFF) | (vaddr & 0xFFF);
    return 1;
}

/* Manejador de fallos de pagina (excepcion 14) */
u32 page_fault_handler(struct regs* r) {
    u32 addr;
    __asm__ volatile("mov %%cr2, %0" : "=r"(addr));   /* CR2 = direccion que fallo */
    page_faults_total++;
    process_t* p = current ? current->proc : NULL;

    /* Paginacion bajo demanda: direccion valida de la region del proceso */
    if (p && p->user && p->pd && !(r->err_code & 1) &&
        addr >= USER_BASE && addr < USER_BASE + p->mem_limit_pages * PAGE_SIZE) {
        u32 frame = frame_alloc();
        if (frame && vmm_map(p->pd, addr & ~0xFFF, frame, PTE_PRESENT | PTE_WRITE | PTE_USER)) {
            p->page_faults++;
            p->pages_used++;
            return (u32)r;                  /* se reintenta la instruccion */
        }
        kprintc(C_LRED, "\n[pid %d %s] Sin memoria fisica libre\n", p->pid, p->name);
    }

    if (p && p->user) {
        kprintc(C_LRED, "\n[pid %d %s] Fallo de segmentacion: acceso invalido a 0x%x (EIP=0x%x).\n"
                        "  Proceso terminado por el kernel.\n", p->pid, p->name, addr, r->eip);
        process_terminate_all(p);
        return schedule(r);
    }
    panic("Fallo de pagina en el kernel: direccion 0x%x, EIP=0x%x, error=0x%x",
          addr, r->eip, r->err_code);
}

/* ---------------------- Heap del kernel (first-fit) ----------------------
 * Lista enlazada de bloques ordenados por direccion. kmalloc busca el primer
 * bloque libre suficiente y lo divide; kfree lo libera y fusiona vecinos libres. */
typedef struct block {
    u32 size;
    u32 free;
    struct block* next;
    u32 magic;
} block_t;
#define HEAP_MAGIC 0x4D495354   /* "MIST" */
static block_t* heap_head;

void heap_init(void) {
    heap_head = (block_t*)KHEAP_START;
    heap_head->size = KHEAP_END - KHEAP_START - sizeof(block_t);
    heap_head->free = 1;
    heap_head->next = NULL;
    heap_head->magic = HEAP_MAGIC;
}

void* kmalloc(u32 size) {
    if (!size) return NULL;
    size = (size + 15) & ~15u;
    u32 f = irq_save();
    for (block_t* b = heap_head; b; b = b->next) {
        if (!b->free || b->size < size) continue;
        if (b->size >= size + sizeof(block_t) + 16) {      /* dividir el bloque */
            block_t* nb = (block_t*)((u8*)(b + 1) + size);
            nb->size = b->size - size - sizeof(block_t);
            nb->free = 1;
            nb->next = b->next;
            nb->magic = HEAP_MAGIC;
            b->next = nb;
            b->size = size;
        }
        b->free = 0;
        heap_used += b->size;
        heap_allocs++;
        irq_restore(f);
        return b + 1;
    }
    irq_restore(f);
    return NULL;
}

void kfree(void* p) {
    if (!p) return;
    block_t* b = (block_t*)p - 1;
    if (b->magic != HEAP_MAGIC || b->free) return;
    u32 f = irq_save();
    b->free = 1;
    heap_used -= b->size;
    heap_frees++;
    for (block_t* c = heap_head; c; c = c->next)          /* fusionar vecinos */
        while (c->free && c->next && c->next->free) {
            c->size += sizeof(block_t) + c->next->size;
            c->next = c->next->next;
        }
    irq_restore(f);
}

u32 heap_free_bytes(void) {
    u32 total = 0;
    u32 f = irq_save();
    for (block_t* b = heap_head; b; b = b->next) if (b->free) total += b->size;
    irq_restore(f);
    return total;
}

u32 heap_block_count(void) {
    u32 n = 0;
    u32 f = irq_save();
    for (block_t* b = heap_head; b; b = b->next) n++;
    irq_restore(f);
    return n;
}
