/* Opt-in HOST exploration only. Call under the unchanged guest execution
 * turn, ONLY from the true unknown ORIGINAL dispatch default. The external
 * coordinator owns generation/compilation. No shell, guest writes or unwind.
 * Keep every loaded DSO/fd alive until the owning diagnostic process exits. */
#ifndef SE64_BODY_LOADER64_H
#define SE64_BODY_LOADER64_H
#include "body_abi64.h"
#include "shadow64.h"
#include "tls_dlopen64.h"
#include "contention64.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <limits.h> /* Added (iOS): PATH_MAX */
#endif
enum{SE_BODY_MODULES64=65536};
typedef struct{uint64_t target;void*module;SeBodyEntry64 entry;int fd;}SeBodyLoaded64;
typedef struct{
 char root[1024],image_sha[65],runtime_sha[65];
 /* Optional further pinned original images (redistributable DLLs mapped in the same process). */
 char alt_image_sha[4][65];
 unsigned limit,issued,count,wait_ms;uint64_t deadline_ms;
 /* Optional: give up the serialized guest turn while waiting for a compile (no guest access). */
 int(*release)(SeCpu*);int(*reacquire)(SeCpu*);
 /* Optional persistent index (same lifter/runtime/image/flags): <target16>.ready + .so, no coordinator round trip. */
 char index_root[1024];
 SeBodyLoaded64 loaded[SE_BODY_MODULES64];
 /* target -> loaded index+1, open addressing (linear scans dominated body dispatch) */
 uint64_t hash_key[SE_BODY_MODULES64*2];unsigned hash_value[SE_BODY_MODULES64*2];
}SeBodyLoader64;
static inline uint64_t se_body_now64(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
static inline int se_body_hash64(const char*s){if(!s)return 0;for(unsigned i=0;i<64;++i)if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return 0;return !s[64];}
static inline int se_body_loader_setup64(SeBodyLoader64*p,const char*root,const char*image,const char*runtime,unsigned limit,unsigned wait_ms,unsigned total_ms){
 uint64_t now=se_body_now64();if(!p||!root||root[0]!='/'||strlen(root)>800||!se_body_hash64(image)||!se_body_hash64(runtime)||!limit||limit>SE_BODY_MODULES64||!wait_ms||wait_ms>600000||!total_ms||total_ms>14400000||!now)return -1;
 memset(p,0,sizeof(*p));strcpy(p->root,root);memcpy(p->image_sha,image,65);memcpy(p->runtime_sha,runtime,65);p->limit=limit;p->wait_ms=wait_ms;p->deadline_ms=now+total_ms;return 0;
}
static inline int se_body_alt_image_known64(const SeBodyLoader64*p,const char*image){
 for(unsigned i=0;i<4;++i)if(p->alt_image_sha[i][0]&&!strcmp(p->alt_image_sha[i],image))return 1;return 0;
}
static inline int se_body_loader_alt_image64(SeBodyLoader64*p,const char*image){
 if(!p||!se_body_hash64(image)||!strcmp(image,p->image_sha))return -1;
 for(unsigned i=0;i<4;++i){if(!strcmp(p->alt_image_sha[i],image))return -1;if(!p->alt_image_sha[i][0]){memcpy(p->alt_image_sha[i],image,65);return 0;}}
 return -1;
}
static inline int se_body_manifest_ok64(const SeBodyAbi64*a,uint64_t target,const char*image,const char*runtime,const char*source){
 const size_t offsets[]={SE_BODY_CPU_FIELDS64(SE_BODY_OFFSET64)};
 return a&&a->version==1&&a->cpu_size==sizeof(SeCpu)&&a->pointer_size==sizeof(void*)&&a->fields==SE_BODY_FIELD_COUNT64&&a->original_target==target&&
  !memcmp(a->offsets,offsets,sizeof(offsets))&&!memcmp(a->image_sha256,image,65)&&!memcmp(a->runtime_sha256,runtime,65)&&!memcmp(a->source_sha256,source,65);
}
/* Append-only publication: a nonzero index is the release/acquire commit
 * record for its immutable key and loaded entry. The owning process turn
 * still serializes writers, validation, dlopen and lifetime management.
 * Readers neither inspect mutable counts nor take the guest/provider turn.
 * Storage and retained modules must outlive every reader, as before. */
static inline SeBodyEntry64 se_body_loader_lookup64(const SeBodyLoader64*p,uint64_t target){
 if(!p)return NULL;
 size_t h=(size_t)((target*UINT64_C(0x9e3779b97f4a7c15))>>40)&(SE_BODY_MODULES64*2-1);
 for(unsigned probe=0;probe<SE_BODY_MODULES64*2;++probe){
  unsigned index=__atomic_load_n(&p->hash_value[h],__ATOMIC_ACQUIRE);
  if(!index)return NULL;
  if(p->hash_key[h]==target)return p->loaded[index-1].entry;
  h=(h+1)&(SE_BODY_MODULES64*2-1);
 }
 return NULL;
}
/* Writer-only, after validation; never replaces an existing published entry. */
static inline void se_body_loader_publish64(SeBodyLoader64*p,SeBodyLoaded64 value){
 p->loaded[p->count]=value;
 size_t h=(size_t)((value.target*UINT64_C(0x9e3779b97f4a7c15))>>40)&(SE_BODY_MODULES64*2-1);
 while(__atomic_load_n(&p->hash_value[h],__ATOMIC_RELAXED)&&p->hash_key[h]!=value.target)h=(h+1)&(SE_BODY_MODULES64*2-1);
 if(!__atomic_load_n(&p->hash_value[h],__ATOMIC_RELAXED)){p->hash_key[h]=value.target;__atomic_store_n(&p->hash_value[h],p->count+1,__ATOMIC_RELEASE);}
 ++p->count;
}
/* 1=entry was called (including its exact error); -1=loading stopped with
 * no SeCpu modifications. This helper never clears c->error or rewrites RIP.
 * The caller must decline imports/non-executable targets BEFORE calling it. */
static inline int se_body_loader_resolve64(SeBodyLoader64*p,SeCpu*c,uint64_t target,SeBodyEntry64*resolved,int*fresh){
 if(!p||!c||!resolved||!fresh||c->error)return -1;
 {SeBodyEntry64 entry=se_body_loader_lookup64(p,target);if(entry){*resolved=entry;*fresh=0;return 1;}}
 if(p->count>=SE_BODY_MODULES64)return -1;
 uint64_t now=se_body_now64();if(!now||now>=p->deadline_ms||p->issued>=p->limit)return -1;
 unsigned index=p->count;char base[40],request[1200],temp[1200],ready[1200],error[1200],module_path[1200];int fd=-1;
 if(p->index_root[0]){snprintf(ready,sizeof(ready),"%s/%016llx.ready",p->index_root,(unsigned long long)target);snprintf(module_path,sizeof(module_path),"%s/%016llx.so",p->index_root,(unsigned long long)target);fd=open(ready,O_RDONLY|O_NOFOLLOW);}
 if(fd<0){index=p->issued++;
 snprintf(base,sizeof(base),"%016llx-%016llx",(unsigned long long)index,(unsigned long long)target);
 snprintf(request,sizeof(request),"%s/requests/%s.request",p->root,base);snprintf(temp,sizeof(temp),"%s/requests/%s.tmp",p->root,base);
 snprintf(ready,sizeof(ready),"%s/%s.ready",p->root,base);snprintf(error,sizeof(error),"%s/%s.error",p->root,base);snprintf(module_path,sizeof(module_path),"%s/%s.so",p->root,base);
 fd=open(temp,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0644);if(fd<0)return -1;
 char payload[20];int n=snprintf(payload,sizeof(payload),"%016llx\n",(unsigned long long)target);
 int failed=write(fd,payload,(size_t)n)!=n;if(close(fd))failed=1;
 if(failed||rename(temp,request))return -1;
 fprintf(stderr,"body_request64 index=%u target=0x%llx\n",index,(unsigned long long)target);fflush(stderr);
 uint64_t end=now+p->wait_ms;if(end>p->deadline_ms)end=p->deadline_ms;
 SeContentionScope64 ct=se_ct_begin64(SE_CT_COMPILE,target);
 int released=p->release&&p->reacquire&&!p->release(c);int wait_failed=0;
 for(;;){
  struct stat st;if(!lstat(error,&st)){wait_failed=1;break;}
  fd=open(ready,O_RDONLY|O_NOFOLLOW);if(fd>=0)break;if(errno!=ENOENT){wait_failed=1;break;}
  now=se_body_now64();if(!now||now>=end){wait_failed=1;break;}
  struct timespec delay={0,released?2000000:10000000};while(nanosleep(&delay,&delay)&&errno==EINTR){}
 }
 if(released&&p->reacquire(c)){if(fd>=0)close(fd);se_ct_end64(ct);return -1;}
 se_ct_end64(ct);
 if(wait_failed)return -1;
 }
 /* A different CPU may have published while the compile wait released its turn. */
 if(p->count>=SE_BODY_MODULES64){if(fd>=0)close(fd);return -1;}
 char row[256]={0},address[17]={0},image[65]={0},runtime[65]={0},source[65]={0};struct stat st;
 int count=-1;if(!fstat(fd,&st)&&S_ISREG(st.st_mode)&&st.st_size>0&&st.st_size<255)count=(int)read(fd,row,sizeof(row)-1);
 int close_error=close(fd);if(count<=0||close_error||count!=st.st_size||memchr(row,0,(size_t)count))return -1;
 int consumed=0;if(sscanf(row,"%16[0-9a-f] %64[0-9a-f] %64[0-9a-f] %64[0-9a-f]%n",address,image,runtime,source,&consumed)!=4||strlen(address)!=16||!consumed||row[consumed]!='\n'||row[consumed+1]||strtoull(address,NULL,16)!=target||!se_body_hash64(image)||!se_body_hash64(runtime)||!se_body_hash64(source)||(strcmp(image,p->image_sha)&&!se_body_alt_image_known64(p,image))||strcmp(runtime,p->runtime_sha))return -1;
 fd=open(module_path,O_RDONLY|O_NOFOLLOW);if(fd<0)return -1;
 if(fstat(fd,&st)||!S_ISREG(st.st_mode)||(st.st_mode&0222)){close(fd);return -1;}
 if(se_tls_dlopen_safe64(fd)){fprintf(stderr,"body_static_tls_stop64 path=%s\n",module_path);close(fd);return -1;}
 /* Retain this fd for the DSO lifetime: reusing /proc/self/fd/N strings can
  * otherwise cause dlopen to return an earlier module with a different PC. */
#if defined(__APPLE__)
 /* Added (iOS): no /proc/self/fd, so this is NOT an fd-pinned load: dlopen
  * opens the held fd's own path (F_GETPATH) again. Narrow the gap: the path
  * must name the checked file (same device and inode) just before and just
  * after dlopen, and dyld must not hand back an image already published (the
  * reuse the comment above warns of). The manifest check below still ties the
  * image to this row's target and hashes. iOS loads no unsigned bodies at all;
  * a future body framework should load pre-signed bodies at fixed paths. */
 char proc[PATH_MAX];struct stat seen;
 if(fcntl(fd,F_GETPATH,proc)==-1||stat(proc,&seen)||seen.st_dev!=st.st_dev||seen.st_ino!=st.st_ino){close(fd);return -1;}
#else
 char proc[64];snprintf(proc,sizeof(proc),"/proc/self/fd/%d",fd);
#endif
 void*module=dlopen(proc,RTLD_NOW|RTLD_LOCAL);if(!module){fprintf(stderr,"body_dlopen_error64 %s\n",dlerror());close(fd);return -1;}
#if defined(__APPLE__)
 {int stale=stat(proc,&seen)||seen.st_dev!=st.st_dev||seen.st_ino!=st.st_ino;
  for(unsigned i=0;!stale&&i<p->count;++i)stale=p->loaded[i].module==module;
  if(stale){fprintf(stderr,"body_dlopen_stale64 path=%s\n",proc);dlclose(module);close(fd);return -1;}}
#endif
 void*symbol=dlsym(module,"se_body_abi64");SeBodyAbiEntry64 manifest=NULL;memcpy(&manifest,&symbol,sizeof(manifest));
 symbol=dlsym(module,"se_body_entry64");SeBodyEntry64 entry=NULL;memcpy(&entry,&symbol,sizeof(entry));
 if(!manifest||!entry||!se_body_manifest_ok64(manifest(),target,image,runtime,source)){dlclose(module);close(fd);return -1;}
 /* Sampling (execution.h SE64_TURN_PROFILE=2) resolves this module's dladdr path as
  * /proc/self/fd/<fd>; prof_symbolize.py joins that with this target. */
 fprintf(stderr,"prof_body fd=%d target=0x%llx\n",fd,(unsigned long long)target);fflush(stderr);
 se_body_loader_publish64(p,(SeBodyLoaded64){target,module,entry,fd});
 fprintf(stderr,"body_loaded64 index=%u target=0x%llx source_sha=%s\n",index,(unsigned long long)target,source);fflush(stderr);
 *resolved=entry;*fresh=1;return 1;
}
/* Resolve while the embedder owns its process providers, then invoke the copied
 * entry separately. Existing serial callers retain this combined operation. */
static inline int se_body_loader_call64(SeBodyLoader64*p,SeCpu*c,uint64_t target,int*result){
 if(!result)return -1;
 SeBodyEntry64 entry=NULL;int fresh=0;
 if(se_body_loader_resolve64(p,c,target,&entry,&fresh)!=1)return -1;
 *result=se_shadow_call64(c,target,entry);
 if(fresh)fprintf(stderr,"body_return64 target=0x%llx status=%d rip=0x%llx steps=%llu\n",(unsigned long long)target,*result,(unsigned long long)c->rip,(unsigned long long)c->steps);
 return 1;
}
#endif
