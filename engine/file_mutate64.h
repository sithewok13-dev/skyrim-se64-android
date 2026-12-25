/* round21:se64-glm-files3 file-system mutations and metadata.
 * DeleteFileA, MoveFileA, SetFileAttributesA mutate native entries only under
 * mappings flagged SeFolder64.writable; read-only mapped roots (the GOG Data
 * install) answer ERROR_ACCESS_DENIED exactly like Windows read-only media
 * once the file itself is confirmed present. Paths resolve through the
 * CreateDirectoryA mapping (ASCII casefold, declared cwd join, longest
 * prefix, O_NOFOLLOW component walk). A file with a live SeFile64 handle is
 * an explicit stop: Win32 share modes of the open profile deny the delete or
 * move, and the distinct error codes are not modelled (cf. file_handles64.h).
 * MoveFileA uses atomic no-replace rename and stops on live directory children.
 * SetEndOfFile/SetFileTime need a CREATE_ALWAYS writer handle; reader handles
 * fail ERROR_ACCESS_DENIED. Creation-time writes stop (native roots expose no
 * birth time). GetFileInformationByHandle(Ex) follow the declared
 * GetFileAttributesEx metadata profile (creation 0, DIRECTORY/READONLY/
 * NORMAL) with real native dev/ino/nlink/ctimes; FileStandardInfo
 * AllocationSize is EndOfFile rounded up to the native st_blksize.
 * GetFullPathNameA is the declared Win32 normalizer: separator collapse,
 * "." dropped / ".." popped (not past the drive root, trailing separator
 * preserved incl. after a final "." or ".."), drive-relative names join the
 * declared cwd drive only, single-"\\" is current-drive rooted, UNC and other
 * drives stop. Documented length rules: buffer NULL -> required size
 * including NUL; too small -> that same required size with LastError
 * untouched; success -> length without NUL. lpFilePart is NULL for a path
 * ending in a separator. _wstat64 fills the 56-byte x64 _stat64 layout with
 * the _stat64i32 UCRT field profile (drive dev/rdev, ino/uid/gid 0, nlink 1,
 * exec extensions, creation -1) but full 64-bit sizes; failures set CRT
 * errno (ENOENT/EACCES) and return -1. _makepath_s composes
 * drive:\dir\name.ext (one drive letter plus ':', separator appended after
 * dir unless already trailing, '.' before ext unless present) all-or-nothing
 * with ERANGE. Non-ASCII, reserved characters and out-of-profile inputs stop. */
#ifndef SE64_FILE_MUTATE64_H
#define SE64_FILE_MUTATE64_H
#include "file_handles64.h"
#include "save_scope64.h"
#include "crt.h"
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
typedef struct{const SeFolders64*folders;const char*guest_cwd;SeFile64*handles;}SeFileMutate64;
#include <limits.h>
#include <sys/syscall.h>
#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE 1u /* <stdio.h> only defines it with _GNU_SOURCE/_GNU sources */
#endif
/* round21:se64-glm-revfix Atomic no-replace rename. The old fstatat-then-
 * renameat pair silently overwrote a destination created in between (UCRT
 * rename/MoveFileExW without REPLACE_EXISTING fails EEXIST instead).
 * renameat2(RENAME_NOREPLACE) is used where the kernel/filesystem provides it;
 * regular files fall back to link+unlink: link creation atomically refuses an
 * existing destination, although the two-name move is not atomic. Returns 0
 * moved, 1 destination existed, -1 with errno on another native failure. */
static inline int se_rename_noreplace(int old_parent,const char*old_leaf,int new_parent,const char*new_leaf,int source_is_dir){
#if defined(__APPLE__)
 /* Added (iOS): no renameat2; Darwin's renameatx_np(RENAME_EXCL) is the same
  * atomic no-replace rename, for folders too (APFS supports it). */
 if(!renameatx_np(old_parent,old_leaf,new_parent,new_leaf,RENAME_EXCL))return 0;
 if(errno==EEXIST)return 1;
 if(errno!=EINVAL&&errno!=ENOTSUP)return -1; /* flag unsupported by the volume: fall through */
#endif
#ifdef SYS_renameat2
 if(!syscall(SYS_renameat2,old_parent,old_leaf,new_parent,new_leaf,(unsigned int)RENAME_NOREPLACE))return 0;
 if(errno==EEXIST)return 1;
 if(errno!=EINVAL&&errno!=ENOSYS&&errno!=EOPNOTSUPP)return -1; /* flag/kernel unsupported: fall through */
#endif
 if(source_is_dir){errno=ENOSYS;return -1;} /* no atomic dir no-replace without renameat2: caller stops */
 if(linkat(old_parent,old_leaf,new_parent,new_leaf,0))return errno==EEXIST?1:-1;
 if(!unlinkat(old_parent,old_leaf,0))return 0;
 {int keep=errno;unlinkat(new_parent,new_leaf,0);errno=keep;return -1;} /* roll the link back */
}
/* round21:se64-glm-revfix 1 when a live SeFile64 handle refers to an entry
 * BELOW the directory old_parent/old_leaf (Windows keeps such a directory
 * unrenamable; the plain guard only looked at the directory itself). Paths
 * come from /proc/self/fd, the host's own view of the open descriptors.
 * 0 when nothing is open below it, -1 when /proc cannot answer. */
static inline int se_rename_open_below(SeFile64*s,int parent,const char*leaf){
 if(!s||!s->count)return 0;
 char link[64],directory[PATH_MAX],entry[PATH_MAX];
#if defined(__APPLE__)
 /* Added (iOS): no /proc/self/fd; F_GETPATH (PATH_MAX buffers) instead. */
 (void)link;if(fcntl(parent,F_GETPATH,directory)==-1)return -1;
 ssize_t n=(ssize_t)strlen(directory);
#else
 if(snprintf(link,sizeof link,"/proc/self/fd/%d",parent)>=(int)sizeof link)return -1;
 ssize_t n=readlink(link,directory,sizeof(directory)-1);
#endif
 if(n<0||n>=(ssize_t)sizeof(directory)-1)return -1;
 directory[n]=0;
 size_t used=(size_t)n;
 if(used+1+strlen(leaf)>=sizeof(directory))return -1;
 directory[used++]='/';strcpy(directory+used,leaf);used+=strlen(leaf);
 if(pthread_mutex_lock(&s->gate))return -1;
 int found=0;
 for(unsigned i=0;i<s->count&&!found;++i){
#if defined(__APPLE__)
  if(fcntl(s->files[i].fd,F_GETPATH,entry)==-1)continue;
  ssize_t m=(ssize_t)strlen(entry);
#else
  if(snprintf(link,sizeof link,"/proc/self/fd/%d",s->files[i].fd)>=(int)sizeof link)continue;
  ssize_t m=readlink(link,entry,sizeof(entry)-1);
#endif
  if(m<0||m>=(ssize_t)sizeof(entry)-1)continue;
  entry[m]=0;
  if(!strncmp(entry,directory,used)&&(entry[used]=='/'||!entry[used]))found=1; /* " (deleted)" still counts */
 }
 pthread_mutex_unlock(&s->gate);
 return found;
}
/* A failed guest return or TEB write must not follow a native mutation. */
static inline int se_mutate_preflight64(SeCpu*c){
 if(!se_ptr(c,c->r[4],8,0))return c->error;
 if(c->gs_base&&(c->gs_base>UINT64_MAX-0x68||!se_ptr(c,c->gs_base+0x68,4,1)))return c->error=SE_MEMORY;
 return 0;
}
/* Reads a Win32 ANSI path (259-byte profile) and joins the declared logical
 * cwd exactly like the GetFileAttributesExA provider. 1 ok, else c->error. */
static inline int se_mutate_read_path(SeCpu*c,const char*cwd,uint64_t guest,char path[260]){
 size_t n;
 for(n=0;n<260;++n){if(guest+n<guest)return c->error=SE_MEMORY,0;path[n]=(char)se_load(c,guest+n,1);if(c->error)return 0;if(!path[n])break;}
 if(!n||n==260)return c->error=SE_TARGET,0;
 if(!(n>=3&&path[1]==':'&&path[2]=='\\')){
  size_t k=cwd?strnlen(cwd,260):260;
  if(k<3||k>=260||cwd[1]!=':'||cwd[2]!='\\'||cwd[k-1]=='\\'||path[0]=='\\'||strchr(path,':')||n+1>=260-k)return c->error=SE_TARGET,0;
  memmove(path+k+1,path,n+1);memcpy(path,cwd,k);path[k]='\\';
 }
 return 1;
}
/* 1 when a live SeFile64 open refers to this native entry (caller checked existence). */
static inline int se_mutate_file_open(SeFile64*s,int parent,const char*leaf){
 if(!s)return 0;
 struct stat probe;
 if(fstatat(parent,leaf,&probe,AT_SYMLINK_NOFOLLOW))return 0;
 if(pthread_mutex_lock(&s->gate))return -1;
 int found=0;
 for(unsigned i=0;i<s->count;++i){struct stat entry;if(!fstat(s->files[i].fd,&entry)&&entry.st_dev==probe.st_dev&&entry.st_ino==probe.st_ino){found=1;break;}}
 pthread_mutex_unlock(&s->gate);return found;
}
static inline int se_delete_file_a_import(SeCpu*c,const SeFileMutate64*state){
 uint64_t path=se_winarg(c,0);if(c->error)return c->error;
 if(!state||!state->folders||!path)return c->error=SE_TARGET;
 char name[260];if(!se_mutate_read_path(c,state->guest_cwd,path,name))return c->error;
 if(se_save_scope_route64(c,name,SE_SAVE_PATH_MUTATE))return c->error;
 if(se_mutate_preflight64(c))return c->error;
 char leaf[260];uint32_t error;const SeFolder64*mapping;
 int parent=se_folder_parent_path_map(c,state->folders,name,leaf,&error,&mapping);if(c->error)return c->error;
 if(parent<0)return se_file64_return(c,0,error);
 struct stat entry;
 if(fstatat(parent,leaf,&entry,AT_SYMLINK_NOFOLLOW)){int native=errno;close(parent);
  error=native==ENOENT?2:native==ENOTDIR?3:se_directory_error(native);
  if(!error)return c->error=SE_TARGET;
  return se_file64_return(c,0,error);}
 if(!S_ISREG(entry.st_mode)&&!S_ISDIR(entry.st_mode)){close(parent);return c->error=SE_TARGET;}
 if(S_ISDIR(entry.st_mode)){close(parent);return se_file64_return(c,0,5);} /* DeleteFile never removes directories */
 if(!mapping->writable){close(parent);return se_file64_return(c,0,5);} /* read-only root */
 if(!(entry.st_mode&0222)){close(parent);return se_file64_return(c,0,5);} /* FILE_ATTRIBUTE_READONLY */
 int in_use=state->handles?se_mutate_file_open(state->handles,parent,leaf):0;
 if(in_use<0){close(parent);return c->error=SE_TRAP;}
 if(in_use){close(parent);return c->error=SE_TARGET;} /* live Win32 share mode; error code not modelled */
 int removed=unlinkat(parent,leaf,0);int native=errno;close(parent);
 if(removed){error=se_directory_error(native);if(!error)return c->error=SE_TARGET;return se_file64_return(c,0,error);}
 return se_crt_return(c,1);
}
static inline int se_move_file_a_import(SeCpu*c,const SeFileMutate64*state){
 uint64_t existing=se_winarg(c,0),target=se_winarg(c,1);if(c->error)return c->error;
 if(!state||!state->folders||!existing||!target)return c->error=SE_TARGET;
 char old_name[260],new_name[260];
 if(!se_mutate_read_path(c,state->guest_cwd,existing,old_name))return c->error;
 if(!se_mutate_read_path(c,state->guest_cwd,target,new_name))return c->error;
 if(se_save_scope_route64(c,old_name,SE_SAVE_PATH_MUTATE))return c->error;
 if(se_save_scope_route64(c,new_name,SE_SAVE_PATH_MUTATE))return c->error;
 if(se_mutate_preflight64(c))return c->error;
 char old_leaf[260],new_leaf[260];uint32_t error;const SeFolder64*old_map,*new_map;
 int old_parent=se_folder_parent_path_map(c,state->folders,old_name,old_leaf,&error,&old_map);if(c->error)return c->error;
 if(old_parent<0)return se_file64_return(c,0,error);
 struct stat source;
 if(fstatat(old_parent,old_leaf,&source,AT_SYMLINK_NOFOLLOW)){int native=errno;close(old_parent);
  error=native==ENOENT?2:native==ENOTDIR?3:se_directory_error(native);
  if(!error)return c->error=SE_TARGET;
  return se_file64_return(c,0,error);}
 if(!S_ISREG(source.st_mode)&&!S_ISDIR(source.st_mode)){close(old_parent);return c->error=SE_TARGET;}
 if(!old_map->writable){close(old_parent);return se_file64_return(c,0,5);} /* read-only source root */
 int new_parent=se_folder_parent_path_map(c,state->folders,new_name,new_leaf,&error,&new_map);
 if(c->error){close(old_parent);return c->error;}
 if(new_parent<0){close(old_parent);return se_file64_return(c,0,error);}
 if(!new_map->writable){close(old_parent);close(new_parent);return se_file64_return(c,0,5);} /* read-only destination root */
 struct stat destination;
 if(!fstatat(new_parent,new_leaf,&destination,AT_SYMLINK_NOFOLLOW)){close(old_parent);close(new_parent);return se_file64_return(c,0,183);} /* no REPLACE_EXISTING */
 else if(errno!=ENOENT){int native=errno;close(old_parent);close(new_parent);error=se_directory_error(native);if(!error)return c->error=SE_TARGET;return se_file64_return(c,0,error);}
 int in_use=state->handles?se_mutate_file_open(state->handles,old_parent,old_leaf):0;
 if(in_use<0){close(old_parent);close(new_parent);return c->error=SE_TRAP;}
 if(in_use){close(old_parent);close(new_parent);return c->error=SE_TARGET;}
 if(S_ISDIR(source.st_mode)&&state->handles){
  int below=se_rename_open_below(state->handles,old_parent,old_leaf);
  if(below){close(old_parent);close(new_parent);return c->error=SE_TARGET;}
 }
 int moved=se_rename_noreplace(old_parent,old_leaf,new_parent,new_leaf,S_ISDIR(source.st_mode)!=0);int native=errno;
 close(old_parent);close(new_parent);
 if(!moved)return se_crt_return(c,1);
 if(moved==1)return se_file64_return(c,0,183); /* raced destination remains intact */
 if(native==EXDEV||native==ENOSYS)return c->error=SE_TARGET; /* cross-volume copy / atomic directory rename unavailable */
 error=se_directory_error(native);if(!error)return c->error=SE_TARGET;
 return se_file64_return(c,0,error);
}
/* Declared profile: FILE_ATTRIBUTE_READONLY (1), NORMAL (0x80) or 0 only. */
static inline int se_set_file_attributes_a_import(SeCpu*c,const SeFileMutate64*state){
 uint64_t path=se_winarg(c,0);uint32_t attributes=(uint32_t)se_winarg(c,1);if(c->error)return c->error;
 if(!state||!state->folders||!path)return c->error=SE_TARGET;
 /* READONLY maps to the POSIX write bits; NORMAL, ARCHIVE and NOT_CONTENT_INDEXED carry no POSIX state
  * (the original sets ARCHIVE on Plugins.txt before rewriting it). Other bits stay explicit stops. */
 if(attributes&~(1u|0x20u|0x80u|0x2000u))return c->error=SE_TARGET;
 char name[260];if(!se_mutate_read_path(c,state->guest_cwd,path,name))return c->error;
 char leaf[260];uint32_t error;const SeFolder64*mapping;
 int parent=se_folder_parent_path_map(c,state->folders,name,leaf,&error,&mapping);if(c->error)return c->error;
 if(parent<0)return se_file64_return(c,0,error);
 struct stat entry;
 if(fstatat(parent,leaf,&entry,AT_SYMLINK_NOFOLLOW)){int native=errno;close(parent);
  error=native==ENOENT?2:native==ENOTDIR?3:se_directory_error(native);
  if(!error)return c->error=SE_TARGET;
  return se_file64_return(c,0,error);}
 if(!S_ISREG(entry.st_mode)&&!S_ISDIR(entry.st_mode)){close(parent);return c->error=SE_TARGET;}
 if(!mapping->writable){close(parent);return se_file64_return(c,0,5);}
 mode_t next=entry.st_mode&07777u;
 if(attributes&1u)next&=~(mode_t)0222u;else next|=0222u;
 int changed=fchmodat(parent,leaf,next,0);int native=errno;close(parent);
 if(changed){error=se_directory_error(native);if(!error)return c->error=SE_TARGET;return se_file64_return(c,0,error);}
 return se_crt_return(c,1);
}
/* Truncates at the writer's current position; LastError 6/5 on failure. */
static inline int se_set_end_of_file_import(SeCpu*c,SeFile64*s){
 uint64_t token=se_winarg(c,0);if(c->error)return c->error;
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;
 int index=se_file64_index(s,token);
 if(index<0){pthread_mutex_unlock(&s->gate);return se_file64_return(c,0,6);}
 if(!s->files[index].writer){pthread_mutex_unlock(&s->gate);return se_file64_return(c,0,5);}
 off_t current=lseek(s->files[index].fd,0,SEEK_CUR);
 int failed=current<0||ftruncate(s->files[index].fd,current);
 pthread_mutex_unlock(&s->gate);
 return failed?se_file64_return(c,0,5):se_crt_return(c,1);
}
static inline int se_mutate_time_from(uint64_t ticks,struct timespec*out){
 if(ticks>(uint64_t)INT64_MAX)return 0; /* signed FILETIME domain; the epoch shift then fits time_t */
 uint64_t seconds=ticks/UINT64_C(10000000),nanos=(ticks%UINT64_C(10000000))*100;
 out->tv_sec=(time_t)(seconds-UINT64_C(11644473600));out->tv_nsec=(long)nanos;
 return 1;
}
/* NULL outputs mean "no change" (UTIME_OMIT); a creation-time output stops. */
static inline int se_set_file_time_import(SeCpu*c,SeFile64*s){
 uint64_t token=se_winarg(c,0),out[3]={se_winarg(c,1),se_winarg(c,2),se_winarg(c,3)};if(c->error)return c->error;
 if(out[0])return c->error=SE_TARGET;
 struct timespec times[2];
 for(unsigned i=0;i<2;++i){
  if(out[1+i]){uint64_t ticks=se_load(c,out[1+i],8);if(c->error)return c->error;if(!se_mutate_time_from(ticks,&times[i]))return c->error=SE_TARGET;}
  else times[i].tv_sec=0,times[i].tv_nsec=UTIME_OMIT;
 }
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;
 int index=se_file64_index(s,token);
 if(index<0){pthread_mutex_unlock(&s->gate);return se_file64_return(c,0,6);}
 if(!s->files[index].writer){pthread_mutex_unlock(&s->gate);return se_file64_return(c,0,5);}
 int failed=futimens(s->files[index].fd,times);
 pthread_mutex_unlock(&s->gate);
 return failed?se_file64_return(c,0,5):se_crt_return(c,1);
}
/* BY_HANDLE_FILE_INFORMATION (52 bytes): attributes@0 creation@4 access@12
 * write@20 serial@28 sizeHigh@32 sizeLow@36 links@40 indexHigh@44 indexLow@48. */
static inline int se_get_file_information_by_handle_import(SeCpu*c,SeFile64*s){
 uint64_t token=se_winarg(c,0),info=se_winarg(c,1);if(c->error)return c->error;
 if(!info)return c->error=SE_TARGET;
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;
 int index=se_file64_index(s,token);
 if(index<0){pthread_mutex_unlock(&s->gate);return se_file64_return(c,0,6);}
 struct stat status;int failed=fstat(s->files[index].fd,&status);
 pthread_mutex_unlock(&s->gate);
 if(failed)return se_file64_return(c,0,5);
 if(status.st_size<0||(uint64_t)status.st_nlink>UINT32_MAX)return c->error=SE_TARGET;
 uint64_t access,write;
 if(!se_filetime_posix(status.st_atim.tv_sec,status.st_atim.tv_nsec,&access)||!se_filetime_posix(status.st_mtim.tv_sec,status.st_mtim.tv_nsec,&write))return c->error=SE_TARGET;
 uint64_t size=S_ISREG(status.st_mode)?(uint64_t)status.st_size:0;
 if(!se_ptr(c,info,52,1))return c->error;
 se_store(c,info,se_file_attributes_word(&status),4);se_store(c,info+4,0,8);
 se_store(c,info+12,access,8);se_store(c,info+20,write,8);
 se_store(c,info+28,(uint32_t)status.st_dev,4);
 se_store(c,info+32,(uint32_t)(size>>32),4);se_store(c,info+36,(uint32_t)size,4);
 se_store(c,info+40,(uint32_t)status.st_nlink,4);
 se_store(c,info+44,(uint32_t)((uint64_t)status.st_ino>>32),4);se_store(c,info+48,(uint32_t)status.st_ino,4);
 return c->error?c->error:se_crt_return(c,1);
}
/* Classes 0 (FileBasicInfo,40), 1 (FileStandardInfo,24), and
 * 17 (FileAlignmentInfo,4) for the declared device profile; short buffers
 * stop (the Win32 length error code is not pinned down by the documentation). */
static inline int se_get_file_information_by_handle_ex_import(SeCpu*c,SeFile64*s){
 uint64_t token=se_winarg(c,0),info=se_winarg(c,2);uint32_t class=(uint32_t)se_winarg(c,1),size=(uint32_t)se_winarg(c,3);if(c->error)return c->error;
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;
 int index=se_file64_index(s,token);
 if(index<0){pthread_mutex_unlock(&s->gate);return se_file64_return(c,0,6);} /* handle lookup precedes class validation */
 if(class==17){ /* FileAlignmentInfo: same device property enforced by ReadFileEx. */
  pthread_mutex_unlock(&s->gate);
  if(!info||size<4)return c->error=SE_TARGET;
  if(!se_ptr(c,c->r[4],8,0)||!se_ptr(c,info,4,1))return c->error;
  se_store(c,info,SE_FILE64_BUFFER_ALIGNMENT_MASK64,4);
  return c->error?c->error:se_crt_return(c,1);
 }
 if(class>1){pthread_mutex_unlock(&s->gate);return se_file64_return(c,0,87);}
 if(!info){pthread_mutex_unlock(&s->gate);return c->error=SE_TARGET;}
 if(size<(class==0?40u:24u)){pthread_mutex_unlock(&s->gate);return c->error=SE_TARGET;}
 struct stat status;int failed=fstat(s->files[index].fd,&status);
 pthread_mutex_unlock(&s->gate);
 if(failed)return se_file64_return(c,0,5);
 uint64_t access,write,change;
 if(!se_filetime_posix(status.st_atim.tv_sec,status.st_atim.tv_nsec,&access)||!se_filetime_posix(status.st_mtim.tv_sec,status.st_mtim.tv_nsec,&write)||!se_filetime_posix(status.st_ctim.tv_sec,status.st_ctim.tv_nsec,&change))return c->error=SE_TARGET;
 if(!se_ptr(c,info,class==0?40:24,1))return c->error;
 if(!class){
  se_store(c,info,0,8);se_store(c,info+8,access,8);se_store(c,info+16,write,8);se_store(c,info+24,change,8);
  se_store(c,info+32,se_file_attributes_word(&status),4);
 }else{
  uint64_t end=S_ISREG(status.st_mode)?(uint64_t)status.st_size:0;
  uint64_t block=status.st_blksize?status.st_blksize:4096;
  uint64_t allocation=end?((end+block-1)/block)*block:0;
  se_store(c,info,allocation,8);se_store(c,info+8,end,8);se_store(c,info+16,(uint32_t)status.st_nlink,4);
  se_store(c,info+20,0,1);se_store(c,info+21,S_ISDIR(status.st_mode),1);
 }
 return c->error?c->error:se_crt_return(c,1);
}
/* ".." pops one component but never past the drive root; a trailing separator
 * (explicit, or after a final "."/"..") is preserved in the result. */
static inline size_t se_fullpath_pop(char*out,size_t used){
 while(used>3&&out[used-1]=='\\')--used;
 while(used>3&&out[used-1]!='\\')--used;
 return used;
}
static inline int se_fullpath_push(char*out,size_t*used,size_t capacity,const char*text,size_t length){
 if(*used==2||out[*used-1]!='\\'){if(*used+1+length>=capacity)return 0;out[(*used)++]='\\';}
 else if(*used+length>=capacity)return 0;
 memcpy(out+*used,text,length);*used+=length;return 1;
}
/* Declared Win32 normalizer against the declared cwd (see header comment). */
static inline int se_fullpath_normalize(const char*cwd,const char*name,char out[4096],size_t*result){
 size_t n=strlen(name),k=strnlen(cwd,260),i=0;int have_drive=0;char drive;
 if(!n)return 0;
 unsigned root=(unsigned char)(cwd[0]&~0x20u);
 if(root<'A'||root>'Z'||cwd[1]!=':'||cwd[2]!='\\'||cwd[k-1]=='\\')return 0;
 if(n>=2&&name[1]==':'){
  unsigned d=(unsigned char)name[0];
  if(!(d>='A'&&d<='Z')&&!(d>='a'&&d<='z'))return 0;
  drive=(char)(d>='a'?d-32:d);have_drive=1;i=2;
  if(drive!=(char)root)return 0; /* only the declared cwd drive has a current directory */
 }else if(name[0]=='\\'){
  if(n>=2&&name[1]=='\\')return 0; /* UNC namespace */
  drive=(char)root;
 }else drive=(char)root;
 int rooted=0;
 if(!have_drive&&name[0]=='\\'){rooted=1;i=1;} /* current-drive root */
 if(have_drive&&i<n&&(name[i]=='\\'||name[i]=='/')){rooted=1;++i;}
 if(have_drive&&!rooted&&i==n){ /* "X:" alone: the drive's current directory */
  memcpy(out,cwd,k+1);*result=k;return 1;
 }
 out[0]=drive;out[1]=':';size_t used=2,trailing=rooted?1:0;
 if(!rooted){ /* start from the cwd components after "X:\" */
  for(size_t j=3;j<k;){
   size_t end=j;while(end<k&&cwd[end]!='\\')++end;
   if(!se_fullpath_push(out,&used,4096,cwd+j,end-j))return 0;
   if(end>=k)break;
   j=end+1;
  }
 }
 while(i<n){
  size_t start=i;while(i<n&&name[i]!='\\'&&name[i]!='/')++i;
  int last=i>=n,separator=i<n;
  if(start<i){
   size_t length=i-start;
   if(length==1&&name[start]=='.'){if(last)trailing=1;}
   else if(length==2&&name[start]=='.'&&name[start+1]=='.'){used=se_fullpath_pop(out,used);if(last)trailing=1;}
   else{
    for(size_t j=start;j<i;++j){unsigned ch=(unsigned char)name[j];
     if(ch<33||ch>126||ch=='*'||ch=='?'||ch=='"'||ch=='<'||ch=='>'||ch=='|'||ch==':')return 0;
     if((ch=='.'||ch==' ')&&j==i-1)return 0; /* trailing dot/space components stop like directory64 */
    }
    if(!se_fullpath_push(out,&used,4096,name+start,length))return 0;
    trailing=0;
   }
  }
  if(separator){++i;if(i==n)trailing=1;}
 }
 if(trailing&&out[used-1]!='\\'){if(used+1>=4096)return 0;out[used++]='\\';}
 out[used]=0;*result=used;return 1;
}
static inline int se_get_full_path_name_a_import(SeCpu*c,const char*cwd){
 uint64_t file=se_winarg(c,0),buffer=se_winarg(c,2),part=se_winarg(c,3);uint32_t length=(uint32_t)se_winarg(c,1);if(c->error)return c->error;
 if(!file||!cwd)return c->error=SE_TARGET;
 char name[1024],out[4096];size_t n;
 for(n=0;n<sizeof(name);++n){if(file+n<file)return c->error=SE_MEMORY;name[n]=(char)se_load(c,file+n,1);if(c->error)return c->error;if(!name[n])break;}
 if(!n||n==sizeof(name))return c->error=SE_TARGET;
 if(n>=2&&name[1]==':'){unsigned d=(unsigned char)name[0];if(!(d>='A'&&d<='Z')&&!(d>='a'&&d<='z'))return c->error=SE_TARGET;}
 else for(size_t i=0;i<n;++i){unsigned ch=(unsigned char)name[i];if(ch==':')return c->error=SE_TARGET;}
 size_t used;
 if(!se_fullpath_normalize(cwd,name,out,&used))return c->error=SE_TARGET;
 uint64_t required=(uint64_t)used+1;
 if(!buffer)return se_crt_return(c,required); /* documented: NULL buffer -> required size incl. NUL */
 if((uint64_t)length>=required){
  uint8_t*slot=part?(uint8_t*)se_ptr(c,part,8,1):NULL;
  if(part&&!slot)return c->error;
  uint8_t*destination=se_ptr(c,buffer,used+1,1);if(!destination)return c->error;
  memcpy(destination,out,used+1);
  if(part){
   size_t slash=0;int found=0;
   for(size_t i=0;i<used;++i)if(out[i]=='\\')slash=i,found=1;
   se_store(c,part,(found&&slash+1<used)?buffer+slash+1:0,8);if(c->error)return c->error;
  }
  return se_crt_return(c,used);
 }
 return se_crt_return(c,required); /* documented: too small -> required size incl. NUL, LastError untouched */
}
/* struct _stat64 x64: dev@0 ino@4 mode@8 nlink@10 uid@12 gid@14 rdev@16
 * pad@20 size@24 atime@32 mtime@40 ctime@48 (56 bytes). */
/* UCRT _stat mode word (same profile as _stat64i32): directories
 * IFDIR|0111 with owner bits replicated; regular files IFREG|owner-read plus
 * owner-write unless the native write bits are clear, plus exec for the
 * .exe/.cmd/.bat/.com extensions (ASCII case-insensitive). */
static inline int se_wstat64_exec_extension(const char*dot){
 static const char*const names[]={"exe","cmd","bat","com"};
 if(!dot||dot[1]==0||strlen(dot)!=4)return 0;
 for(unsigned i=0;i<4;++i){
  unsigned j=0;
  for(;j<3;++j){unsigned x=(unsigned char)dot[1+j],y=(unsigned char)names[i][j];if(x>='A'&&x<='Z')x+=32;if(x!=y)break;}
  if(j==3)return 1;
 }
 return 0;
}
static inline uint32_t se_wstat64_mode(const struct stat*entry,const char*path){
 uint32_t mode;
 if(S_ISDIR(entry->st_mode))mode=0x4000u|0x0100u|0x0040u|0x0080u;
 else{
  mode=0x8000u|0x0100u;if(entry->st_mode&0222)mode|=0x0080u;
  if(se_wstat64_exec_extension(strrchr(path,'.')))mode|=0x0040u;
 }
 mode|=(mode&0700u)>>3;mode|=(mode&0700u)>>6;
 return mode;
}
static inline int se_wstat64_import(SeCpu*c,const SeFileMutate64*state,SeCrt*crt){
 uint64_t path=se_winarg(c,0),out=se_winarg(c,1);if(c->error)return c->error;
 if(!state||!state->folders||!path||!out||!crt)return c->error=SE_TARGET;
 char name[260];size_t n=0;
 for(;;++n){
  if(n==260)return c->error=SE_TARGET;
  if(path+2*n<path)return c->error=SE_MEMORY;
  uint64_t unit=se_load(c,path+2*n,2);if(c->error)return c->error;
  if(!unit)break;
  if(unit<32||unit>126)return c->error=SE_TARGET;
  name[n]=(char)unit;
 }
 name[n]=0;
 if(!n)return c->error=SE_TARGET;
 char joined[260];memcpy(joined,name,n+1);
 if(!(n>=3&&joined[1]==':'&&joined[2]=='\\')){
  const char*cwd=state->guest_cwd;size_t k=cwd?strnlen(cwd,260):260;
  if(k<3||k>=260||cwd[1]!=':'||cwd[2]!='\\'||cwd[k-1]=='\\'||joined[0]=='\\'||strchr(joined,':')||n+1>=260-k)return c->error=SE_TARGET;
  memmove(joined+k+1,joined,n+1);memcpy(joined,cwd,k);joined[k]='\\';
 }
 unsigned drive=(unsigned)(joined[0]&~0x20u)-'A';if(drive>25)return c->error=SE_TARGET;
 char leaf[260];uint32_t error;const SeFolder64*mapping;
 int parent=se_folder_parent_path_map(c,state->folders,joined,leaf,&error,&mapping);if(c->error)return c->error;
 if(parent<0){ /* UCRT: any nonexistent component of the path is ENOENT */
  int err=error==2||error==3?2:error==5?13:0;
  if(!err)return c->error=SE_TARGET;
  se_store(c,crt->base+CRT_ERRNO,(uint32_t)err,4);if(c->error)return c->error;
  return se_crt_return(c,UINT32_C(0xffffffff));
 }
 struct stat entry;int failed=fstatat(parent,leaf,&entry,AT_SYMLINK_NOFOLLOW);int native=errno;close(parent);
 if(failed){
  int err=native==ENOENT||native==ENOTDIR?2:native==EACCES?13:0;
  if(!err)return c->error=SE_TARGET;
  se_store(c,crt->base+CRT_ERRNO,(uint32_t)err,4);if(c->error)return c->error;
  return se_crt_return(c,UINT32_C(0xffffffff));
 }
 if(!S_ISREG(entry.st_mode)&&!S_ISDIR(entry.st_mode)||entry.st_size<0)return c->error=SE_TARGET;
 uint32_t mode=se_wstat64_mode(&entry,joined);
 if(!se_ptr(c,out,56,1))return c->error;
 se_store(c,out,drive,4);se_store(c,out+4,0,4);se_store(c,out+8,mode,2);se_store(c,out+10,1,2);
 se_store(c,out+12,0,2);se_store(c,out+14,0,2);se_store(c,out+16,drive,4);
 se_store(c,out+24,S_ISREG(entry.st_mode)?(uint64_t)entry.st_size:0,8);
 se_store(c,out+32,(uint64_t)(int64_t)entry.st_atim.tv_sec,8);
 se_store(c,out+40,(uint64_t)(int64_t)entry.st_mtim.tv_sec,8);
 se_store(c,out+48,UINT64_MAX,8);
 return c->error?c->error:se_crt_return(c,0);
}
/* errno_t _makepath_s(char*,size_t,const char*drive,dir,fname,ext).
 * Drive is one letter (optionally already followed by ':'); all-or-nothing
 * with ERANGE 34, empty output buffer and CRT errno on a short buffer. */
static inline int se_makepath_s_import(SeCpu*c,SeCrt*crt){
 uint64_t path=se_winarg(c,0),size=se_winarg(c,1),parts[4]={se_winarg(c,2),se_winarg(c,3),se_winarg(c,4),se_winarg(c,5)};if(c->error)return c->error;
 if(!path||!size||!crt)return c->error=SE_TARGET;
 char text[4][520];size_t lengths[4];
 for(unsigned i=0;i<4;++i){
  size_t n=0;
  if(parts[i])for(;;++n){
   if(n==sizeof(text[0]))return c->error=SE_TARGET;
   uint8_t ch=(uint8_t)se_load(c,parts[i]+n,1);if(c->error)return c->error;
   if(!ch)break;
   if(ch<32||ch>=127)return c->error=SE_TARGET;
   text[i][n]=(char)ch;
  }
  text[i][n]=0;lengths[i]=n;
 }
 if(lengths[0]>2||(lengths[0]==2&&text[0][1]!=':'))return c->error=SE_TARGET;
 if(lengths[0]==2)lengths[0]=1;
 char built[2600];size_t used=0;
 if(lengths[0]){built[used++]=text[0][0];built[used++]=':';}
 if(lengths[1]){memcpy(built+used,text[1],lengths[1]);used+=lengths[1];if(built[used-1]!='/'&&built[used-1]!='\\')built[used++]='\\';}
 if(lengths[2]){memcpy(built+used,text[2],lengths[2]);used+=lengths[2];}
 if(lengths[3]){if(text[3][0]!='.')built[used++]='.';memcpy(built+used,text[3],lengths[3]);used+=lengths[3];}
 built[used]=0;
 if(used+1>size){
  se_store(c,path,0,1);
  se_store(c,crt->base+CRT_ERRNO,34,4);
  if(c->error)return c->error;
  return se_crt_return(c,34);
 }
 uint8_t*destination=se_ptr(c,path,used+1,1);if(!destination)return c->error;
 memcpy(destination,built,used+1);
 return se_crt_return(c,0);
}
#endif
