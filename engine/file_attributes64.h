/* Bounded GetFileAttributesExA on explicitly mapped, owned POSIX roots.
 * Standard level only; exact-case ASCII DOS paths. Optional logical cwd is
 * joined without changing the native process cwd. No ACL/ADS/reparse/Unicode
 * implementation. Native regular files map to ARCHIVE plus mode READONLY;
 * directories to DIRECTORY. Creation time is unsupported and zero. Times are
 * actual stat atime/mtime in FILETIME units, not fabricated oracle metadata.
 */
#ifndef SE64_FILE_ATTRIBUTES64_H
#define SE64_FILE_ATTRIBUTES64_H
#include "directory64.h"
#include "save_scope64.h"
#include <stdio.h>
#if defined(__APPLE__)
/* Added (iOS): Darwin's struct stat names the POSIX.1-2008 timespec members
 * st_atimespec / st_mtimespec / st_ctimespec (same struct timespec). Every
 * file header that reads them includes this one first. */
#include <sys/stat.h>
#ifndef st_atim
#define st_atim st_atimespec
#define st_mtim st_mtimespec
#define st_ctim st_ctimespec
#endif
#endif
typedef struct{const SeFolders64*folders;const char*guest_cwd;}SeFileAttributes64;
static inline int se_filetime_posix(int64_t seconds,long nanos,uint64_t*out){
 const int64_t epoch=INT64_C(11644473600);
 if(seconds < -epoch||seconds>INT64_MAX-epoch||nanos<0||nanos>=1000000000)return 0;
 uint64_t ticks=(uint64_t)(seconds+epoch),fraction=(uint64_t)nanos/100;
 if(ticks>(UINT64_MAX-fraction)/UINT64_C(10000000))return 0;
 *out=ticks*UINT64_C(10000000)+fraction;return 1;
}
/* Shared resolution: 1 with entry filled, 0 after a modeled Win32 error (error set), or c->error. */
static inline int se_file_attributes_stat(SeCpu*c,const SeFileAttributes64*state,uint64_t guest,struct stat*out,uint32_t*win_error){
 char path[260];size_t n;*win_error=0;
 int overlay=__atomic_load_n(&se_data_overlay64.armed,__ATOMIC_ACQUIRE)!=0;
 for(n=0;n<sizeof(path);++n){if(guest+n<guest)return c->error=SE_MEMORY;path[n]=(char)se_load(c,guest+n,1);if(c->error)return c->error;if(!path[n])break;}
 if(!n||n==sizeof(path)){if(overlay){*win_error=n?206:3;return 0;}return c->error=SE_TARGET;}
 if(!(n>=3&&path[1]==':'&&(path[2]=='\\'||path[2]=='/'))){
  const char*cwd=state->guest_cwd;size_t k=cwd?strnlen(cwd,260):260;
  if(k<3||k>=260||cwd[1]!=':'||cwd[2]!='\\'||cwd[k-1]=='\\'||path[0]=='\\'||path[0]=='/'||strchr(path,':')||n+1>=260-k){
   if(overlay){*win_error=123;return 0;}
   return c->error=SE_TARGET;
  }
  memmove(path+k+1,path,n+1);memcpy(path,cwd,k);path[k]='\\';
 }
 /* Save-path read policy: read-only probes inside the declared Skyrim profile must be inside the readable scope. */
 if(se_save_scope_route64(c,path,SE_SAVE_PATH_READ))return c->error=SE_TARGET,-1;
 char leaf[260];uint32_t error;int fd=se_folder_parent_path(c,state->folders,path,leaf,&error);
 if(c->error){
  if(overlay&&c->error==SE_TARGET&&!se_save_path_profile64(path)){
   static unsigned overlay_miss_logs;
   if(++overlay_miss_logs<=64)fprintf(stderr,"se_file_attributes_overlay_miss path=%s\n",path);
   c->error=0;*win_error=3;return 0;
  }
  return -1;
 }
 if(fd<0){*win_error=error;return 0;}
 int result=fstatat(fd,leaf,out,AT_SYMLINK_NOFOLLOW);int native_error=errno;close(fd);
 if(result){error=native_error==ENOENT?2:se_directory_error(native_error);if(!error)return c->error=SE_TARGET,-1;*win_error=error;return 0;}
 if(!S_ISREG(out->st_mode)&&!S_ISDIR(out->st_mode))return c->error=SE_TARGET,-1;
 return 1;
}
static inline uint32_t se_file_attributes_word(const struct stat*entry){
 /* Declared NTFS-install profile: installed regular files carry ARCHIVE (0x20);
  * READONLY (0x1) is added when no write bit is set. The original plugin scan
  * keeps only entries with ARCHIVE|NORMAL, so READONLY alone drops all ESMs. */
 if(S_ISDIR(entry->st_mode))return 16;
 return 32u|((entry->st_mode&0222)?0u:1u);
}
static inline int se_file_attributes_ex_a_import(SeCpu*c,const SeFileAttributes64*state){
 uint64_t guest=se_winarg(c,0),level=se_winarg(c,1),out=se_winarg(c,2);if(c->error)return c->error;
 if(!state||!state->folders||!guest)return c->error=SE_TARGET;
 if((uint32_t)level){se_win_error(c,87);return c->error?c->error:se_crt_return(c,0);}
 struct stat entry;uint32_t error;int found=se_file_attributes_stat(c,state,guest,&entry,&error);if(c->error)return c->error;
 if(!found){se_win_error(c,error);return c->error?c->error:se_crt_return(c,0);}
 uint64_t access,write;
 if(!se_filetime_posix(entry.st_atim.tv_sec,entry.st_atim.tv_nsec,&access)||!se_filetime_posix(entry.st_mtim.tv_sec,entry.st_mtim.tv_nsec,&write)||entry.st_size<0)return c->error=SE_TARGET;
 uint64_t size=S_ISREG(entry.st_mode)?(uint64_t)entry.st_size:0;
 uint32_t attributes=se_file_attributes_word(&entry);
 if(!se_ptr(c,out,36,1))return c->error;
 se_store(c,out,attributes,4);se_store(c,out+4,0,8);se_store(c,out+12,access,8);se_store(c,out+20,write,8);
 se_store(c,out+28,size>>32,4);se_store(c,out+32,(uint32_t)size,4);
 return c->error?c->error:se_crt_return(c,1);
}
/* GetFileAttributesA: same resolution; INVALID_FILE_ATTRIBUTES (0xffffffff) plus LastError on failure. */
static inline int se_file_attributes_a_import(SeCpu*c,const SeFileAttributes64*state){
 uint64_t guest=se_winarg(c,0);if(c->error)return c->error;
 if(!state||!state->folders||!guest)return c->error=SE_TARGET;
 struct stat entry;uint32_t error;int found=se_file_attributes_stat(c,state,guest,&entry,&error);if(c->error)return c->error;
 if(!found){se_win_error(c,error);return c->error?c->error:se_crt_return(c,UINT32_C(0xffffffff));}
 return se_crt_return(c,se_file_attributes_word(&entry));
}
#endif
