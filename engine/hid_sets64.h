/* Observed SetupDiGetClassDevsW query sets. ALLCLASSES is retained; only a
 * checked-empty HID projection is materialized, NOT a globally empty device
 * set. Non-HID/global enumeration remains unsupported. Snapshot metadata is
 * owned, never a borrowed guest pointer; all guest users hold one process turn.
 * Native profile checks both exposed HID-raw and HID-bus directories. This is
 * not a Windows/physical-device oracle, hotplug or full SetupAPI provider. */
#ifndef SE64_HID_SETS64_H
#define SE64_HID_SETS64_H
#include <errno.h>
#include "win64.h"
#include <dirent.h>
#include <limits.h>
#define SE_HID_SET_BASE UINT64_C(0x7d50000000)
enum{SE_HID_SET_MAX=64};
typedef struct{uint32_t flags,active,hid_empty_verified;uint8_t requested_guid[16];}SeHidSet64;
typedef struct{unsigned count;SeHidSet64 sets[SE_HID_SET_MAX];}SeHidSets64;
typedef struct{const char*raw_path,*bus_path;int raw_count,bus_count,native_errno;}SeHidNativeSnapshot64;
typedef int(*SeHidInventory64)(void*);
static inline int se_hid_directory_count64(const char*path,int*error){
 DIR*d=opendir(path);if(!d){*error=errno;return -1;}int count=0;errno=0;struct dirent*entry;
 while((entry=readdir(d))){if(!strcmp(entry->d_name,".")||!strcmp(entry->d_name,".."))continue;if(count==INT_MAX){closedir(d);*error=EOVERFLOW;return -1;}++count;}
 int rc=errno;if(closedir(d)&&!rc)rc=errno;if(rc){*error=rc;return -1;}return count;
}
static inline int se_hid_native_inventory64(void*raw){
 SeHidNativeSnapshot64*p=raw;if(!p||!p->raw_path||!p->bus_path)return -1;
#if defined(__APPLE__)
 /* Added (iOS): no sysfs at all (opendir fails with ENOENT, which would stop
  * the import). An iOS app reaches no raw HID device, as the unprivileged
  * Android app below: the documented empty set. Controllers come via SDL. */
 p->raw_count=p->bus_count=0;p->native_errno=0;return 0;
#endif
 p->raw_count=p->bus_count=-1;p->native_errno=0;
 p->raw_count=se_hid_directory_count64(p->raw_path,&p->native_errno);
 p->bus_count=se_hid_directory_count64(p->bus_path,&p->native_errno);
 /* An unprivileged Android app cannot read /sys/class/hidraw (EACCES): no HID device is
  * reachable for this process, which is the documented empty-set result, not a stop. */
 if(p->raw_count<0&&(p->native_errno==EACCES||p->native_errno==EPERM))p->raw_count=0;
 if(p->bus_count<0&&(p->native_errno==EACCES||p->native_errno==EPERM))p->bus_count=0;
 if(p->raw_count<0||p->bus_count<0)return -1;
 return p->raw_count||p->bus_count?1:0;
}
static inline SeHidSet64*se_hid_set64(SeHidSets64*p,uint64_t handle){
 if(!p||handle<SE_HID_SET_BASE||(handle-SE_HID_SET_BASE)%16)return NULL;uint64_t i=(handle-SE_HID_SET_BASE)/16;
 return i<p->count&&p->sets[i].active?&p->sets[i]:NULL;
}
static inline int se_hid_set_close64(SeHidSets64*p,uint64_t handle){SeHidSet64*s=se_hid_set64(p,handle);if(!s)return 0;s->active=0;return 1;}
static inline int se_hid_enum_interfaces_import(SeCpu*c,SeHidSets64*p){
 uint64_t handle=se_winarg(c,0),device=se_winarg(c,1),guid=se_winarg(c,2),output=se_winarg(c,4);uint32_t index=(uint32_t)se_winarg(c,3);(void)index;
 if(c->error)return c->error;SeHidSet64*s=se_hid_set64(p,handle);
 if(!s||!s->hid_empty_verified||device)return c->error=SE_TARGET;
 uint8_t*g=se_ptr(c,guid,16,0);if(!g||!se_ptr(c,output,32,1)||!se_ptr(c,c->r[4],8,0)||(c->gs_base&&!se_ptr(c,c->gs_base+0x68,4,1)))return c->error;
 static const uint8_t hid[16]={0xb2,0x55,0x1e,0x4d,0x6f,0xf1,0xcf,0x11,0x88,0xcb,0,0x11,0x11,0,0,0x30};
 /* The actual requested interface class filters this projection. Other
  * classes/global enumeration stop instead of inheriting an empty answer. */
 if(memcmp(g,hid,16)||se_load(c,output,4)!=32)return c->error=SE_TARGET;
 se_win_error(c,259);if(c->error)return c->error;return se_crt_return(c,0);
}
static inline int se_hid_get_class_devs_import(SeCpu*c,SeHidSets64*p,SeHidInventory64 inventory,void*context){
 uint64_t guid=se_winarg(c,0),enumerator=se_winarg(c,1),window=se_winarg(c,2);uint32_t flags=(uint32_t)se_winarg(c,3);if(c->error)return c->error;
 if(!p||!inventory||enumerator||window||flags!=0x16)return c->error=SE_TARGET;
 uint8_t*g=se_ptr(c,guid,16,0);if(!g||!se_ptr(c,c->r[4],8,0))return c->error;
 static const uint8_t observed[16]={0xb2,0x55,0x1e,0x4d,0x6f,0xf1,0xcf,0x11,0x88,0xcb,0,0x11,0x11,0,0,0x30};
 /* Bounds this accepted input profile; it does NOT narrow ALLCLASSES. Only a
  * later HID-class enumeration can consume this set's proved HID projection. */
 if(memcmp(g,observed,16))return c->error=SE_TARGET;
 if(inventory(context)!=0)return c->error=SE_TARGET;
 /* Destroyed sets free their slot (a periodic device scan creates/destroys
  * one per pass); only SE_HID_SET_MAX simultaneously live sets fail. */
 unsigned index=0;while(index<p->count&&p->sets[index].active)++index;
 if(index==SE_HID_SET_MAX){se_win_error(c,8);if(c->error)return c->error;return se_crt_return(c,UINT64_MAX);}
 if(index==p->count)++p->count;SeHidSet64*s=&p->sets[index];s->flags=flags;s->active=1;s->hid_empty_verified=1;memcpy(s->requested_guid,g,16);
 return se_crt_return(c,SE_HID_SET_BASE+16*index);
}
#endif
