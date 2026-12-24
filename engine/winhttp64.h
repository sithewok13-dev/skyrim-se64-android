/* WINHTTP Win64 offline profile: "machine with no network connectivity".
 * WinHttpOpen/Connect/OpenRequest return full64 opaque HINTERNET tokens and
 * do no I/O; every request that would touch the network (SendRequest and
 * the whole data pipeline behind it) fails FALSE with
 * ERROR_WINHTTP_NAME_NOT_RESOLVED 12007. Store-only knobs (Timeouts,
 * Option values, header additions, flag bits that only format a request
 * that never leaves) succeed because no observable behavior can differ
 * offline; option-number validation is NOT modeled (listed deviation).
 * Functions that need a received response (ReceiveResponse without a sent
 * request, QueryHeaders, ReadData, QueryDataAvailable, WriteData) fail with
 * ERROR_WINHTTP_INCORRECT_HANDLE_STATE 12019 because no send ever succeeds.
 * WINHTTP_FLAG_ASYNC sessions are accepted: Open/Connect/OpenRequest/
 * SetOption/SetTimeouts/SetStatusCallback complete synchronously in async
 * mode too. Status callbacks are stored per handle and inherited by child
 * handles at creation (WinHTTP semantics). Everything that would DELIVER a
 * callback stops explicitly (SE_TARGET, guest state intact): creation under
 * a callback subscribed to HANDLE_CREATED 0x400, and async response-side
 * calls. Async WinHttpSendRequest returns TRUE; when the request's callback
 * subscribes to REQUEST_ERROR 0x200000 one event {API_SEND_REQUEST 5, 12007}
 * is queued and the embedder delivers it on a separate guest thread through
 * se_winhttp_deliver64 (WinHTTP worker-thread delivery; no RESOLVING_NAME
 * 0x1/0x2 subscriptions are honored and stop explicitly). HANDLE_CLOSING
 * 0x800 is delivered synchronously inside WinHttpCloseHandle with a pointer
 * to the closed handle, or after the running callback returns when the handle
 * is closed inside its own callback; closing before delivery started stops; closing a parent whose live descendants subscribe to
 * HANDLE_CLOSING stops. Exact Windows thread identity/timing of these
 * notifications is not claimed. DWORD args narrowed.
 */
#ifndef SE64_WINHTTP64_H
#define SE64_WINHTTP64_H
#include "abi.h"
#include "win64.h"
#include <pthread.h>
enum{SE_WH_MAX=256,SE_WH_SESSION=0,SE_WH_CONNECT=1,SE_WH_REQUEST=2};
#define SE_WH_BASE UINT64_C(0x7f00000000) /* distinct from stdio/other opaque token prefixes */
typedef struct{uint64_t token,parent,callback,context;int kind,dead,async,sent;uint32_t notify;uint16_t port;}SeWhHandle;
enum{SE_WH_EVENTS=32};
typedef struct{uint64_t handle,callback,context,closing_callback,closing_context;uint32_t status,error,result,state,closing;}SeWhEvent; /* state 0 free,1 queued,2 in callback; closing: handle closed inside it */
typedef struct{pthread_mutex_t gate;SeWhHandle handles[SE_WH_MAX];unsigned count;uint64_t sequence;SeWhEvent events[SE_WH_EVENTS];int last_event;}SeWinHttp;
static inline int se_winhttp_setup(SeWinHttp*s){
 if(!s)return -1;memset(s,0,sizeof *s);return pthread_mutex_init(&s->gate,NULL);
}
static inline void se_winhttp_destroy(SeWinHttp*s){pthread_mutex_destroy(&s->gate);memset(s,0,sizeof *s);}
static inline int se_wh_fail(SeCpu*c,uint32_t error){se_win_error(c,error);return se_crt_return(c,0);} /* FALSE/NULL */
static inline int se_wh_true(SeCpu*c){return se_crt_return(c,1);}
/* 0 ok; -1 engine error (c->error set); 87 invalid parameter. */
static inline int se_wh_wide(SeCpu*c,uint64_t address,unsigned char_limit){
 if(!address)return SE_OK;
 for(unsigned i=0;i<char_limit;++i){uint16_t unit=(uint16_t)se_load(c,address+(uint64_t)i*2,2);if(c->error)return -1;if(!unit)return SE_OK;}
 return 87; /* unterminated past the declared bound */
}
static inline int se_wh_wide_length(SeCpu*c,uint64_t address,uint64_t chars){ /* explicit length in chars */
 if(!address||!chars)return SE_OK;
 return se_ptr(c,address,chars*2,0)?SE_OK:(c->error?-1:87);
}
static inline int se_wh_find(SeWinHttp*s,uint64_t token){for(unsigned i=0;i<s->count;++i)if(!s->handles[i].dead&&s->handles[i].token==token)return(int)i;return -1;}
static inline int se_wh_find_any(SeWinHttp*s,uint64_t token){for(unsigned i=0;i<s->count;++i)if(s->handles[i].token==token)return(int)i;return -1;}
static inline int se_wh_kind(SeWinHttp*s,uint64_t token){int index=se_wh_find(s,token);return index<0?-1:s->handles[index].kind;}
static inline uint64_t se_wh_allocate(SeWinHttp*s,int kind,uint64_t parent,uint16_t port,int async){
 /* Closing a handle invalidates all descendants at once, so a dead slot is never
  * referenced as a live parent and can be reused; tokens stay unique by sequence. */
 unsigned slot=s->count;for(unsigned i=0;i<s->count;++i)if(s->handles[i].dead){slot=i;break;}
 if(slot==SE_WH_MAX||s->sequence==UINT32_MAX)return 0;
 uint64_t callback=0;uint32_t notify=0;int p=parent?se_wh_find(s,parent):-1;
 if(p>=0){async=s->handles[p].async;callback=s->handles[p].callback;notify=s->handles[p].notify;}
 uint64_t token=SE_WH_BASE+(++s->sequence);s->handles[slot]=(SeWhHandle){token,parent,callback,0,kind,0,async,0,notify,port};if(slot==s->count)++s->count;return token;
}
/* Gate held: distinguish the provider's registry/sequence limit from a
 * Windows allocation failure without publishing a token or consuming RET. */
static inline uint64_t se_wh_checked_allocate64(SeCpu*c,SeWinHttp*s,int kind,uint64_t parent,uint16_t port,int async){
 uint64_t token=se_wh_allocate(s,kind,parent,port,async);
 if(!token)se_capacity_stop64(c,s->sequence==UINT32_MAX?"winhttp_tokens":"winhttp_handles",s->sequence==UINT32_MAX?s->sequence:s->count,s->sequence==UINT32_MAX?UINT32_MAX:SE_WH_MAX,1);
 return token;
}
/* 1 when creating a child of `parent` would deliver HANDLE_CREATED. */
static inline int se_wh_created_notifies(SeWinHttp*s,uint64_t parent){int p=se_wh_find(s,parent);return p>=0&&s->handles[p].callback&&(s->handles[p].notify&UINT32_C(0x400));}
static inline int se_wh_async(SeWinHttp*s,uint64_t token){int index=se_wh_find(s,token);return index>=0&&s->handles[index].async;}
/* Call WINHTTP_STATUS_CALLBACK(hInternet,dwContext,dwStatus,lpvInfo,dwLength).
 * RSP is an entry return slot (RSP%16==8); up to16 info bytes are placed below
 * it, home space and the fifth stack argument follow Win64. Volatile registers
 * are the callee's; the caller restores RSP and returns through its own slot. */
static inline int se_wh_invoke(SeCpu*c,uint64_t callback,uint64_t handle,uint64_t context,uint32_t status,const uint8_t*info,uint32_t length){
 uint64_t saved=c->r[4];if(saved<0x60||(saved&15)!=8||length>16)return c->error=SE_ALIGNMENT;
 if(!se_ptr(c,saved-0x58,0x58,1))return c->error;
 uint64_t at=saved-0x18;for(uint32_t i=0;i<length;++i)se_store(c,at+i,info[i],1);
 se_store(c,saved-0x28,length,8);if(c->error)return c->error;
 c->r[1]=handle;c->r[2]=context;c->r[8]=status;c->r[9]=length?at:0;c->r[4]=saved-0x48;
 if(se_host_call64(c,callback,SE_CRT_RESUME))return c->error;
 if(c->r[4]!=saved-0x48)return c->error=SE_TARGET;
 c->r[4]=saved;return SE_OK;
}
static inline int se_winhttp_open_import(SeCpu*c,SeWinHttp*s){
 uint64_t agent=se_winarg(c,0),proxy=se_winarg(c,2),bypass=se_winarg(c,3);uint32_t access=(uint32_t)se_winarg(c,1),flags=(uint32_t)se_winarg(c,4);if(c->error)return c->error;
 int async=!!(flags&UINT32_C(0x10000000)); /* WINHTTP_FLAG_ASYNC */
 if(flags&~UINT32_C(0x10000000))return c->error=SE_TARGET; /* no other flag bits are declared here */
 if(access>1&&access!=3)return se_wh_fail(c,87);
 int failure=se_wh_wide(c,agent,256);if(failure<0)return c->error;
 if(access==1&&(proxy||bypass))return se_wh_fail(c,87); /* NO_PROXY: both must be NULL */
 if(access==3){if(!proxy)return se_wh_fail(c,87);
  failure=se_wh_wide(c,proxy,256);if(failure<0)return c->error;
  failure=se_wh_wide(c,bypass,256);if(failure<0)return c->error;}
 if(failure)return se_wh_fail(c,(uint32_t)failure);
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;uint64_t token=se_wh_checked_allocate64(c,s,SE_WH_SESSION,0,0,async);pthread_mutex_unlock(&s->gate);
 if(!token)return c->error;
 return se_crt_return(c,token);
}
static inline int se_winhttp_connect_import(SeCpu*c,SeWinHttp*s){
 uint64_t session=se_winarg(c,0),server=se_winarg(c,1),reserved=se_winarg(c,3);uint32_t port=(uint32_t)se_winarg(c,2);if(c->error)return c->error;
 if(reserved)return se_wh_fail(c,87);
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;int kind=se_wh_kind(s,session);pthread_mutex_unlock(&s->gate);
 if(kind!=SE_WH_SESSION)return se_wh_fail(c,6); /* ERROR_INVALID_HANDLE */
 int failure=se_wh_wide(c,server,256);if(failure<0)return c->error;
 if(!server||failure)return se_wh_fail(c,87);
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;if(se_wh_created_notifies(s,session)){pthread_mutex_unlock(&s->gate);return c->error=SE_TARGET;}
 uint64_t token=se_wh_checked_allocate64(c,s,SE_WH_CONNECT,session,(uint16_t)port,0);pthread_mutex_unlock(&s->gate);
 if(!token)return c->error;
 return se_crt_return(c,token);
}
static inline int se_winhttp_open_request_import(SeCpu*c,SeWinHttp*s){
 uint64_t connect=se_winarg(c,0),verb=se_winarg(c,1),object=se_winarg(c,2),version=se_winarg(c,3),referrer=se_winarg(c,4),accept=se_winarg(c,5);uint32_t flags=(uint32_t)se_winarg(c,6);if(c->error)return c->error;(void)flags;
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;int kind=se_wh_kind(s,connect);pthread_mutex_unlock(&s->gate);
 if(kind!=SE_WH_CONNECT)return se_wh_fail(c,6);
 for(unsigned slot=0;slot<6;++slot){uint64_t text=slot==0?verb:slot==1?object:slot==2?version:slot==3?referrer:0;
  if(text){int failure=se_wh_wide(c,text,2048);if(failure<0)return c->error;if(failure)return se_wh_fail(c,(uint32_t)failure);}}
 if(accept){ /* NULL-terminated LPCWSTR array */
  for(unsigned i=0;i<64;++i){uint64_t text=se_load(c,accept+(uint64_t)i*8,8);if(c->error)return c->error;
   if(!text)break;
   int failure=se_wh_wide(c,text,256);if(failure<0)return c->error;if(failure)return se_wh_fail(c,(uint32_t)failure);
   if(i==63)return c->error=SE_TARGET; /* unterminated accept-types array */}}
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;if(se_wh_created_notifies(s,connect)){pthread_mutex_unlock(&s->gate);return c->error=SE_TARGET;}
 uint64_t token=se_wh_checked_allocate64(c,s,SE_WH_REQUEST,connect,0,0);pthread_mutex_unlock(&s->gate);
 if(!token)return c->error;
 return se_crt_return(c,token);
}
/* No send ever succeeds, so response-side calls see the wrong handle state. */
static inline int se_wh_wire(SeCpu*c,SeWinHttp*s,uint64_t request){
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;int kind=se_wh_kind(s,request),async=se_wh_async(s,request);pthread_mutex_unlock(&s->gate);
 if(kind!=SE_WH_REQUEST)return se_wh_fail(c,6);
 if(async)return c->error=SE_TARGET; /* async completion/error delivery unmodeled */
 return se_wh_fail(c,12019); /* ERROR_WINHTTP_INCORRECT_HANDLE_STATE */
}
static inline int se_winhttp_send_request_import(SeCpu*c,SeWinHttp*s){
 uint64_t request=se_winarg(c,0),headers=se_winarg(c,1),optional=se_winarg(c,3);uint32_t header_length=(uint32_t)se_winarg(c,2),optional_length=(uint32_t)se_winarg(c,4);if(c->error)return c->error;
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;int kind=se_wh_kind(s,request),async=se_wh_async(s,request);pthread_mutex_unlock(&s->gate);
 if(kind!=SE_WH_REQUEST)return se_wh_fail(c,6);
 if(headers){int failure=header_length==UINT32_MAX?se_wh_wide(c,headers,2048):se_wh_wide_length(c,headers,header_length);
  if(failure<0)return c->error;if(failure)return se_wh_fail(c,(uint32_t)failure);}
 if(optional&&optional_length&&!se_ptr(c,optional,optional_length,0))return c->error;
 if(!async)return se_wh_fail(c,12007);
 uint64_t context=se_winarg(c,6);(void)se_winarg(c,5);if(c->error)return c->error;
 if(!se_ptr(c,c->r[4],8,0))return c->error;
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;
 int index=se_wh_find(s,request);SeWhHandle*h=&s->handles[index];s->last_event=-1;
 if(h->sent){pthread_mutex_unlock(&s->gate);return c->error=SE_TARGET;} /* resend after failure unmodeled */
 if(h->callback&&(h->notify&UINT32_C(0x3))){pthread_mutex_unlock(&s->gate);return c->error=SE_TARGET;} /* RESOLVING/RESOLVED_NAME delivery unmodeled */
 if(h->callback&&(h->notify&UINT32_C(0x200000))){
  int slot=-1;for(int i=0;i<SE_WH_EVENTS;++i)if(!s->events[i].state){slot=i;break;}
  if(slot<0){pthread_mutex_unlock(&s->gate);return c->error=SE_TARGET;}
  s->events[slot]=(SeWhEvent){request,h->callback,context,0,0,UINT32_C(0x200000),12007,5,1,0};s->last_event=slot;
 }
 h->sent=1;h->context=context;pthread_mutex_unlock(&s->gate);
 return se_crt_return(c,1); /* async: completion/error only through the callback */
}
/* Delivery entry for the embedder's guest thread: RCX = event index, RSP the
 * thread return slot. Calls the callback once with WINHTTP_ASYNC_RESULT, then
 * returns 0 through the slot (thread exit code). */
static inline int se_winhttp_deliver64(SeCpu*c,SeWinHttp*s){
 uint64_t index=c->r[1];if(index>=SE_WH_EVENTS)return c->error=SE_TARGET;
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;SeWhEvent e=s->events[index];
 if(e.state!=1||se_wh_find(s,e.handle)<0){pthread_mutex_unlock(&s->gate);return c->error=SE_TARGET;}
 s->events[index].state=2;pthread_mutex_unlock(&s->gate);
 uint8_t info[16]={0};for(unsigned i=0;i<8;++i)info[i]=(uint8_t)((uint64_t)e.result>>(8*i));for(unsigned i=0;i<4;++i)info[8+i]=(uint8_t)(e.error>>(8*i));
 uint64_t thread_return=c->r[4];if(se_wh_invoke(c,e.callback,e.handle,e.context,e.status,info,16))return c->error;
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;SeWhEvent done=s->events[index];s->events[index].state=0;pthread_mutex_unlock(&s->gate);
 if(done.closing&&done.closing_callback){ /* handle closed inside the callback: HANDLE_CLOSING after it returns, same thread */
  uint8_t handle_bytes[8];for(unsigned i=0;i<8;++i)handle_bytes[i]=(uint8_t)(e.handle>>(8*i));
  c->r[4]=thread_return;if(se_wh_invoke(c,done.closing_callback,e.handle,done.closing_context,UINT32_C(0x800),handle_bytes,8))return c->error;}
 return se_crt_return(c,0);
}
static inline int se_winhttp_add_request_headers_import(SeCpu*c,SeWinHttp*s){
 uint64_t request=se_winarg(c,0),headers=se_winarg(c,1);uint32_t length=(uint32_t)se_winarg(c,2),modifiers=(uint32_t)se_winarg(c,3);if(c->error)return c->error;(void)modifiers;
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;int kind=se_wh_kind(s,request);pthread_mutex_unlock(&s->gate);
 if(kind!=SE_WH_REQUEST)return se_wh_fail(c,6);
 if(headers){int failure=length==UINT32_MAX?se_wh_wide(c,headers,2048):se_wh_wide_length(c,headers,length);
  if(failure<0)return c->error;if(failure)return se_wh_fail(c,(uint32_t)failure);}
 return se_wh_true(c);
}
static inline int se_winhttp_set_timeouts_import(SeCpu*c,SeWinHttp*s){
 uint64_t handle=se_winarg(c,0);if(c->error)return c->error;
 (int32_t)se_winarg(c,1);(int32_t)se_winarg(c,2);(int32_t)se_winarg(c,3);(int32_t)se_winarg(c,4);if(c->error)return c->error;
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;int kind=se_wh_kind(s,handle);pthread_mutex_unlock(&s->gate);
 if(kind<0)return se_wh_fail(c,6);
 return se_wh_true(c); /* stored; no request ever proceeds far enough to use them */
}
static inline int se_winhttp_set_option_import(SeCpu*c,SeWinHttp*s){
 uint64_t handle=se_winarg(c,0),buffer=se_winarg(c,2);uint32_t length=(uint32_t)se_winarg(c,3);if(c->error)return c->error;(void)se_winarg(c,1);
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;int kind=se_wh_kind(s,handle);pthread_mutex_unlock(&s->gate);
 if(kind<0)return se_wh_fail(c,6);
 if(!buffer||!length)return se_wh_fail(c,87);
 if(!se_ptr(c,buffer,length,0))return c->error;
 if((uint32_t)se_winarg(c,1)==45){ /* WINHTTP_OPTION_CONTEXT_VALUE: DWORD_PTR used by later callbacks */
  if(length!=8)return se_wh_fail(c,122);uint64_t value=se_load(c,buffer,8);if(c->error)return c->error;
  if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;int index=se_wh_find(s,handle);if(index>=0)s->handles[index].context=value;pthread_mutex_unlock(&s->gate);}
 return se_wh_true(c); /* other options stored; effect unobservable offline (see header comment) */
}
/* Returns the previous callback; WINHTTP_INVALID_STATUS_CALLBACK (-1) on failure. */
static inline int se_winhttp_set_status_callback_import(SeCpu*c,SeWinHttp*s){
 uint64_t handle=se_winarg(c,0),callback=se_winarg(c,1);uint32_t notify=(uint32_t)se_winarg(c,2);if(c->error)return c->error;
 (void)se_winarg(c,3);if(c->error)return c->error;
 if(!se_ptr(c,c->r[4],8,0))return c->error; /* genuine return slot before any registry effect */
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;int index=se_wh_find(s,handle);
 if(index<0){pthread_mutex_unlock(&s->gate);se_win_error(c,6);return se_crt_return(c,UINT64_MAX);}
 uint64_t previous=s->handles[index].callback;s->handles[index].callback=callback;s->handles[index].notify=callback?notify:0;pthread_mutex_unlock(&s->gate);
 return se_crt_return(c,previous);
}
static inline int se_winhttp_receive_response_import(SeCpu*c,SeWinHttp*s){
 uint64_t request=se_winarg(c,0),reserved=se_winarg(c,1);if(c->error)return c->error;
 if(reserved)return se_wh_fail(c,87);
 return se_wh_wire(c,s,request);
}
static inline int se_winhttp_read_data_import(SeCpu*c,SeWinHttp*s){
 uint64_t request=se_winarg(c,0);if(c->error)return c->error;(void)se_winarg(c,1);(uint32_t)se_winarg(c,2);(uint64_t)se_winarg(c,3);if(c->error)return c->error;
 return se_wh_wire(c,s,request);
}
static inline int se_winhttp_write_data_import(SeCpu*c,SeWinHttp*s){
 uint64_t request=se_winarg(c,0);if(c->error)return c->error;(void)se_winarg(c,1);(uint32_t)se_winarg(c,2);(uint64_t)se_winarg(c,3);if(c->error)return c->error;
 return se_wh_wire(c,s,request);
}
static inline int se_winhttp_query_data_available_import(SeCpu*c,SeWinHttp*s){
 uint64_t request=se_winarg(c,0);if(c->error)return c->error;(uint64_t)se_winarg(c,1);if(c->error)return c->error;
 return se_wh_wire(c,s,request);
}
static inline int se_winhttp_query_headers_import(SeCpu*c,SeWinHttp*s){
 uint64_t request=se_winarg(c,0),name=se_winarg(c,2);if(c->error)return c->error;
 (uint32_t)se_winarg(c,1);(uint64_t)se_winarg(c,3);(uint64_t)se_winarg(c,4);(uint64_t)se_winarg(c,5);if(c->error)return c->error;
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;int kind=se_wh_kind(s,request);pthread_mutex_unlock(&s->gate);
 if(kind!=SE_WH_REQUEST)return se_wh_fail(c,6);
 int failure=se_wh_wide(c,name,256);if(failure<0)return c->error;if(failure)return se_wh_fail(c,(uint32_t)failure);
 return se_wh_fail(c,12019); /* no response received; synchronous even for async handles */
}
static inline int se_winhttp_close_handle_import(SeCpu*c,SeWinHttp*s){
 uint64_t token=se_winarg(c,0);if(c->error)return c->error;
 if(pthread_mutex_lock(&s->gate))return c->error=SE_TRAP;int index=se_wh_find(s,token);
 if(index<0){pthread_mutex_unlock(&s->gate);return se_wh_fail(c,6);}
 int deferred=-1;
 for(unsigned i=0;i<SE_WH_EVENTS;++i)if(s->events[i].state&&s->events[i].handle==token){
  if(s->events[i].state!=2||s->events[i].closing){pthread_mutex_unlock(&s->gate);return c->error=SE_TARGET;} /* close before delivery started: cancellation unmodeled */
  deferred=(int)i;}
 for(unsigned i=0;i<s->count;++i){if(i==(unsigned)index||s->handles[i].dead||!s->handles[i].callback||!(s->handles[i].notify&UINT32_C(0x800)))continue;
  for(uint64_t up=s->handles[i].parent;up;){int k=se_wh_find_any(s,up);if(k<0)break;if(k==index){pthread_mutex_unlock(&s->gate);return c->error=SE_TARGET;}up=s->handles[k].parent;}}
 uint64_t closing_context=s->handles[index].context,closing_callback=(s->handles[index].callback&&(s->handles[index].notify&UINT32_C(0x800)))?s->handles[index].callback:0;
 if(deferred>=0){s->events[deferred].closing=1;s->events[deferred].closing_callback=closing_callback;s->events[deferred].closing_context=closing_context;closing_callback=0;}
 if(closing_callback&&!se_ptr(c,c->r[4]-0x58,0x60,1)){pthread_mutex_unlock(&s->gate);return c->error;}
 s->handles[index].dead=1; /* closing a parent invalidates every descendant */
 for(unsigned pass=0;pass<SE_WH_MAX;++pass){int changed=0;
  for(unsigned i=0;i<s->count;++i)if(!s->handles[i].dead&&s->handles[i].parent){
   int parent=se_wh_find_any(s,s->handles[i].parent);
   if(parent>=0&&s->handles[parent].dead){s->handles[i].dead=1;changed=1;}}
  if(!changed)break;}
 pthread_mutex_unlock(&s->gate);
 if(closing_callback){ /* WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING with a pointer to the handle */
  uint8_t info[8];for(unsigned i=0;i<8;++i)info[i]=(uint8_t)(token>>(8*i));
  if(se_wh_invoke(c,closing_callback,token,closing_context,UINT32_C(0x800),info,8))return c->error;
 }
 return se_wh_true(c);
}
#endif
