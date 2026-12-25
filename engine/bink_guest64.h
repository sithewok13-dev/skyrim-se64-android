/* Observed bink2w64 movie calls (BinkOpen/Wait/DoFrame/CopyToBufferRect/
 * NextFrame/Pause/Close) on the native Bink1 provider (bink1_native64.c).
 * One movie at a time; the guest handle lives in a mapped 4KiB region whose
 * prefix mirrors the shipped DLL layout (docs-bink1-layout.md): Width@0
 * Height@4 Frames@8 FrameNum@0xC FrameRate@0x14 FrameRateDiv@0x18
 * ReadError@0x1C OpenFlags@0x20 Paused@0x11C; other DLL-internal fields stay 0.
 * Declared profile: no sound system (BinkSetSoundSystem returned 0), decode is
 * synchronous in BinkDoFrame so CopyToBufferRect never reports a late frame
 * (returns 0), BinkWait uses CLOCK_MONOTONIC with the DLL's frame-due formula
 * ms=shown*FrameRateDiv*1000/FrameRate from the first BinkWait, speed factor 1.
 * FrameNum initial value, YUV->RGB math (swscale BT.601) and the type-3 BGRA
 * channel order are declared approximations. Unobserved flags, a second movie,
 * paused waits, surface types other than 3 and decode errors stop. */
#ifndef SE64_BINK_GUEST64_H
#define SE64_BINK_GUEST64_H
#include "crt.h"
#include "directory64.h"
#include "bink1_native64.h"
#include <time.h>
#include <sys/stat.h>
#if defined(__APPLE__)
#include <fcntl.h>  /* Added (iOS): F_GETPATH */
#include <limits.h>
#endif
enum{SE_BINK_HANDLE_BYTES=0x1000};
typedef struct{
 uint64_t handle;/* guest address of the mapped handle region */
 uint8_t*bytes;/* SE_BINK_HANDLE_BYTES host bytes of that region */
 SeBink1*movie;
 uint32_t shown,paused,timer_started;uint64_t timer_base_ms;
 uint32_t opens,frames_decoded,copies;
}SeBinkMovie64;
static inline uint64_t se_bink_now_ms(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;return (uint64_t)t.tv_sec*1000+(uint64_t)t.tv_nsec/1000000;}
static inline void se_bink_put32(SeBinkMovie64*m,unsigned offset,uint32_t value){memcpy(m->bytes+offset,&value,4);}
static inline int se_bink_handle_arg(SeCpu*c,SeBinkMovie64*m,unsigned position){
 uint64_t handle=se_winarg(c,position);if(c->error)return c->error;
 if(!m->movie||handle!=m->handle)return c->error=SE_TARGET;
 SeCpu probe=*c;(void)se_load(&probe,c->r[4],8);return probe.error?(c->error=probe.error):SE_OK;
}
static inline int se_bink_open_import(SeCpu*c,SeBinkMovie64*m,const SeFolders64*folders,const char*guest_cwd){
 uint64_t guest=se_winarg(c,0);uint32_t flags=(uint32_t)se_winarg(c,1);if(c->error)return c->error;
 if(!m||!m->bytes||!m->handle||m->movie||!folders||!guest||(flags&~UINT32_C(0x08002000)))return c->error=SE_TARGET;
 SeCpu probe=*c;(void)se_load(&probe,c->r[4],8);if(probe.error)return c->error=probe.error;
 char path[260];size_t n;
 for(n=0;n<sizeof(path);++n){if(guest+n<guest)return c->error=SE_MEMORY;path[n]=(char)se_load(c,guest+n,1);if(c->error)return c->error;if(!path[n])break;}
 if(!n||n==sizeof(path))return c->error=SE_TARGET;
 fprintf(stderr,"bink_open_path path=%s flags=0x%x\n",path,flags);
 if(!(n>=3&&path[1]==':'&&path[2]=='\\')){
  size_t k=guest_cwd?strnlen(guest_cwd,260):260;
  if(k<3||k>=260||guest_cwd[1]!=':'||guest_cwd[2]!='\\'||path[0]=='\\'||strchr(path,':')||n+1>=260-k)return c->error=SE_TARGET;
  memmove(path+k+1,path,n+1);memcpy(path,guest_cwd,k);path[k]='\\';
 }
 char leaf[260];uint32_t error;int fd=se_folder_parent_path(c,folders,path,leaf,&error);if(c->error){fprintf(stderr,"bink_open_unmapped path=%s\n",path);return c->error;}
 /* Missing movie file or folder: real BinkOpen returns NULL (BinkGetError reports it); callers skip the movie. */
 if(fd<0&&(error==2||error==3)){fprintf(stderr,"bink_open_missing path=%s error=%u\n",path,error);return se_crt_return(c,0);}
 /* A directory name (e.g. the empty "Data\\Video\\" movie setting) cannot be opened as a file: NULL. */
 if(fd<0&&n&&path[n-1]=='\\'){fprintf(stderr,"bink_open_missing path=%s error=%u directory\n",path,error);return se_crt_return(c,0);}
 if(fd<0)return c->error=SE_TARGET;
 {struct stat st;if(!leaf[0]||(!fstatat(fd,leaf,&st,0)&&S_ISDIR(st.st_mode))){close(fd);fprintf(stderr,"bink_open_missing path=%s directory\n",path);return se_crt_return(c,0);}}
 if(faccessat(fd,leaf,F_OK,0)&&errno==ENOENT){close(fd);fprintf(stderr,"bink_open_missing path=%s error=2\n",path);return se_crt_return(c,0);}
#if defined(__APPLE__)
 /* Added (iOS): no /proc there; F_GETPATH gives the folder's own path. */
 char folder[PATH_MAX],native[PATH_MAX+262];
 int written=fcntl(fd,F_GETPATH,folder)==-1?-1:snprintf(native,sizeof native,"%s/%s",folder,leaf);
#else
 char native[320];int written=snprintf(native,sizeof native,"/proc/self/fd/%d/%s",fd,leaf);
#endif
 SeBink1*movie=written>0&&(size_t)written<sizeof native?se_bink1_open(native):NULL;close(fd);
 if(!movie)return c->error=SE_TARGET;
 if(!se_bink1_width(movie)||!se_bink1_height(movie)||!se_bink1_frames(movie)||!se_bink1_frame_rate(movie)||!se_bink1_frame_rate_div(movie)){se_bink1_close(movie);return c->error=SE_TARGET;}
 memset(m->bytes,0,SE_BINK_HANDLE_BYTES);m->movie=movie;m->shown=m->paused=m->timer_started=0;m->timer_base_ms=0;++m->opens;
 se_bink_put32(m,0,se_bink1_width(movie));se_bink_put32(m,4,se_bink1_height(movie));se_bink_put32(m,8,se_bink1_frames(movie));
 se_bink_put32(m,0xc,se_bink1_frame_num(movie));se_bink_put32(m,0x14,se_bink1_frame_rate(movie));se_bink_put32(m,0x18,se_bink1_frame_rate_div(movie));
 se_bink_put32(m,0x20,flags);
 return se_crt_return(c,m->handle);
}
static inline int se_bink_wait_import(SeCpu*c,SeBinkMovie64*m,uint64_t now_ms){
 if(se_bink_handle_arg(c,m,0))return c->error;
 if(m->paused||!now_ms)return c->error=SE_TARGET;
 if(!m->timer_started){m->timer_started=1;m->timer_base_ms=now_ms;}
 uint64_t due=(uint64_t)m->shown*se_bink1_frame_rate_div(m->movie)*1000/se_bink1_frame_rate(m->movie);
 return se_crt_return(c,now_ms-m->timer_base_ms<due);
}
static inline int se_bink_do_frame_import(SeCpu*c,SeBinkMovie64*m){
 if(se_bink_handle_arg(c,m,0))return c->error;
 int rc=se_bink1_decode_next(m->movie);if(rc<0){se_bink_put32(m,0x1c,1);return c->error=SE_TARGET;}
 if(rc)++m->frames_decoded;se_bink_put32(m,0xc,se_bink1_frame_num(m->movie));
 return se_crt_return(c,0);
}
static inline int se_bink_copy_rect_import(SeCpu*c,SeBinkMovie64*m){
 if(se_bink_handle_arg(c,m,0))return c->error;
 uint64_t dest=se_winarg(c,1);int32_t pitch=(int32_t)se_winarg(c,2);uint32_t height=(uint32_t)se_winarg(c,3);
 int32_t dx=(int32_t)se_winarg(c,4),dy=(int32_t)se_winarg(c,5),sx=(int32_t)se_winarg(c,6),sy=(int32_t)se_winarg(c,7);
 uint32_t w=(uint32_t)se_winarg(c,8),h=(uint32_t)se_winarg(c,9),flags=(uint32_t)se_winarg(c,10);if(c->error)return c->error;
 if(!dest||pitch<=0||!height||(flags&0xf)!=3||(flags&~UINT32_C(0x80003)))return c->error=SE_TARGET;
 int32_t cdx,cdy,csx,csy;uint32_t cw,ch;uint64_t span;
 int clip=se_bink1_copy_extent(m->movie,pitch,height,dx,dy,sx,sy,w,h,&cdx,&cdy,&csx,&csy,&cw,&ch,&span);if(clip<0)return c->error=SE_TARGET;
 /* Only the clamped rows actually written must be mapped (tiles pass destheight=Height). */
 uint8_t*bytes=clip?se_ptr(c,dest,(size_t)span,1):NULL;if(clip&&!bytes)return c->error;
 if(!clip)return se_crt_return(c,0);
 int rc=se_bink1_copy_rect(m->movie,bytes,pitch,height,dx,dy,sx,sy,w,h,flags);if(rc<0)return c->error=SE_TARGET;
 if(rc)++m->copies;
 return se_crt_return(c,0);
}
static inline int se_bink_next_frame_import(SeCpu*c,SeBinkMovie64*m){
 if(se_bink_handle_arg(c,m,0))return c->error;
 if(m->shown<se_bink1_frames(m->movie))++m->shown;
 return se_crt_return(c,c->r[0]);/* void: RAX is not part of the contract */
}
static inline int se_bink_pause_import(SeCpu*c,SeBinkMovie64*m){
 if(se_bink_handle_arg(c,m,0))return c->error;
 uint32_t pause=(uint32_t)se_winarg(c,1);if(c->error)return c->error;
 if(pause>1)return c->error=SE_TARGET;
 m->paused=pause;se_bink_put32(m,0x11c,pause);return se_crt_return(c,pause);
}
static inline int se_bink_close_import(SeCpu*c,SeBinkMovie64*m){
 uint64_t handle=se_winarg(c,0);if(c->error)return c->error;
 SeCpu probe=*c;(void)se_load(&probe,c->r[4],8);if(probe.error)return c->error=probe.error;
 if(!handle)return se_crt_return(c,c->r[0]);
 if(!m->movie||handle!=m->handle)return c->error=SE_TARGET;
 se_bink1_close(m->movie);m->movie=NULL;memset(m->bytes,0,SE_BINK_HANDLE_BYTES);
 return se_crt_return(c,c->r[0]);
}
#endif
