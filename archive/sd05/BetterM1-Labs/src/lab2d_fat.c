/* No physical writes via FatFs. Only a verified, bounded file is parsed.
 * ELF addresses describe the offline fixture, never live memory. */
#include "fatfs_diskio.h"
#include "ff.h"
#include "elf_loader.h"
#include <string.h>
#if !FF_FS_READONLY || FF_USE_LFN || FF_FS_EXFAT
#error expected the short name, read-only FAT profile
#endif
extern uint32_t d_host_count(void);
extern int d_host_read(uint32_t lba,uint32_t count,uint8_t *dst);
static int read_one(void *ctx,uint32_t lba,uint8_t *dst) {
    uint32_t *r=ctx;
    if (r[10] || r[3] || ++r[30]>512) return BLOCKDEV_IO;
    return d_host_read(lba,1,dst);
}
static int deny(void *ctx,uint32_t lba,const uint8_t *src) {
    (void)ctx; (void)lba; (void)src; return BLOCKDEV_READONLY;
}
static int status(void *ctx) {
    uint32_t *r=ctx;
    return r[10] || r[3] ? BLOCKDEV_IO : 0;
}
static int read_at(void *ctx,uint32_t off,void *dst,uint32_t n) {
    FIL *fp=ctx; UINT got=0;
    if (off>f_size(fp) || n>f_size(fp)-off) return -1;
    if (f_tell(fp)!=off && (f_lseek(fp,off)!=FR_OK || f_tell(fp)!=off)) return -1;
    return f_read(fp,dst,n,&got)!=FR_OK || got!=n;
}
static FATFS fs;
static FIL file;
static struct yi_elf_plan plan;
static uint8_t isolated[0x5000];
static uint8_t scratch[512];
int d_fat_run(uint32_t *r) {
    static const blockdev_ops_t ops={read_one,deny,status,status};
    static const struct yi_elf_range allow={0,sizeof isolated};
    const struct yi_elf_map map={&allow,1,0,0,0,0};
    const struct yi_elf_ram ram={isolated,{0,sizeof isolated}};
    blockdev_t dev;
    DIR dir; FILINFO info;
    int result=1,opened=0;
    r[16]=D_ELF_CRC; r[17]=D_ELF_SIZE;
    if (blockdev_init(&dev,&ops,r,d_host_count())) return result;
    fatfs_diskio_bind(&dev);
    if ((r[18]=f_mount(&fs,"0:",1))!=FR_OK) goto done;
    r[19]=fs.fs_type; r[20]=fs.csize; r[21]=fs.volbase;
    result=2;
    if (fs.fs_type!=FS_FAT32 || (r[22]=f_opendir(&dir,"0:/"))!=FR_OK) goto done;
    for (unsigned i=0;i<256;++i) {
        r[22]=f_readdir(&dir,&info);
        if (r[22] || !info.fname[0]) break;
        ++r[23];
    }
    if (f_closedir(&dir)!=FR_OK || r[22]) goto done;
    result=3;
    if ((r[24]=f_open(&file,"0:/MAIN.ELF",FA_READ))!=FR_OK) goto done;
    opened=1; r[25]=f_size(&file);
    result=4;
    if (r[25]!=D_ELF_SIZE) goto done;
    const struct yi_elf_reader reader={read_at,&file,D_ELF_SIZE};
    result=5;
    if ((r[26]=yi_elf_load(&reader,D_ELF_CRC,&map,&ram,&plan))!=YI_ELF_OK) goto done;
    r[27]=plan.count; r[28]=plan.entry;
    result=6;
    for (unsigned i=0;i<plan.count;++i) {
        const struct yi_elf_segment *seg=&plan.segment[i];
        for (uint32_t p=0;p<seg->file_size;) {
            uint32_t n=seg->file_size-p;
            if (n>sizeof scratch) n=sizeof scratch;
            if (read_at(&file,seg->file_offset+p,scratch,n) ||
                memcmp(scratch,isolated+seg->address+p,n)) goto done;
            p+=n;
        }
        for (uint32_t p=seg->file_size;p<seg->memory_size;++p)
            if (isolated[seg->address+p]) goto done;
        ++r[29];
    }
    result=0;
done:
    if (opened && (r[31]=f_close(&file))!=FR_OK && !result) result=7;
    if (f_mount(NULL,"0:",0)!=FR_OK && !result) result=8;
    fatfs_diskio_bind(NULL);
    return result;
}
