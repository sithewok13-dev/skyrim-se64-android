/* One-time preflight for HOST JIT cache objects, before dlopen/constructors.
 * This does not touch guest state or the instruction/dispatch fast path. */
#ifndef SE_TLS_DLOPEN64_H
#define SE_TLS_DLOPEN64_H
#if defined(__APPLE__)
/* Added (iOS): the body objects are Mach-O images there (no ELF, no <elf.h>).
 * Mach-O thread-locals are always reached through TLV descriptors (no static
 * TLS block that a late dlopen could overflow), so the check only has to
 * accept a well-formed 64-bit arm64 dylib/bundle and refuse anything else. */
#include <mach-o/loader.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
static inline int se_tls_dlopen_safe64(int fd){
 struct stat st;if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_size<=0||(uintmax_t)st.st_size>SIZE_MAX)return -1;
 struct mach_header_64 h;size_t n=(size_t)st.st_size;
 if(n<sizeof h||pread(fd,&h,sizeof h,0)!=(ssize_t)sizeof h)return -1;
 if(h.magic!=MH_MAGIC_64||h.cputype!=CPU_TYPE_ARM64||(h.filetype!=MH_DYLIB&&h.filetype!=MH_BUNDLE))return -1;
 if(!h.ncmds||h.sizeofcmds>n-sizeof h)return -1;
 return 0;
}
#else
#include <elf.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
static inline int se_tls_elf_safe64(const unsigned char *p,size_t n){
 Elf64_Ehdr h;if(n<sizeof h)return -1;memcpy(&h,p,sizeof h);
 if(memcmp(h.e_ident,"\177ELF\2\1\1",7)||h.e_type!=ET_DYN||
    (h.e_machine!=EM_X86_64&&h.e_machine!=EM_AARCH64)||
    !h.e_phnum||!h.e_shnum||h.e_phentsize!=sizeof(Elf64_Phdr)||h.e_shentsize!=sizeof(Elf64_Shdr))return -1;
 if(h.e_phoff>n||(size_t)h.e_phnum>(n-h.e_phoff)/sizeof(Elf64_Phdr)||
    h.e_shoff>n||(size_t)h.e_shnum>(n-h.e_shoff)/sizeof(Elf64_Shdr))return -1;
 for(unsigned i=0;i<h.e_phnum;++i){Elf64_Phdr ph;memcpy(&ph,p+h.e_phoff+i*sizeof ph,sizeof ph);
  if(ph.p_type!=PT_DYNAMIC)continue;
  if(ph.p_offset>n||ph.p_filesz>n-ph.p_offset||ph.p_filesz%sizeof(Elf64_Dyn))return -1;
  for(uint64_t j=0;j<ph.p_filesz;j+=sizeof(Elf64_Dyn)){Elf64_Dyn d;memcpy(&d,p+ph.p_offset+j,sizeof d);
   if(d.d_tag==DT_NULL)break;if(d.d_tag==DT_FLAGS&&(d.d_un.d_val&DF_STATIC_TLS))return -1;}
 }
 for(unsigned i=0;i<h.e_shnum;++i){Elf64_Shdr s;memcpy(&s,p+h.e_shoff+i*sizeof s,sizeof s);
  if(s.sh_type!=SHT_RELA&&s.sh_type!=SHT_REL)continue;
  size_t stride=s.sh_type==SHT_RELA?sizeof(Elf64_Rela):sizeof(Elf64_Rel);
  if(s.sh_entsize!=stride||s.sh_size%stride||s.sh_offset>n||s.sh_size>n-s.sh_offset)return -1;
  for(uint64_t j=0;j<s.sh_size;j+=stride){Elf64_Rel r;memcpy(&r,p+s.sh_offset+j,sizeof r);uint32_t k=(uint32_t)ELF64_R_TYPE(r.r_info);
   if(h.e_machine==EM_X86_64?(k==18||k==22||k==23):((k>=539&&k<=559)||k==1030))return -1;}
 }
 return 0;
}
static inline int se_tls_dlopen_safe64(int fd){
 struct stat st;if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_size<=0||(uintmax_t)st.st_size>SIZE_MAX)return -1;
 size_t n=(size_t)st.st_size;void *p=mmap(NULL,n,PROT_READ,MAP_PRIVATE,fd,0);if(p==MAP_FAILED)return -1;
 int rc=se_tls_elf_safe64(p,n);munmap(p,n);return rc;
}
#endif /* __APPLE__ */
#endif
