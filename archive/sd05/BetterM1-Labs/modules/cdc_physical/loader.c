/* Hosted f2 loader. The entire guest reservation is part of the checked PLUS file. */
#include "fatfs_diskio.h"
#include "ff.h"
#include "elf_loader.h"
#include "module_abi.h"
#include <string.h>
#if !FF_FS_READONLY || FF_USE_LFN || FF_FS_EXFAT || defined(D_WRITE)
#error read-only FAT32 only
#endif
#define BASE 0x015e4000u
#define LIMIT 0xdfe0u
#define CANARY 0xa6u
#define reservation ((uint8_t *)0x415e3fe0u)
#define guest (reservation+32)
extern uint32_t d_host_count(void);
extern int d_host_read(uint32_t,uint32_t,uint8_t *);
extern int32_t yl_hosted_model_invoke(uint32_t,const struct yl_api *,uint8_t *);
static FATFS fs;
static FIL file;
static struct yi_elf_plan plan;
static uint8_t scratch[512];
static int status(void *ctx) {
    uint32_t *r=ctx;
    return r[3] || r[10] ? BLOCKDEV_IO : 0;
}
static int read_one(void *ctx,uint32_t lba,uint8_t *dst) {
    uint32_t *r=ctx;
    if (status(ctx) || ++r[30]>1024u) return BLOCKDEV_IO;
    return d_host_read(lba,1,dst);
}
static int deny(void *ctx,uint32_t lba,const uint8_t *src) {
    (void)ctx; (void)lba; (void)src; return BLOCKDEV_READONLY;
}
static int read_at(void *ctx,uint32_t off,void *dst,uint32_t n) {
    FIL *fp=ctx;
    UINT got=0;
    if (off>f_size(fp) || n>f_size(fp)-off) return -1;
    if (f_tell(fp)!=off && (f_lseek(fp,off) || f_tell(fp)!=off)) return -1;
    return f_read(fp,dst,n,&got)!=FR_OK || got!=n;
}
static int guards(void) {
    volatile uint8_t *p=guest;
    for (int i=0;i<32;i++)
        if (((volatile uint8_t *)reservation)[i]!=CANARY || p[LIMIT+i]!=CANARY || p[0x10000+i]!=CANARY) return 0;
    return 1;
}
static int enter(uint32_t *r) {
    static const struct yl_api api={YL_ABI,sizeof(struct yl_api),0,0,0};
    if (!guards() || status(r)) return 9;
    /* Writes use the 4 alias. As in f2 plus_load, invalidate both cached
       views, then flush I-cache. No write through the low fetch view. */
    uint32_t zero=0;
    __asm__ volatile("mcr p15,0,%0,c7,c10,4"::"r"(zero):"memory");
    void (*drop)(uint32_t,uint32_t)=(void (*)(uint32_t,uint32_t))0x2ce8u;
    drop(BASE+0xc0000000u,BASE+0xc000ffffu);
    drop(BASE,BASE+0xffffu);
    ((void (*)(void))0x2d40u)();
    const volatile uint8_t *fetch=(const volatile uint8_t *)BASE;
    for (unsigned i=0;i<plan.segment[0].memory_size;i++)
        if (fetch[i]!=guest[i]) return 10;
    r[33]=1;
    r[34]=(uint32_t)yl_hosted_model_invoke(BASE,&api,guest+0x10000);
    r[35]=guards();
    if (!r[35]) return 11;
    return r[34]==D_EXPECTED ? 0 : 12;
}
int d_fat_run(uint32_t *r) {
    static const blockdev_ops_t ops={read_one,deny,status,status};
    static const struct yi_elf_range allowed={BASE,LIMIT};
    static const struct yi_elf_alias alias={BASE+0x40000000u,BASE,LIMIT};
    const struct yi_elf_map map={&allowed,1,0,0,&alias,1};
    const struct yi_elf_ram ram={guest,{BASE,LIMIT}};
    const struct yi_elf_reader reader={read_at,&file,D_ELF_SIZE};
    blockdev_t dev;
    int result=1,opened=0;
    r[16]=D_ELF_CRC; r[17]=D_ELF_SIZE; r[32]=0x32475845u;
    if ((uintptr_t)guest!=0x415e4000u || blockdev_init(&dev,&ops,r,d_host_count())) return result;
    memset(reservation,CANARY,0x10040);
    fatfs_diskio_bind(&dev);
    if ((r[18]=f_mount(&fs,"0:",1))!=FR_OK) goto done;
    r[19]=fs.fs_type;
    result=2;
    if (fs.fs_type!=FS_FAT32) goto done;
    result=3;
    if ((r[24]=f_open(&file,"0:/TEST.ELF",FA_READ))!=FR_OK) goto done;
    opened=1;
    result=4;
    if ((r[25]=f_size(&file))!=D_ELF_SIZE) goto done;
    result=5;
    if ((r[26]=yi_elf_load(&reader,D_ELF_CRC,&map,&ram,&plan))) goto done;
    r[27]=plan.count; r[28]=plan.entry;
    result=6;
    if (plan.count!=2 || plan.entry!=BASE || plan.segment[0].vaddr!=BASE) goto done;
    for (unsigned i=0;i<2;i++) {
        const struct yi_elf_segment *s=&plan.segment[i];
        if (s->flags!=5+i || s->vaddr!=s->address+(i?0x40000000u:0u) ||
            (s->address&31u) || (i && s->address<BASE+plan.segment[0].memory_size)) goto done;
        const uint8_t *bytes=guest+(s->address-BASE);
        for (uint32_t p=0;p<s->file_size;) {
            uint32_t n=s->file_size-p;
            if (n>sizeof scratch) n=sizeof scratch;
            if (read_at(&file,s->file_offset+p,scratch,n) || memcmp(scratch,bytes+p,n)) goto done;
            p+=n;
        }
        for (uint32_t p=s->file_size;p<s->memory_size;p++) if (bytes[p]) goto done;
        ++r[29];
    }
    result=0;
done:
    if (opened && (r[31]=f_close(&file)) && !result) result=7;
    if (f_mount(NULL,"0:",0) && !result) result=8;
    fatfs_diskio_bind(NULL);
    return result ? result : enter(r);
}
