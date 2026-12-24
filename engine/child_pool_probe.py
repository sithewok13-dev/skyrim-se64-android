"""Opt-in diagnostic of original pool children after a strict main-first prefix.

Not an original concurrent oracle, game boot or thread teardown implementation.
The accepted default prefix must remain byteidentical. Compile/run diagnostics
under an external deadline, with private original inputs and fresh fixture dirs.
"""
SHIMS = r'''static int child_dispatch_armed;static int child_after_strict_prefix;static int main_vm_commit_expanded;
struct SePacingCtx64{SeExecutionTurn*turn;int failed;};
static uint64_t se_pacing_now_ns64(void*user){struct timespec ts;(void)user;if(clock_gettime(CLOCK_MONOTONIC,&ts))return 0;return (uint64_t)ts.tv_sec*1000000000u+(uint64_t)ts.tv_nsec;}
static void se_pacing_turn_leave64(void*user){struct SePacingCtx64*ctx=user;if(se_execution_leave(ctx->turn))ctx->failed=1;}
static void se_pacing_turn_enter64(void*user){struct SePacingCtx64*ctx=user;if(se_execution_enter(ctx->turn))ctx->failed=1;}
static void se_pacing_wait_ns64(void*user,uint64_t delta){(void)user;struct timespec d={(time_t)(delta/1000000000u),(long)(delta%1000000000u)};while(nanosleep(&d,&d)&&errno==EINTR){}}
static void se_pacing_yield64(void*user){(void)user;sched_yield();}
/* Guest time dilation (opt-in experiment, time_scale64.h): SE64_TIME_SCALE=<divisor>.
 * Every guest-visible advancing clock (QPC/_Query_perf_counter, _Xtime_get_ticks,
 * GetLocalTime/_ftime64 wall clock, GetTickCount/timeGetTime/message tick) advances at
 * real/divisor; every finite guest timeout/sleep (Sleep/SleepEx, WaitForSingleObject(+Ex,
 * incl. mutex), WaitForMultipleObjects, SleepConditionVariableCS, _Thrd_sleep steps) lasts
 * guest*divisor real ms. Unset/invalid = exact identity (divisor 1, NULL scale). The strict
 * prefix is unaffected: unarmed dispatch keeps the byte-identical stops and the frozen
 * prefix fixtures (GetSystemTimeAsFileTime/_time64/GetTickCount64) keep their values. */
static SeTimeScale64 child_time_scale_state;static pthread_once_t child_time_scale_once=PTHREAD_ONCE_INIT;
static SeScaledTickcount64 child_guest_ticks={.gate=PTHREAD_MUTEX_INITIALIZER};
static void child_time_scale_init(void){
 se_time_scale_setup64(&child_time_scale_state,SE_TIME_SCALE_ENV64);
 win.time_scale=&child_time_scale_state; /* SleepConditionVariableCS timeouts */
 child_guest_ticks.scale=&child_time_scale_state; /* GetTickCount/timeGetTime/message tick */
}
static const SeTimeScale64*child_time_scale(void){pthread_once(&child_time_scale_once,child_time_scale_init);return child_time_scale_state.divisor>1?&child_time_scale_state:(const SeTimeScale64*)0;}
static SeMutexes64 child_mutexes;static int child_mutexes_ready;
static int child_mutex_call(SeCpu*c,unsigned api){
 uint64_t pc=c->rip,args[3]={se_winarg(c,0),se_winarg(c,1),se_winarg(c,2)};
 int waiting=0;if(api==SE_MUTEX_RELEASE64){pthread_mutex_lock(&child_mutexes.gate);SeMutex64*p=se_mutex_locked64(&child_mutexes,args[0]);waiting=p&&p->waiters;pthread_mutex_unlock(&child_mutexes.gate);}
 SeCpu peek=*c;peek.error=0;uint64_t genuine_return=se_load(&peek,c->r[4],8);
 if(api==SE_MUTEX_WAIT64)se64_sync_record_at(c,pc,SE64_SYNC_WAIT_IN,args,1,args[1],0,0,0);
 int rc=api==SE_MUTEX_WAIT64?se_execution_mutex_wait_import64_scaled(c,c->execution_context,&child_mutexes,child_time_scale()):se_mutex_import64(c,&child_mutexes,api);
 if(api==SE_MUTEX_WAIT64)se64_sync_record_at(c,pc,SE64_SYNC_WAIT_OUT,args,1,args[1],c->r[0],0,0);
 if(!rc&&waiting&&api==SE_MUTEX_RELEASE64&&c->execution_context&&se_execution_handoff(c,c->execution_context,1))return c->error;
 const char*name=api==SE_MUTEX_CREATE64?"CreateMutexW":api==SE_MUTEX_RELEASE64?"ReleaseMutex":api==SE_MUTEX_CLOSE64?"CloseHandle_mutex":"WaitForSingleObject_mutex";
 unsigned count=api==SE_MUTEX_CREATE64?3:api==SE_MUTEX_WAIT64?2:1;
 fprintf(stderr,"original_%s callsite=0x%llx",name,(unsigned long long)pc);
 for(unsigned i=0;i<count;++i)fprintf(stderr," arg%u=0x%llx",i,(unsigned long long)args[i]);
 fprintf(stderr," result=0x%llx status=%d LastError=%u genuine_return=0x%llx return_observer_error=%d\n",(unsigned long long)c->r[0],rc,c->last_error,(unsigned long long)genuine_return,peek.error);
 return rc;
}
static int fixture_scan_float(SeCpu*c);
static int child_scan(SeCpu*c){
 if(!child_dispatch_armed)return fixture_scan_float(c);
 uint64_t format=se_winarg(c,3);if(c->error)return c->error;
 if(se_load(c,format,1)=='%'&&se_load(c,format+1,1)=='x'&&!se_load(c,format+2,1)){
  uint64_t source=se_winarg(c,1),arguments=se_winarg(c,5);if(c->error)return c->error;
  int rc=se_scan_hex_import(c);fprintf(stderr,"original_scan_hex source=0x%llx result=0x%llx status=%d",(unsigned long long)source,(unsigned long long)c->r[0],rc);
  if(!rc&&c->r[0]==1){uint64_t destination=se_load(c,arguments,8);fprintf(stderr," destination=0x%llx value=0x%llx",(unsigned long long)destination,(unsigned long long)se_load(c,destination,4));}
  fputc('\n',stderr);return c->error?c->error:rc;
 }
 if(se_load(c,format,1)=='%'&&(se_load(c,format+1,1)=='d'||se_load(c,format+1,1)=='u')&&!se_load(c,format+2,1)){
  uint64_t source=se_winarg(c,1),arguments=se_winarg(c,5);if(c->error)return c->error;
  int rc=se_scan_decimal_import(c);fprintf(stderr,"original_scan_decimal source=0x%llx result=0x%llx status=%d",(unsigned long long)source,(unsigned long long)c->r[0],rc);
  if(!rc&&c->r[0]==1){uint64_t destination=se_load(c,arguments,8);fprintf(stderr," destination=0x%llx value=0x%llx",(unsigned long long)destination,(unsigned long long)se_load(c,destination,4));}
  fputc('\n',stderr);return c->error?c->error:rc;
 }
 if(c->error)return c->error;return fixture_scan_float(c);
}
/* Opt-in child dispatch shims. Unarmed calls reproduce the previous explicit
 * SE_TARGET stop byte-for-byte; armed turns (main or child) release the
 * execution gate around blocking object waits instead of parking it. */
static int child_exit_thread(SeCpu*c){
 /* se64-glm-fatalstops: labelled fatal line before the thread-terminal stop/exit. */
 if(!child_dispatch_armed){se64_fatalstop64(c,"ExitThread");c->rip=UINT64_C(0x7001000360);return c->error=SE_TARGET;}
 uint64_t code=se_winarg(c,0);if(c->error)return c->error;
 uint64_t mutex_tid=0;if(se_mutex_thread_id64(c,&child_mutexes,&mutex_tid)){se64_fatalstop64(c,"ExitThread");return c->error;}
 if(!se_mutex_can_exit64(&child_mutexes,mutex_tid)){se64_fatalstop64(c,"ExitThread");return c->error=SE_TARGET;}
 se64_fatalstop64(c,"ExitThread");
 fprintf(stderr,"child_import ExitThread code=0x%llx\n",(unsigned long long)code);
 return se_thread_exit_import(c);
}
static int child_resume_thread(SeCpu*c){
 uint64_t handle=se_winarg(c,0);if(c->error)return c->error;
 fprintf(stderr,"child_import ResumeThread handle=0x%llx\n",(unsigned long long)handle);
 return se_thread_import(c,&guest_threads.native,SE_THREAD_RESUME);
}
static int child_wait_object(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(child_dispatch_armed&&se_mutex_range64(se_winarg(c,0)))return child_mutex_call(c,SE_MUTEX_WAIT64);
 if(!child_dispatch_armed||!turn||!turn->held)return se_waitable_import(c,&events,&semaphores,1);
 uint64_t pc=c->rip,handle=se_winarg(c,0),ms=se_winarg(c,1);if(c->error)return c->error;
 se64_sync_record_at(c,pc,SE64_SYNC_WAIT_IN,&handle,1,ms,0,0,0);
 int rc=se_execution_wait_import(c,turn,&events,&semaphores,&guest_threads.native);
 se64_sync_record_at(c,pc,SE64_SYNC_WAIT_OUT,&handle,1,ms,c->r[0],0,0);
 static SeDrvLog64 drvlog_wait_object;if(se64_hot_log_take64(&drvlog_wait_object,rc)){fprintf(stderr,"child_import WaitForSingleObject handle=0x%llx ms=%llu main=%d\n",(unsigned long long)handle,(unsigned long long)ms,turn==&main_guest_turn);se64_log_tick64();}return rc;
}
/* WaitForSingleObjectEx with bAlertable=FALSE has WaitForSingleObject
 * semantics. Alertable waits need APC delivery, which is not modelled: stop. */
static int child_wait_object_ex(SeCpu*c){
 uint64_t alertable=se_winarg(c,2);if(c->error)return c->error;
 if((uint32_t)alertable){c->rip=UINT64_C(0x7001000040);return c->error=SE_TARGET;}
 return child_wait_object(c);
}
static _Thread_local uint64_t fixture[6];
static uint64_t child_fixture_seed[6];
static uint8_t child_errno_cells[SE_THREAD_MAX*64];static int child_errno_ready;
static uint8_t child_tm_cells[(SE_THREAD_MAX+1)*128];static int child_tm_ready;
static SeCrt*child_process_crt;
static SeVm*child_process_vm;
static uint64_t fixture_thread(void*),fixture_process(void*);
static _Thread_local SeCpu*child_current_cpu;
static int dispatch(SeCpu*,uint64_t);
static int child_diagnostic_dispatch(SeCpu*c,uint64_t target){
 uint64_t allocator=target==UINT64_C(0x140cc6e10)?c->r[1]:0;
 if(allocator)fprintf(stderr,"child_original_allocator_ctor object=0x%llx size=0x%llx initial=0x%llx parent=0x%llx\n",(unsigned long long)allocator,(unsigned long long)c->r[2],(unsigned long long)c->r[8],(unsigned long long)c->r[9]);
 if(target==UINT64_C(0x140d00c60)){
  uint32_t count=(uint32_t)se_load(c,UINT64_C(0x143272f80),4);
  fprintf(stderr,"child_original_thread_init count=%u tls=0x%llx\n",count,(unsigned long long)se_load(c,se_load(c,c->gs_base+0x58,8),8));
  for(unsigned i=0;i<count&&i<16;++i){uint64_t object=se_load(c,UINT64_C(0x143272f90)+8*i,8),table=object?se_load(c,object,8):0;fprintf(stderr,"child_init[%u] object=0x%llx target=0x%llx\n",i,(unsigned long long)object,(unsigned long long)(table?se_load(c,table+8,8):0));}
 }
 int rc=dispatch(c,target);
 if(!rc&&child_dispatch_armed&&c->execution_context!=&main_guest_turn&&c->rip==guest_threads.config.return_pc){
  uint64_t tid=0;
  if(se_mutex_thread_id64(c,&child_mutexes,&tid)||!se_mutex_can_exit64(&child_mutexes,tid))rc=c->error=SE_TARGET;
 }
 if(allocator)fprintf(stderr,"child_original_allocator_ctor_done head=0x%llx LastError=%u status=%d\n",(unsigned long long)se_load(c,allocator+0x40,8),c->last_error,rc);
 if(target==UINT64_C(0x140d00c60)){
  uint64_t tls=se_load(c,se_load(c,c->gs_base+0x58,8),8);
  fprintf(stderr,"child_original_thread_init_done rc=%d tls_allocator_head=0x%llx\n",rc,(unsigned long long)se_load(c,tls+0x710,8));
 }
 if(rc&&rc!=SE_GUEST_THREAD_EXIT){
  fprintf(stderr,"child_frontier target=0x%llx rip=0x%llx error=%d tid=%llu steps=%llu rcx=0x%llx rdx=0x%llx r8=0x%llx r9=0x%llx\n",(unsigned long long)target,(unsigned long long)c->rip,rc,(unsigned long long)se_load(c,c->gs_base+0x48,8),(unsigned long long)c->steps,(unsigned long long)c->r[1],(unsigned long long)c->r[2],(unsigned long long)c->r[8],(unsigned long long)c->r[9]);
  for(unsigned i=0;i<16;++i)fprintf(stderr,"child_gpr[%u]=0x%llx%s",i,(unsigned long long)c->r[i],i==15?"\n":" ");
  if(rc==SE_MEMORY&&main_guest_turn.space){/* Diagnostic only: the D3D11 Map window regions at the fault. */
   SeHeap*h=main_guest_turn.space;fprintf(stderr,"child_memory_frontier cpu_regions=%zu space_regions=%zu same_array=%d\n",c->region_count,h->count,c->regions==h->regions);
   for(size_t i=0;i<h->count;++i)if(h->regions[i].base>=UINT64_C(0x7d30000000)&&h->regions[i].base<UINT64_C(0x7d32000000))fprintf(stderr,"child_memory_window index=%zu base=0x%llx size=%llu writable=%d owned=%d\n",i,(unsigned long long)h->regions[i].base,(unsigned long long)h->regions[i].size,(int)h->regions[i].writable,(int)h->owned[i]);
  }
  if(rc==SE_STEPS){/* Diagnostic only: image-text return candidates on the guest stack, outermost last. */
   SeCpu peek=*c;unsigned shown=0;fprintf(stderr,"child_stack_returns depth=%u limit=%u",c->call_depth,c->call_limit);
   for(uint64_t a=c->r[4];a<c->r[4]+0x40000&&shown<400;a+=8){peek.error=0;uint64_t v=se_load(&peek,a,8);if(peek.error)break;if(v>=UINT64_C(0x140001000)&&v<UINT64_C(0x1416a0000)){fprintf(stderr," 0x%llx",(unsigned long long)v);++shown;}}
   fputc('\n',stderr);}
  se64_sync_dump();fflush(stderr);_exit(90); /* Own diagnostic process only. No guest completion. */
 }
 return rc;
}
static int child_fixture_start(void*context,SeCpu*c,uint32_t id){
 (void)id;unsigned index;
 for(index=0;index<SE_THREAD_MAX;++index)if(&guest_threads.slots[index].cpu==c)break;
 if(index==SE_THREAD_MAX)return c->error=SE_TARGET;
 /* Per-thread CRT cells belong to the new identity, even when its guest
  * CPU/TEB address reuses an exited, joined owner's storage slot. */
 memset(child_errno_cells+64*index,0,64);memset(child_tm_cells+128*(index+1),0,128);
 memcpy(fixture,context,sizeof(fixture));child_current_cpu=c;c->dispatch=child_diagnostic_dispatch;return 0;
}
static uint64_t child_win_thread(void*unused){(void)unused;return child_current_cpu?se_load(child_current_cpu,child_current_cpu->gs_base+0x48,8):fixture_thread(NULL);}
static int child_win_delete_cs(SeCpu*c){
 if(!child_dispatch_armed){c->rip=UINT64_C(0x7001000240);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,address=se_winarg(c,0);SeCpu peek=*c;peek.error=0;uint64_t genuine_return=se_load(&peek,c->r[4],8);
 int rc=se_win_import(c,&win,SE_WIN_DELETE_CS);
 fprintf(stderr,"original_DeleteCriticalSection callsite=0x%llx address=0x%llx result=0x%llx status=%d LastError=%u genuine_return=0x%llx return_observer_error=%d\n",(unsigned long long)pc,(unsigned long long)address,(unsigned long long)c->r[0],rc,c->last_error,(unsigned long long)genuine_return,peek.error);
 return rc;
}
static int child_win_init_cs_void(SeCpu*c){
 if(!child_dispatch_armed)return se_win_import(c,&win,SE_WIN_INIT_CS_VOID);
 uint64_t pc=c->rip,address=c->r[1];unsigned before,after,capacity,duplicate=0;
 pthread_mutex_lock(&win.gate);before=win.cs_count;capacity=win.cs_capacity;
 for(unsigned i=0;i<win.cs_count;++i)if(se_win_cs_at(&win,i)->active&&se_win_cs_at(&win,i)->address==address){duplicate=1;break;}
 pthread_mutex_unlock(&win.gate);
 int rc=se_win_import(c,&win,SE_WIN_INIT_CS_VOID);
 pthread_mutex_lock(&win.gate);after=win.cs_count;pthread_mutex_unlock(&win.gate);
 fprintf(stderr,"original_InitCS_void callsite=0x%llx address=0x%llx count_before=%u count_after=%u capacity=%u duplicate_before=%u LastError=%u result=0x%llx status=%d\n",(unsigned long long)pc,(unsigned long long)address,before,after,capacity,duplicate,c->last_error,(unsigned long long)c->r[0],rc);
 return rc;
}
static int child_win_enter(SeCpu*c){
 if(!child_dispatch_armed)return se_win_import(c,&win,SE_WIN_ENTER_CS);
 SeExecutionTurn*turn=c->execution_context;if(!turn||!turn->held)return c->error=SE_TARGET;
 if(turn->process!=&guest_execution){fprintf(stderr,"original_EnterCS_bad_turn turn=%p process=%p held=%d space=%p main=%d\n",(void*)turn,(void*)turn->process,turn->held,(void*)turn->space,turn==&main_guest_turn);c->rip=UINT64_C(0x7001000260);return c->error=SE_TARGET;}
 uint64_t address=c->r[1];int rc=se_execution_win_import(c,turn,&win,SE_WIN_ENTER_CS);
 if(rc){int inactive=0;pthread_mutex_lock(&win.gate);for(unsigned i=0;i<win.cs_count;++i)if(se_win_cs_at(&win,i)->address==address&&!se_win_cs_at(&win,i)->active)inactive=1;unsigned n=win.cs_count;pthread_mutex_unlock(&win.gate);
  fprintf(stderr,"original_EnterCS_failed address=0x%llx registry_count=%u deleted_entry=%d status=%d\n",(unsigned long long)address,n,inactive,rc);}
 return rc;
}
static int child_win_leave(SeCpu*c){
 if(!child_dispatch_armed)return se_win_import(c,&win,SE_WIN_LEAVE_CS);
 SeExecutionTurn*turn=c->execution_context;if(!turn||!turn->held)return c->error=SE_TARGET;
 int rc=se_execution_win_import(c,turn,&win,SE_WIN_LEAVE_CS);return rc;
}
static int child_sem_release(SeCpu*c){
 uint64_t pc=c->rip,handle=se_winarg(c,0);int waiting=0;if(c->error)return c->error;
 pthread_mutex_lock(&semaphores.gate);SeSemaphore*p=se_sem_locked(&semaphores,handle);waiting=p&&p->waiters;pthread_mutex_unlock(&semaphores.gate);
 uint32_t amount=(uint32_t)se_winarg(c,1);uint64_t previous_out=se_winarg(c,2);if(c->error)return c->error;
 int rc=se_sem_import(c,&semaphores,SE_SEM_RELEASE);uint32_t previous=previous_out?(uint32_t)se_load(c,previous_out,4):0;if(c->error)return c->error;se64_sync_record_at(c,pc,SE64_SYNC_RELEASE_SEM,&handle,1,0,c->r[0],amount,previous);
 if(!rc&&waiting&&child_dispatch_armed&&c->execution_context&&se_execution_handoff(c,c->execution_context,1))return c->error;
 return rc;
}
static int child_win_init_cs_spin(SeCpu*c){
 uint64_t pc=c->rip,address=c->r[1];int rc=se_win_import(c,&win,SE_WIN_INIT_CS);static unsigned logs;
 if(logs++<32||rc||!c->r[0])fprintf(stderr,"original_InitCS_spin callsite=0x%llx address=0x%llx result=0x%llx LastError=%u status=%d\n",(unsigned long long)pc,(unsigned long long)address,(unsigned long long)c->r[0],c->last_error,rc);
 return rc;
}
static int child_atexit(SeCpu*c){
 /* ATEXIT belongs to the process registry; this does not share thread errno. */
 return se_crt_import(c,child_dispatch_armed?child_process_crt:&crt,SE_CRT_ATEXIT);
}
static int child_malloc(SeCpu*c){
 if(!child_dispatch_armed||c->execution_context==&main_guest_turn)return se_heap_malloc_import(c,&crt,&heap);
 SeExecutionTurn*turn=c->execution_context;
 if(!turn||!turn->held||!turn->space)return c->error=SE_TARGET;
 uint64_t request=se_winarg(c,0),n=request?request:1;SeHeap*h=turn->space;
 if(c->error)return c->error;
 /* Successful allocations use the process heap. Child OOM/CRT errno and
  * new-handler handling remain unsupported, and stop before errno mutation. */
 if(h->arena_data){
  /* Post-prefix arena (shared process heap): predict exhaustion before any errno change. */
  unsigned k=se_arena_class64(n);uint64_t size=UINT64_C(16)<<k;
  if(n>h->arena_size||!((k<SE_ARENA_CLASSES64&&h->arena_free[k])||(h->arena_top<=h->arena_size&&size<=h->arena_size-h->arena_top))){
   fprintf(stderr,"child_arena_bound request=%llu top=%llu size=%llu\n",(unsigned long long)request,(unsigned long long)h->arena_top,(unsigned long long)h->arena_size);return c->error=SE_TARGET;}
 }else{
 if(h->cursor>UINT64_MAX-15)return c->error=SE_TARGET;
 uint64_t offset=(h->cursor+15)&~UINT64_C(15);
 if(n>SIZE_MAX||offset>h->size||n>h->size-offset||h->count>=SE_HEAP_REGIONS){
  fprintf(stderr,"child_heap_bound request=%llu cursor=%llu size=%llu regions=%zu\n",(unsigned long long)request,(unsigned long long)h->cursor,(unsigned long long)h->size,h->count);return c->error=SE_TARGET;
 }
 }
 uint64_t result=se_heap_malloc(c,&crt,h,request);
 if(c->error)return c->error;
 return se_crt_return(c,result);
}
static int child_virtual_alloc(SeCpu*c){
 if(!child_dispatch_armed)return se_vm_alloc_import(c,&vm);
 SeExecutionTurn*turn=c->execution_context;
 if(!turn||!turn->held||!child_process_vm||child_process_vm->space!=turn->space)return c->error=SE_TARGET;
 uint64_t address=se_winarg(c,0),size=se_winarg(c,1);uint32_t flags=(uint32_t)se_winarg(c,2);if(c->error)return c->error;
 /* The VM provider charges exact newly committed pages under its gate.
  * Recommit preserves contents and costs zero; never rewrite the caller RIP. */
 int rc=se_vm_alloc_import(c,child_process_vm);
 if(turn==&main_guest_turn&&(rc||!c->r[0]))fprintf(stderr,"main_VirtualAlloc_failure address=0x%llx size=0x%llx flags=0x%x result=0x%llx LastError=%u status=%d vm_base=0x%llx vm_size=0x%llx committed=0x%llx commit_limit=0x%llx reservations=%u\n",(unsigned long long)address,(unsigned long long)size,flags,(unsigned long long)c->r[0],c->last_error,rc,(unsigned long long)child_process_vm->base,(unsigned long long)child_process_vm->size,(unsigned long long)child_process_vm->committed,(unsigned long long)child_process_vm->commit_limit,child_process_vm->count);
 if(turn!=&main_guest_turn){static SeDrvLog64 drvlog_child_virtual_alloc;if(se64_log_take64(&drvlog_child_virtual_alloc,rc))fprintf(stderr,"child_VirtualAlloc address=0x%llx size=0x%llx flags=0x%x result=0x%llx LastError=%u status=%d\n",(unsigned long long)address,(unsigned long long)size,flags,(unsigned long long)c->r[0],c->last_error,rc);}
 return rc;
}
static int child_virtual_free(SeCpu*c){
 if(!child_dispatch_armed){c->rip=UINT64_C(0x7001000310);return c->error=SE_TARGET;}
 SeExecutionTurn*turn=c->execution_context;
 if(!turn||!turn->held||!child_process_vm||child_process_vm->space!=turn->space)return c->error=SE_TARGET;
 uint64_t address=se_winarg(c,0),size=se_winarg(c,1),before=child_process_vm->committed;uint32_t flags=(uint32_t)se_winarg(c,2);if(c->error)return c->error;
 int rc=se_vm_free_import(c,child_process_vm);
 fprintf(stderr,"original_VirtualFree address=0x%llx size=0x%llx flags=0x%x result=%llu committed_before=%llu committed_after=%llu status=%d\n",(unsigned long long)address,(unsigned long long)size,flags,(unsigned long long)c->r[0],(unsigned long long)before,(unsigned long long)child_process_vm->committed,rc);
 return rc;
}
static uint64_t child_fixture_thread(void*raw){SeCpu*c=raw;if(child_dispatch_armed&&c&&c->execution_context&&c->execution_context!=&main_guest_turn)return se_load(c,c->gs_base+0x48,8);return fixture_thread(NULL);}
static uint64_t child_fixture_process(void*raw){SeCpu*c=raw;if(child_dispatch_armed&&c&&c->execution_context&&c->execution_context!=&main_guest_turn)return se_load(c,c->gs_base+0x40,8);return fixture_process(NULL);}

static void child_observe_dispatch_object(SeCpu*c,uint64_t target){
 if(!child_dispatch_armed||c->execution_context!=&main_guest_turn)return;
 SeCpu peek=*c;peek.error=0;uint64_t caller=se_load(&peek,c->r[4],8);if(!peek.error)fprintf(stderr,"observed_dispatch_return target=0x%llx return=0x%llx\n",(unsigned long long)target,(unsigned long long)caller);peek.error=0;uint64_t table=se_load(&peek,c->r[1],8);if(peek.error||table<UINT64_C(0x140000000))return;
 uint64_t words[32];unsigned count=0,found=0;
 for(;count<32;++count){words[count]=se_load(&peek,table+8*count,8);if(peek.error)break;if(words[count]==target)found=1;}
 if(!found)return;
 fprintf(stderr,"observed_dispatch_object object=0x%llx table=0x%llx target=0x%llx entries=%u",(unsigned long long)c->r[1],(unsigned long long)table,(unsigned long long)target,count);
 for(unsigned i=0;i<count;++i)fprintf(stderr," entry%u=0x%llx",i,(unsigned long long)words[i]);fputc('\n',stderr);
}

'''

RUN_PHASE = r'''/* Release main-first admission and admit environment quanta at the checkpoint.
 * No guest bytes/clock anchors are changed by this host-only transition. */
if(main_guest_turn.held&&se_execution_quantum_checkpoint64(&c,&main_guest_turn))return 6;
if(child_dispatch_armed&&guest_threads.native.count&&main_guest_turn.held){
        /* Opt-in native child dispatch after the bounded main-first profile.
         * Release the turn so the originally unsuspended starter child
         * executes its original full64 entry through the same translated
         * dispatch with private stack/TEB/static-TLS. The harness never
         * resumes the CREATE_SUSPENDED peers: original code owns their
         * lifetimes, so suspended peers remain pending until original ResumeThread. Joins are
         * deadline-bounded, and the final turn reacquire is itself bounded:
         * children yield at their 1024-step quantum or park in
         * gate-releasing waits, but a provider that blocks while holding
         * the gate is an unresolved gap handled by exiting 7 (an external
         * process timeout still applies). */
        long child_ms=15000;const char*child_env=getenv("SE64_CHILD_MS");
        if(child_env){long v=strtol(child_env,NULL,10);if(v>=1000&&v<=120000)child_ms=v;}
        guest_threads.providers.step_limit=UINT64_C(2000000);
        const char*step_env=getenv("SE64_CHILD_STEPS");
        if(step_env){uint64_t limit=strtoull(step_env,NULL,10);if(limit<UINT64_C(2000000)||limit>UINT64_C(1000000000000000))_exit(12);guest_threads.providers.step_limit=limit;}
        /* Host recursion bound for translated child calls (not the guest stack); same range as main. */
        const char*child_call_env=getenv("SE64_CHILD_CALL_LIMIT");
        if(child_call_env){unsigned long limit=strtoul(child_call_env,NULL,10);if(limit<64||limit>2048)_exit(12);guest_threads.providers.call_limit=(unsigned)limit;}
        /* The accepted main-only fixture budgets just4096 bytes. This
         * separately labelled child profile admits up to1MiB of real native
         * allocations; existing addresses/bytes/cursor remain unchanged. */
        if(heap.base!=UINT64_C(0x800000000)||heap.size!=4096)_exit(9);
        heap.size=UINT64_C(0x100000);
        child_after_strict_prefix=1; /* post-prefix profiles (advancing QPC) start here */
        /* Opt-in post-prefix arena: one 1GiB lazily-zeroed region for CRT
         * allocations; the strict prefix and existing blocks are unchanged. */
        if(getenv("SE64_HEAP_ARENA")){SeCpu arena_cpu={.regions=heap.regions,.region_count=heap.count};int arena_rc=se_heap_enable_arena64(&arena_cpu,&heap,UINT64_C(0x800100000),UINT64_C(0xC0000000));
         if(arena_rc){fprintf(stderr,"main_heap_arena_failed rc=%d main_error=%d regions=%zu\n",arena_rc,c.error,heap.count);_exit(9);}c.region_count=heap.count;
         fprintf(stderr,"main_heap_arena_profile base=0x800100000 size=0xC0000000 after_strict_prefix=1 pow2_classes=1 zeroed=1 regions=%zu\n",heap.count);}
        if(se_execution_leave(&main_guest_turn))return 6;
        {SeCpu probe={0};struct timespec begin,now;
         if(clock_gettime(CLOCK_MONOTONIC,&begin))return 6;
         for(unsigned i=0;i<guest_threads.native.count;++i){
          long remaining=child_ms;
          if(!clock_gettime(CLOCK_MONOTONIC,&now))remaining=child_ms-((now.tv_sec-begin.tv_sec)*1000+(now.tv_nsec-begin.tv_nsec)/1000000);
          if(remaining<=0)break;
          (void)se_thread_operation(&probe,&guest_threads.native,SE_THREAD_WAIT,SE_THREAD_BASE+16*i,(uint32_t)remaining);probe.error=0;
         }}
        {struct timespec limit;
         if(clock_gettime(CLOCK_REALTIME,&limit))return 6;
         limit.tv_sec+=10;
         if(SE64_OS_MUTEX_TIMEDLOCK(&guest_execution.gate,&limit)){
          const char*fail_path=getenv("SE64_CHILD_REPORT");FILE*fail=fail_path&&*fail_path?fopen(fail_path,"w"):stderr;
          if(fail){fprintf(fail,"{\"armed\":true,\"reacquire\":\"timeout\",\"notes\":\"a child still held the execution gate after the deadline; exiting 7 without a child snapshot; run under an external process timeout\"}\n");if(fail!=stderr)fclose(fail);}
          _exit(7);
         }
         main_guest_turn.held=1;}
        se_execution_refresh(&c,&main_guest_turn);
        {uint64_t original_end=IMAGE_BASE+(uint64_t)size;const char*report_path=getenv("SE64_CHILD_REPORT");FILE*report=report_path&&*report_path?fopen(report_path,"w"):stderr;
         if(report){
          fprintf(report,"{\"armed\":true,\"children\":[");
          pthread_mutex_lock(&guest_threads.native.gate);
          for(unsigned i=0;i<guest_threads.native.count;++i){SeThread*p=&guest_threads.native.objects[i];SeGuestThreadSlot*s=&guest_threads.slots[i];
           if(i)fputc(',',report);
           fprintf(report,"{\"index\":%u,\"start\":\"%llu\",\"start_in_original\":%d,\"parameter\":\"%llu\",\"id\":%u,\"steps\":\"%llu\",\"rip\":\"%llu\",\"rip_in_original\":%d,\"cpu_error\":%d,\"fault\":%d,\"finished\":%u,\"exit_code\":%u,\"suspended\":%u,\"teb_self\":\"%llu\",\"teb_stack_base\":\"%llu\",\"teb_pid\":\"%llu\",\"teb_tid\":\"%llu\",\"tls_vector0\":\"%llu\"}",
            i,(unsigned long long)p->start,p->start>=IMAGE_BASE&&p->start<original_end,(unsigned long long)p->parameter,p->id,(unsigned long long)s->cpu.steps,(unsigned long long)s->cpu.rip,s->cpu.rip>=IMAGE_BASE&&s->cpu.rip<original_end,s->cpu.error,p->fault,p->finished,p->exit_code,p->suspended,
            (unsigned long long)se_load(&c,s->base+0x80030,8),(unsigned long long)se_load(&c,s->base+0x80008,8),(unsigned long long)se_load(&c,s->base+0x80040,8),(unsigned long long)se_load(&c,s->base+0x80048,8),(unsigned long long)se_load(&c,s->base+0x81000,8));
          }
          pthread_mutex_unlock(&guest_threads.native.gate);
          fprintf(report,"],\"semaphores\":[");
          pthread_mutex_lock(&semaphores.gate);
          for(unsigned i=0;i<semaphores.count;++i){SeSemaphore*p=&semaphores.objects[i];if(i)fputc(',',report);fprintf(report,"{\"handle\":\"0x%llx\",\"active\":%u,\"count\":%u,\"maximum\":%u,\"waiters\":%u}",(unsigned long long)(SE_SEM_BASE+16*i),p->active,p->count,p->maximum,p->waiters);}
          pthread_mutex_unlock(&semaphores.gate);
          fprintf(report,"],\"process_heap\":{\"cursor\":%llu,\"capacity\":%llu,\"regions\":%zu},\"notes\":\"only the originally unsuspended starter was initially dispatchable; no harness ResumeThread; deadline-bounded joins; bounded turn reacquire exiting 7 on gate timeout; original child bodies executed natively on HOST under sanitizers; steps may include dispatch so judge execution by start/rip/error, not steps alone; not an oracle-compared or Android profile\"}\n",(unsigned long long)heap.cursor,(unsigned long long)heap.size,heap.count);
          if(report!=stderr)fclose(report);
         }}
    }
'''

def replace_once(source, old, new):
    if source.count(old) != 1:
        raise ValueError(f"pool probe expected exactly one anchor: {old[:100]!r}")
    return source.replace(old, new, 1)

def patch_driver(source):
    # The main-first profile owns a long initial turn. Environment quanta are
    # admitted only by RUN_PHASE after serialization of the strict checkpoint.
    source = replace_once(source, 'if(se_execution_setup(&guest_execution))abort();',
                          'if(se_execution_setup(&guest_execution))abort();se_execution_defer_quantum64(&guest_execution);')
    source = replace_once(source, 'main_guest_turn=(SeExecutionTurn){&guest_execution,0,96000001,&heap};',
                          'main_guest_turn=(SeExecutionTurn){&guest_execution,0,96000001,&heap};if(se_execution_prefix_main64(&guest_execution,&main_guest_turn))abort();')
    source = replace_once(source, 'int main(int argc,char **argv){', '#if defined(__ANDROID__)\nextern void SDL_SetMainReady(void);\n#endif\nint main(int argc,char **argv){\n    se64_log_buffer_init64(); /* SE64_QUIET_LOG=1: one 64 KiB stderr buffer + <=1/s flush (drvlog64.h); before any guest thread exists */\n#if defined(__ANDROID__)\n    SDL_SetMainReady(); /* standalone driver ELF owns SDL startup (no SDLActivity main wrapper); DirectInput8Create needs SDL_INIT_EVENTS */\n    if(!getenv("SE64_ANDROID_AUDIO"))setenv("SDL_AUDIODRIVER","se64-none",1); /* explicit no-audio profile: XAudio2 Initialize fails (E_FAIL) and the original continues silently; GetDeviceDetails for an AAudio device is still open */\n#endif')
    source = replace_once(source, '#include "guest_threads.h"', '#include "guest_threads.h"\n#include "logical_processor_info64.h"\n#include "drvlog64.h"\n#include "fatalstop64.h"\n#include "watchdog64.h"\n#include "perfstats64.h"\n#include "srwlock64.h"\n#include "debugger64.h"\n#include "xtime64.h"\n#include "thrd_sleep64.h"\n#include "cxx_throw_diag64.h"\n#include "guid64.h"\n#include "mutex64.h"\n#include "sleep64.h"\n#include "scan_hex64.h"\n#include "scan_decimal64.h"\n#include "stock_objects64.h"\n#include "window_classes64.h"\n#include "rect64.h"\n#include "native_window_sdl.h"\n#include "window_request64.h"\n#include "default_window64.h"\n#include "cursor64.h"\n#include "focus64.h"\n#include "active_window64.h"\n#include "timer_caps64.h"\n#include "xinput_caps64.h"\n#include "hid_guid64.h"\n#include "thread_priority64.h"\n#include "owned_priority64.h"\n#include "hid_sets64.h"\n#include "hid_destroy64.h"\n#include "tickcount32.h"\n#include "audio_module64.h"\n#include "xaudio27_api.h"\n#include "tanf64.h"\n#include "cosf64.h"\n#include "floorf64.h"\n#include "logf64.h"\n#include "powf64.h"\n#include "towlower64.h"\n#include "toupper64.h"\n#include "absent_module64.h"\n#include "strncmp64.h"\n#include "ctype64.h"\n#include "atoi64.h"\n#include "ceilf64.h"\n#include "strnlen64.h"\n#include "strspn64.h"\n#include "strpbrk64.h"\n#include "strncpy64.h"\n#include "strtox64.h"\n#include "itoa_s64.h"\n#include "sqrt64.h"\n#include "sqrtf64.h"\n#include "native_sinf64.h"\n#include "atan2_64.h"\n#include "atan2f64.h"\n#include "fmod64.h"\n#include "fmodf64.h"\n#include "approx_zen4_table64.h"\n#include "fdtest64.h"\n#include "atof64.h"\n#include "mbstowcs_s64.h"\n#include "wcstombs64.h"\n#include "wide_to_utf8_64.h"\n#include "rtdynamiccast64.h"\n#include "msvcp140_64.h"\n#include "ceil64.h"\n#include "floor64.h"\n#include "exp64.h"\n#include "expf64.h"\n#include "log64.h"\n#include "log2_64.h"\n#include "log10f64.h"\n#include "sin64.h"\n#include "cos64.h"\n#include "tan64.h"\n#include "asin64.h"\n#include "acos64.h"\n#include "atan64.h"\n#include "asinf64.h"\n#include "acosf64.h"\n#include "atanf64.h"\n#include "isnan64.h"\n#include "finite64.h"\n#include "fminf64.h"\n#include "strncat_s64.h"\n#include "wcscpy_s64.h"\n#include "strupr_s64.h"\n#include "wcscat_s64.h"\n#include "wcsncpy_s64.h"\n#include "strrchr64.h"\n#include "wcschr64.h"\n#include "wcstoxx64.h"\n#include "wcsicmp64.h"\n#include "calloc64.h"\n#include "free64.h"\n#include "bink64.h"\n#include "peek_message64.h"\n#include "stat64i32.h"\n#include "access64.h"\n#include "file_streams_ext64.h"\n#include "bink_guest64.h"\n#include "client_rect64.h"\n#include "message_queue64.h"\n#include "find_file64.h"\n#include "debug64.h"\n#include "keyboard_layout64.h"\n#include "locale64.h"\n#include "strtod64.h"\n#include "crt_time64.h"\n#include "win_time64.h"\n#include "hid_device64.h"\n#include "wide_stops64.h"\n#include "crtexit64.h"\n#include "vcruntime64.h"\n#include "ws2_32_64.h"\n#include "bsearch64.h"\n#include "stdio_wide64.h"\n#include "ole32_64.h"\n#include "winheap64.h"\n#include "setupapi_detail64.h"\n#include "pow64.h"\n#include "modf64.h"\n#include "rand64.h"\n#include "thread_misc64.h"\n#include "wait_multi64.h"\n#include "winmm_time64.h"\n#include "kernel_misc64.h"\n#include "file_mutate64.h"\n#include "object_names64.h"\n#include "registry64.h"\n#include "modulepath64.h"\n#include "setjmp64.h"\n#include "message_box64.h"\n#include "stdio_posprintf64.h"\n#include "stdio_scan64.h"\n#include "window_lookup64.h"\n#include "window_state64.h"\n#include "input_state64.h"\n#include "key_state64.h"\n#include "seh64.h"\n#include "seh_runtime64.h"\n#include "present_pacing64.h"\n#include "file_rename64.h"\n#include "file_async64.h"\n#include "windows_hooks64.h"\n#include "formatmessage64.h"\n#include "shell_execute64.h"\n#include "child_windows64.h"\n#include "errno_crt64.h"\n#include "galaxy_process64.h"\nstatic SeMessageQueue64 child_queue;')
    source = replace_once(source, '#include "ole32_64.h"', '#include "ole32_64.h"\n#include "istream_hglobal64.h"')
    source = replace_once(source, '#include "xinput_caps64.h"', '#include "xinput_caps64.h"\n#include "xinput_shm64.h"\n#include <fcntl.h>\n#include <sys/mman.h>\n#include <sys/stat.h>\n#include <unistd.h>')
    export_anchor = 'if(!se_win_export(&win,"WakeAllConditionVariable",UINT64_C(0x7001010020)))abort();'
    if 'if(!se_win_export(&win,"GetLogicalProcessorInformation",UINT64_C(0x7001010030)))abort();' not in source:
        source = replace_once(source, export_anchor, export_anchor+'\n        if(!se_win_export(&win,"GetLogicalProcessorInformation",UINT64_C(0x7001010030)))abort();')
    source = replace_once(source, 'if(!se_win_export(&win,"GetLogicalProcessorInformation",UINT64_C(0x7001010030)))abort();',
                          'if(!se_lpi_export_profile64(&win,getenv("SE64_LPI_PROFILE")))abort();')
    source = replace_once(source, 'return fixture_scan_float(c);', 'return child_scan(c);')
    source = replace_once(source, 'static _Thread_local SeWin win;', 'static SeWin win; /* process-wide native synchronization registry */')
    source = replace_once(source, 'static SeGuestThreads guest_threads;static int guest_threads_ready;',
                          'static SeGuestThreads guest_threads;static int guest_threads_ready;\nstatic SeVm child_stack32_vm;\nstatic int child_is_job_thread(void*context,uint32_t id,uint64_t start,uint64_t parameter){\n (void)context;(void)parameter;if(start!=UINT64_C(0x140ccbbc0)||!main_guest_turn.space)return 0;\n SeHeap*h=main_guest_turn.space;SeCpu probe={0};probe.regions=h->regions;probe.region_count=h->base_count;probe.region_count_shared=&h->count;probe.region_gate=&h->regions_gate;\n uint32_t count=(uint32_t)se_load(&probe,UINT64_C(0x14325950c),4);if(probe.error||!count||count>SE_THREAD_MAX)return 0;\n for(uint32_t i=0;i<count;++i){uint64_t address=UINT64_C(0x143259550)+(uint64_t)i*UINT64_C(0xa78)+UINT64_C(0x40);uint32_t observed=(uint32_t)se_load(&probe,address,4);if(probe.error)return 0;if(observed==id)return 1;}return 0;\n}\n' + SHIMS)
    source = replace_once(source, 'default:c->rip=target;return c->error=SE_TARGET;',
                          'default:if(child_dispatch_armed)fprintf(stderr,"unresolved_original_dispatch target=0x%llx pc=0x%llx main=%u\\n",(unsigned long long)target,(unsigned long long)c->rip,c->execution_context==&main_guest_turn);child_observe_dispatch_object(c,target);c->rip=target;return c->error=SE_TARGET;')
    source = replace_once(source, 'SePlatform p={NULL,fixture_time,fixture_thread,fixture_process,fixture_counter};',
                          'SePlatform p={c,fixture_time,child_fixture_thread,child_fixture_process,fixture_counter};')
    capture_context=r'''/* seh_runtime64.h: RtlCaptureContext thunk 0x7001000770 (the CRT-SEH
 * callsites). Pure SeCpu capture into the guest CONTEXT record
 * (CONTEXT_FULL|CONTEXT_FLOATING_POINT AMD64); unarmed keeps the
 * byte-identical explicit stop of the strict prefix, and the import
 * never modifies guest state (contract check_rtl_capture_context64.c:
 * Unicorn x64 capture-model oracle, full 0x4d0 record byte equality). */
static int child_capture_context(SeCpu*c){
 if(!child_dispatch_armed){c->rip=UINT64_C(0x7001000770);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,ctx=se_winarg(c,0);if(c->error)return c->error;
 int rc=se_seh_capture_context_import64(c);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_RtlCaptureContext callsite=0x%llx ctx=0x%llx status=%d context_full_amd64=1\n",(unsigned long long)pc,(unsigned long long)ctx,rc);
 return rc;
}
'''
    source = replace_once(source, 'static int dispatch(SeCpu *c,uint64_t target){', capture_context+'static int dispatch(SeCpu *c,uint64_t target){')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x7001000770):return child_capture_context(c);')
    if 'case UINT64_C(0x7001010030):return se_win_import(c,&win,15);' in source:
        source = replace_once(source, 'case UINT64_C(0x7001010030):return se_win_import(c,&win,15);', 'case UINT64_C(0x7001010030):return se_win_import(c,&win,SE_WIN_GET_LOGICAL_PROCESSOR_INFORMATION);')
    elif 'case UINT64_C(0x7001010030):return se_win_import(c,&win,SE_WIN_GET_LOGICAL_PROCESSOR_INFORMATION);' not in source:
        source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x7001010030):return se_win_import(c,&win,SE_WIN_GET_LOGICAL_PROCESSOR_INFORMATION);')
    if 'case UINT64_C(0x7001000370):return fixture_resume_thread(c);' in source:
        source = replace_once(source, 'case UINT64_C(0x7001000370):return fixture_resume_thread(c);', 'case UINT64_C(0x7001000370):return child_resume_thread(c);')
        source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x7001000360):return child_exit_thread(c);')
    else:
        source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x7001000370):return child_resume_thread(c);\ncase UINT64_C(0x7001000360):return child_exit_thread(c);')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x7001000680):if(child_dispatch_armed)return child_mutex_call(c,SE_MUTEX_CREATE64);c->rip=target;return c->error=SE_TARGET;\ncase UINT64_C(0x7001000560):if(child_dispatch_armed)return child_mutex_call(c,SE_MUTEX_RELEASE64);c->rip=target;return c->error=SE_TARGET;')
    source = replace_once(source, 'case UINT64_C(0x7001000850):', 'case UINT64_C(0x7001000850):if(child_dispatch_armed&&se_mutex_range64(se_winarg(c,0)))return child_mutex_call(c,SE_MUTEX_CLOSE64);')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x7001000240):return child_win_delete_cs(c);')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x7001000880):if(child_dispatch_armed)return se_execution_sleep_import(c,c->execution_context);c->rip=target;return c->error=SE_TARGET;')
    source = replace_once(source, 'case UINT64_C(0x7001000810):return se_waitable_import(c,&events,&semaphores,1);', 'case UINT64_C(0x7001000810):return child_wait_object(c);\ncase UINT64_C(0x7001000040):return child_wait_object_ex(c);')
    source = replace_once(source, 'case UINT64_C(0x7001000260):return se_win_import(c,&win,SE_WIN_ENTER_CS);', 'case UINT64_C(0x7001000260):return child_win_enter(c);')
    # The baseline emits LeaveCriticalSection with the numeric service index (win_initializers WIN_SERVICES == SE_WIN_LEAVE_CS).
    leave_anchor = 'case UINT64_C(0x7001000250):return se_win_import(c,&win,2);' if 'case UINT64_C(0x7001000250):return se_win_import(c,&win,2);' in source else 'case UINT64_C(0x7001000250):return se_win_import(c,&win,SE_WIN_LEAVE_CS);'
    source = replace_once(source, leave_anchor, 'case UINT64_C(0x7001000250):return child_win_leave(c);')
    source = replace_once(source, 'case UINT64_C(0x7001000820):return se_sem_import(c,&semaphores,SE_SEM_RELEASE);', 'case UINT64_C(0x7001000820):return child_sem_release(c);')
    source = replace_once(source, 'case UINT64_C(0x7001000120):return se_win_import(c,&win,0);', 'case UINT64_C(0x7001000120):return child_win_init_cs_spin(c);')
    source = replace_once(source, 'case UINT64_C(0x7001000270):return se_win_import(c,&win,SE_WIN_INIT_CS_VOID);', 'case UINT64_C(0x7001000270):return child_win_init_cs_void(c);')
    source = replace_once(source, 'case UINT64_C(0x7001010010):return se_win_import(c,&win,5);', 'case UINT64_C(0x7001010010):if(child_dispatch_armed){SeExecutionTurn*t=c->execution_context;if(!t||!t->held)return c->error=SE_TARGET;return se_execution_win_import(c,t,&win,SE_WIN_SLEEP_CV);}return se_win_import(c,&win,5);')
    source = replace_once(source, 'case UINT64_C(0x7001001840):return se_crt_import(c,&crt,5);', 'case UINT64_C(0x7001001840):return child_atexit(c);')
    source = replace_once(source, 'case UINT64_C(0x7001002320):return se_heap_malloc_import(c,&crt,&heap);', 'case UINT64_C(0x7001002320):return child_malloc(c);')
    source = replace_once(source, 'case UINT64_C(0x7001000300):return se_vm_alloc_import(c,&vm);', 'case UINT64_C(0x7001000300):return child_virtual_alloc(c);')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x7001000310):return child_virtual_free(c);')
    attributes = r'''static uint64_t child_attribute_calls;
static int child_file_attributes(SeCpu*c){
 if(!child_dispatch_armed||c->execution_context==&main_guest_turn)return fixture_platform_attributes(c);
 /* No call budget (the original asset loader probes thousands of loose-file paths); only the
  * diagnostic log is bounded. */
 if(++child_attribute_calls<=256){uint64_t pointer=se_winarg(c,0);char path[260]={0};if(c->error)return c->error;
  for(unsigned i=0;i<sizeof(path)-1;++i){path[i]=(char)se_load(c,pointer+i,1);if(c->error)return c->error;if(!path[i])break;}
  fprintf(stderr,"child_GetFileAttributesExA path=%s old_main_trace=%llu\n",path,(unsigned long long)platform_query_count);}
 return se_file_attributes_ex_a_import(c,&platform_attributes);
}
'''
    source = replace_once(source, 'static int fixture_platform_token(SeCpu*c){', attributes+'static int fixture_platform_token(SeCpu*c){')
    source = replace_once(source, 'case UINT64_C(0x70010005e0):return fixture_platform_attributes(c);', 'case UINT64_C(0x70010005e0):return child_file_attributes(c);')
    source = replace_once(source, 'case UINT64_C(0x70010021b0):return fixture_access_exists(c);', 'case UINT64_C(0x70010021b0):return child_dispatch_armed?child_access(c):fixture_access_exists(c);')
    file_time = r'''static int child_file_time(SeCpu*c){
 if(!child_dispatch_armed){c->rip=UINT64_C(0x70010004d0);return c->error=SE_TARGET;}
 uint64_t token=se_winarg(c,0),out[3]={se_winarg(c,1),se_winarg(c,2),se_winarg(c,3)};if(c->error)return c->error;
 int rc=se_get_file_time_import(c,&native_files);
 fprintf(stderr,"original_GetFileTime handle=0x%llx result=%llu LastError=%u status=%d",(unsigned long long)token,(unsigned long long)c->r[0],c->last_error,rc);
 if(!rc&&c->r[0])for(unsigned i=0;i<3;++i)if(out[i])fprintf(stderr," time%u=0x%llx",i,(unsigned long long)se_load(c,out[i],8));
 fputc('\n',stderr);return c->error?c->error:rc;
}
static int child_file_seek(SeCpu*c){
 if(!child_dispatch_armed){c->rip=UINT64_C(0x7001000500);return c->error=SE_TARGET;}
 uint64_t token=se_winarg(c,0),distance=se_winarg(c,1),output=se_winarg(c,2);uint32_t method=(uint32_t)se_winarg(c,3);if(c->error)return c->error;
 int rc=se_set_file_pointer_ex_import(c,&native_files);
 static SeDrvLog64 drvlog_file_seek;if(se64_hot_log_take64(&drvlog_file_seek,rc)){
 fprintf(stderr,"original_file_seek handle=0x%llx distance=0x%llx method=%u result=%llu LastError=%u status=%d",(unsigned long long)token,(unsigned long long)distance,method,(unsigned long long)c->r[0],c->last_error,rc);
 if(!rc&&c->r[0]){
  if(pthread_mutex_lock(&native_files.gate))_exit(13);int index=se_file64_index(&native_files,token);off_t position=index<0?-1:lseek(native_files.files[index].fd,0,SEEK_CUR);pthread_mutex_unlock(&native_files.gate);
  if(position<0)_exit(13);fprintf(stderr," position=0x%llx",(unsigned long long)position);
  if(output)fprintf(stderr," returned=0x%llx",(unsigned long long)se_load(c,output,8));
 }
 fputc('\n',stderr);se64_log_tick64();}
 return c->error?c->error:rc;
}
'''
    source = replace_once(source, 'static int fixture_file_call(SeCpu*c,unsigned operation){', file_time+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x70010004d0):return child_file_time(c);')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x7001000500):return child_file_seek(c);')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x70010016b0):if(child_dispatch_armed)return se_memchr_import(c);c->rip=target;return c->error=SE_TARGET;')
    stock = r'''static const SeStockObjects64 child_stock_objects={{UINT64_C(0x7b00000040),0,0}};
static int child_stock_object(SeCpu*c){
 if(!child_dispatch_armed){c->rip=UINT64_C(0x7001002530);return c->error=SE_TARGET;}
 uint64_t index=se_winarg(c,0);if(c->error)return c->error;int rc=se_get_stock_object_import(c,&child_stock_objects);
 fprintf(stderr,"original_GetStockObject index=%d result=0x%llx status=%d\n",(int32_t)index,(unsigned long long)c->r[0],rc);return rc;
}
'''
    source = replace_once(source, 'static int fixture_file_call(SeCpu*c,unsigned operation){', stock+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x7001002530):return child_stock_object(c);')
    registration = r'''static SeWindowClasses64 child_window_classes;
static int child_register_class(SeCpu*c){
 if(!child_dispatch_armed){c->rip=UINT64_C(0x7001000a10);return c->error=SE_TARGET;}
 uint64_t address=se_winarg(c,0);if(c->error)return c->error;
 fprintf(stderr,"original_RegisterClassA address=0x%llx",(unsigned long long)address);
 for(unsigned i=0;i<9;++i){uint64_t offset=i?8*i:0;fprintf(stderr," field%u=0x%llx",i,(unsigned long long)se_load(c,address+offset,i?8:4));if(c->error)return c->error;}
 int rc=se_register_class_a_import(c,&child_window_classes,&child_stock_objects);
 fprintf(stderr," result=0x%llx classes=%zu LastError=%u status=%d\n",(unsigned long long)c->r[0],child_window_classes.count,c->last_error,rc);return rc;
}
'''
    source = replace_once(source, 'static int fixture_file_call(SeCpu*c,unsigned operation){', registration+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x7001000a10):return child_register_class(c);')
    rectangles = r'''static int child_set_rect(SeCpu*c){
 if(!child_dispatch_armed){c->rip=UINT64_C(0x7001000b20);return c->error=SE_TARGET;}
 uint64_t output=se_winarg(c,0);if(c->error)return c->error;int rc=se_set_rect_import(c);
 fprintf(stderr,"original_SetRect output=0x%llx result=%llu status=%d",(unsigned long long)output,(unsigned long long)c->r[0],rc);
 if(!rc)for(unsigned i=0;i<4;++i)fprintf(stderr," coordinate%u=%d",i,(int32_t)se_load(c,output+4*i,4));fputc('\n',stderr);return c->error?c->error:rc;
}
'''
    source = replace_once(source, 'static int fixture_file_call(SeCpu*c,unsigned operation){', rectangles+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x7001000b20):return child_set_rect(c);')
    geometry = r'''static int child_adjust_window_rect(SeCpu*c){
 if(!child_dispatch_armed||(!getenv("SE64_NATIVE_WINDOW")&&!child_headless_profile())||c->execution_context!=&main_guest_turn){c->rip=UINT64_C(0x7001000b30);return c->error=SE_TARGET;}
 uint64_t output=se_winarg(c,0);if(c->error)return c->error;int32_t coordinates[4];for(unsigned i=0;i<4;++i)coordinates[i]=(int32_t)se_load(c,output+4*i,4);if(c->error)return c->error;
 int64_t width=(int64_t)coordinates[2]-coordinates[0],height=(int64_t)coordinates[3]-coordinates[1];
 SeWindowFrame64 frame;if(width<1||height<1||width>8192||height>8192)return c->error=SE_TARGET;if(child_headless_profile()){if(width!=1920||height!=1080)return c->error=SE_TARGET;frame=(SeWindowFrame64){(void*)UINT64_C(1),0,0,0,0};}else if(!se_native_sdl_frame((int)width,(int)height,&frame))return c->error=SE_TARGET;
 int rc=se_adjust_window_rect_import(c,&frame);fprintf(stderr,"original_AdjustWindowRect output=0x%llx result=%llu status=%d native_borderless_insets=%d,%d,%d,%d\n",(unsigned long long)output,(unsigned long long)c->r[0],rc,frame.left,frame.top,frame.right,frame.bottom);return rc;
}
'''
    source = replace_once(source, 'static int fixture_file_call(SeCpu*c,unsigned operation){', geometry+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x7001000b30):return child_adjust_window_rect(c);')
    headless_helpers = r'''static int child_headless_profile(void){const char*v=getenv("SE64_HEADLESS_WINDOW");return v&&v[0]=='1'&&!v[1];}
static int child_headless_is_visible;
static int child_headless_client_size(void*w,int*width,int*height){if(w!=(void*)UINT64_C(1)||!width||!height)return 0;*width=1920;*height=1080;return 1;}
static int child_headless_visibility(void*w,int visible){if(w!=(void*)UINT64_C(1)||(visible!=0&&visible!=1))return 0;child_headless_is_visible=visible;return 1;}
static int child_headless_get_visibility(void*w,int*out){if(w!=(void*)UINT64_C(1)||!out)return 0;*out=child_headless_is_visible;return 1;}
static int child_headless_focus(void*w,int*out){return child_headless_get_visibility(w,out);}
static int child_headless_no_input(int*out){if(!out)return 0;*out=0;return 1;}
static int child_headless_cursor(int*x,int*y){if(!x||!y)return 0;*x=0;*y=0;return 1;}
static int child_headless_cursor_shown=1;
static int child_win_foreground(void*w){return child_headless_profile()?w==(void*)UINT64_C(1):se_native_sdl_foreground(w);}
static int child_win_focus(void*w,int*out){return child_headless_profile()?child_headless_focus(w,out):se_native_sdl_focus_state(w,out);}
static int child_win_cursor_state(void*w,int*out){if(!child_headless_profile())return se_native_sdl_cursor_state(w,out);if(w!=(void*)UINT64_C(1)||!out)return 0;*out=child_headless_cursor_shown;return 1;}
static int child_win_cursor_visible(void*w,int visible){if(!child_headless_profile())return se_native_sdl_cursor_visible(w,visible);if(w!=(void*)UINT64_C(1))return 0;child_headless_cursor_shown=!!visible;return 1;}'''
    window_request = r'''static SeNativeWindow64 child_native_window;
static char child_window_title[256];static unsigned child_window_phase;static uint32_t child_window_style;static const SeWindowClass64*child_window_class;
static uint8_t child_window_message_bytes[96];static int child_window_message_ready;
static int child_create_window_request(SeCpu*c){
 if(!child_dispatch_armed||(!getenv("SE64_NATIVE_WINDOW")&&!child_headless_profile())||c->execution_context!=&main_guest_turn){c->rip=UINT64_C(0x70010009f0);return c->error=SE_TARGET;}
 fprintf(stderr,"original_CreateWindowExA_request");for(unsigned i=0;i<12;++i)fprintf(stderr," arg%u=0x%llx",i,(unsigned long long)se_winarg(c,i));fputc('\n',stderr);if(c->error)return c->error;
 if(child_window_phase)return c->error=SE_TARGET;SeWindowRequest64 request;if(se_window_request64(c,&child_window_classes,&request))return c->error;
 SeExecutionTurn*turn=c->execution_context;if(!turn||!turn->held||!turn->space)return c->error=SE_TARGET;
 const uint64_t scratch=UINT64_C(0x7d00000000),handle=UINT64_C(0x7c00000010);
 if(!child_window_message_ready){if(se_heap_map(c,turn->space,scratch,sizeof(child_window_message_bytes),child_window_message_bytes,0))return c->error;child_window_message_ready=1;}
 if(se_create_struct64(c,&request,scratch))return c->error;
 void*native=NULL;if(child_headless_profile()){if(request.width!=1920||request.height!=1080)return c->error=SE_TARGET;native=(void*)UINT64_C(1);child_headless_is_visible=!!(request.style&UINT32_C(0x10000000));}else if(!se_native_sdl_bind_window(request.title,request.x,request.y,request.width,request.height,!!(request.style&UINT32_C(0x10000000)),&native))return c->error=SE_TARGET;
 memcpy(child_window_title,request.title,sizeof(child_window_title));child_native_window=(SeNativeWindow64){handle,request.class_record->name,child_window_title,native};window_state=(SeWindows64){&child_native_window,1};child_window_phase=1;child_window_style=request.style;child_window_class=request.class_record;
 const uint32_t messages[]={0x81,0x83,1};
 for(unsigned i=0;i<3;++i){uint64_t result=0;fprintf(stderr,"original_window_callback begin procedure=0x%llx hwnd=0x%llx message=0x%x payload=0x%llx\n",(unsigned long long)request.class_record->procedure,(unsigned long long)handle,messages[i],(unsigned long long)(scratch+(i==1?80:0)));
  int rc=se_window_message64(c,request.class_record->procedure,handle,messages[i],0,scratch+(i==1?80:0),&result);if(rc)return rc;
  fprintf(stderr,"original_window_callback done message=0x%x result=0x%llx\n",messages[i],(unsigned long long)result);
  if((i==0&&!result)||(i==1&&result)||(i==2&&result==UINT64_MAX))return c->error=SE_TARGET; /* creation-failure cleanup not yet implemented */
 }
 child_window_phase=2;fprintf(stderr,"original_CreateWindowExA result=0x%llx class_atom=0x%x width=%d height=%d visible=%u native_bound=1 callbacks=3\n",(unsigned long long)handle,request.class_record->atom,request.width,request.height,!!(request.style&UINT32_C(0x10000000)));
 return se_crt_return(c,handle);
}
'''
    source = replace_once(source, 'static const SeWindows64 window_state={NULL,0};', 'static SeWindows64 window_state={NULL,0};'+headless_helpers)
    source = replace_once(source, 'static int fixture_file_call(SeCpu*c,unsigned operation){', window_request+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x70010009f0):return child_create_window_request(c);')
    async_key=r'''static int child_get_async_key_state(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001000970);return c->error=SE_TARGET;}
 uint32_t vk=(uint32_t)se_winarg(c,0);if(c->error)return c->error;
 /* Profile: high bit = currently down (SDL keyboard state); the unreliable "pressed since last call" bit stays 0. Invalid VK -> 0. */
 int down=vk>=1&&vk<=254?se_native_sdl_vk_down(vk):0;if(down<0){fprintf(stderr,"original_GetAsyncKeyState unmapped_vk=0x%x\n",vk);c->rip=UINT64_C(0x7001000970);return c->error=SE_TARGET;}
 static unsigned logs;if(logs++<16)fprintf(stderr,"original_GetAsyncKeyState vk=0x%x down=%d\n",vk,down);
 return se_crt_return(c,down?UINT64_C(0x8000):0);
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',async_key+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x7001000970):return child_get_async_key_state(c);')
    defaults = r'''static int child_window_visibility(void*window,int visible){
 if(child_headless_profile()){if(!child_headless_visibility(window,visible))return 0;if(visible)child_window_style|=UINT32_C(0x10000000);else child_window_style&=~UINT32_C(0x10000000);return 1;}if(!se_native_sdl_set_visible(window,visible))return 0;if(visible)child_window_style|=UINT32_C(0x10000000);else child_window_style&=~UINT32_C(0x10000000);return 1;
}
static int child_default_window(SeCpu*c){
 if(!child_dispatch_armed){c->rip=UINT64_C(0x70010008b0);return c->error=SE_TARGET;}
 SeDefaultWindow64 state={child_native_window.handle,child_native_window.native_window,UINT64_C(0x7d00000000),UINT64_C(0x7d00000050),1,child_window_visibility,child_headless_profile()?child_headless_focus:se_native_sdl_focus_state};
 uint32_t message=(uint32_t)se_winarg(c,1);if(c->error)return c->error;
 if(message==0x0f){uint64_t hwnd=se_winarg(c,0),wparam=se_winarg(c,2),lparam=se_winarg(c,3);if(c->error)return c->error;
  if(hwnd!=child_native_window.handle||!child_native_window.handle||wparam||lparam)return c->error=SE_TARGET;
  int was=child_queue.paint_pending;child_queue.paint_pending=0;int rc=se_crt_return(c,0); /* BeginPaint/EndPaint validation, no WM_ERASEBKGND */
  fprintf(stderr,"original_DefWindowProcA message=0xf validated=%d result=0 status=%d paint_profile=1\n",was,rc);return rc;}
 int rc=se_def_window_proc_a_import(c,&state);
 fprintf(stderr,"original_DefWindowProcA message=0x%x result=0x%llx status=%d native_phase=%u\n",message,(unsigned long long)c->r[0],rc,child_window_phase);return rc;
}
'''
    source = replace_once(source, 'static int fixture_file_call(SeCpu*c,unsigned operation){', defaults+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x70010008b0):return child_default_window(c);')
    show = r'''static int child_show_window(SeCpu*c){
 if(!child_dispatch_armed||child_window_phase!=2){c->rip=UINT64_C(0x70010009d0);return c->error=SE_TARGET;}
 uint64_t handle=se_winarg(c,0);int32_t command=(int32_t)se_winarg(c,1);if(c->error)return c->error;
 if(handle!=child_native_window.handle||(command!=0&&command!=5))return c->error=SE_TARGET;
 int previous;if(child_headless_profile()?!child_headless_get_visibility(child_native_window.native_window,&previous):!se_native_sdl_visibility(child_native_window.native_window,&previous))return c->error=SE_TARGET;int visible=command==5;
 if(previous!=visible){uint64_t result=0;fprintf(stderr,"original_window_callback begin procedure=0x%llx hwnd=0x%llx message=0x18 visible=%d\n",(unsigned long long)child_window_class->procedure,(unsigned long long)handle,visible);
  int rc=se_window_message64(c,child_window_class->procedure,handle,0x18,(unsigned)visible,0,&result);if(rc)return rc;
  fprintf(stderr,"original_window_callback done message=0x18 result=0x%llx\n",(unsigned long long)result);
  if(!child_window_visibility(child_native_window.native_window,visible))return c->error=SE_TARGET;
 }
 if(previous!=visible){child_queue.hwnd=handle;child_queue.paint_pending=visible;}
 fprintf(stderr,"original_ShowWindow hwnd=0x%llx command=%d previous_visible=%d visible=%d native_bound=1\n",(unsigned long long)handle,command,previous,visible);return se_crt_return(c,(uint32_t)previous);
}
'''
    source = replace_once(source, 'static int fixture_file_call(SeCpu*c,unsigned operation){', show+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x70010009d0):return child_show_window(c);')
    foreground = r'''static int child_foreground_window(SeCpu*c){
 if(!child_dispatch_armed||child_window_phase!=2){c->rip=UINT64_C(0x7001000900);return c->error=SE_TARGET;}
 uint64_t handle=se_winarg(c,0);if(c->error)return c->error;if(handle!=child_native_window.handle)return c->error=SE_TARGET;
 if(!child_win_foreground(child_native_window.native_window)){fprintf(stderr,"original_SetForegroundWindow hwnd=0x%llx result=0 native_focus=0\n",(unsigned long long)handle);return se_crt_return(c,0);}
 const uint32_t messages[]={0x1c,0x86,6,7};
 for(unsigned i=0;i<4;++i){uint64_t result=0;fprintf(stderr,"original_window_callback begin procedure=0x%llx hwnd=0x%llx message=0x%x native_focus=1\n",(unsigned long long)child_window_class->procedure,(unsigned long long)handle,messages[i]);
  int rc=se_window_message64(c,child_window_class->procedure,handle,messages[i],messages[i]==7?0:1,0,&result);if(rc)return rc;
  fprintf(stderr,"original_window_callback done message=0x%x result=0x%llx\n",messages[i],(unsigned long long)result);
 }
 fprintf(stderr,"original_SetForegroundWindow hwnd=0x%llx result=1 native_focus=1 callbacks=4\n",(unsigned long long)handle);return se_crt_return(c,1);
}
'''
    source = replace_once(source, 'static int fixture_file_call(SeCpu*c,unsigned operation){', foreground+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x7001000900):return child_foreground_window(c);')
    cursor = r'''static SeCursor64 child_cursor;static int child_cursor_ready;
static int child_show_cursor(SeCpu*c){
 if(!child_dispatch_armed||c->execution_context!=&main_guest_turn||child_window_phase!=2){c->rip=UINT64_C(0x7001000b10);return c->error=SE_TARGET;}
 if(!child_cursor_ready){int visible;if(!child_win_cursor_state(child_native_window.native_window,&visible))return c->error=SE_TARGET;child_cursor=(SeCursor64){visible?0:-1,child_native_window.native_window,child_win_cursor_visible};child_cursor_ready=1;}
 uint32_t show=(uint32_t)se_winarg(c,0);if(c->error)return c->error;int rc=se_show_cursor_import(c,&child_cursor);
 fprintf(stderr,"original_ShowCursor show=%u count=%d visible=%d status=%d\n",!!show,child_cursor.count,child_cursor.count>=0,rc);return rc;
}
'''
    source = replace_once(source, 'static int fixture_file_call(SeCpu*c,unsigned operation){', cursor+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x7001000b10):return child_show_cursor(c);')
    focus = r'''static int child_set_focus(SeCpu*c){
 if(!child_dispatch_armed||child_window_phase!=2){c->rip=UINT64_C(0x70010009b0);return c->error=SE_TARGET;}
 int rc=se_set_focus_current_import(c,&child_native_window,child_win_focus);fprintf(stderr,"original_SetFocus result=0x%llx status=%d native_current_window=1\n",(unsigned long long)c->r[0],rc);return rc;
}
'''
    source = replace_once(source, 'static int fixture_file_call(SeCpu*c,unsigned operation){', focus+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x70010009b0):return child_set_focus(c);')
    active = r'''static int child_get_active_window(SeCpu*c){
 if(!child_dispatch_armed||c->execution_context!=&main_guest_turn||child_window_phase!=2){c->rip=UINT64_C(0x70010008d0);return c->error=SE_TARGET;}
 int rc=se_get_active_current_import(c,&child_native_window,child_win_focus);static SeDrvLog64 drvlog_active_window;if(se64_hot_log_take64(&drvlog_active_window,rc)){fprintf(stderr,"original_GetActiveWindow result=0x%llx status=%d native_focused_main_window=1\n",(unsigned long long)c->r[0],rc);se64_log_tick64();}return rc;
}
'''
    source = replace_once(source, 'static int fixture_file_call(SeCpu*c,unsigned operation){', active+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source = replace_once(source, 'switch(target){', 'switch(target){\ncase UINT64_C(0x70010008d0):return child_get_active_window(c);')
    hidsets=r'''static SeHidSets64 child_hid_sets;
static int child_hid_destroy(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001001660);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,handle=se_winarg(c,0);int rc=se_hid_destroy_device_info_list_import(c,&child_hid_sets);static SeDrvLog64 drvlog_hid_destroy;if(se64_hot_log_take64(&drvlog_hid_destroy,rc)){fprintf(stderr,"original_SetupDiDestroyDeviceInfoList callsite=0x%llx handle=0x%llx result=%llu status=%d LastError=%u\n",(unsigned long long)pc,(unsigned long long)handle,(unsigned long long)c->r[0],rc,c->last_error);se64_log_tick64();}return rc;
}
static int child_hid_enum_interfaces(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001001630);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,output=se_winarg(c,4);int rc=se_hid_enum_interfaces_import(c,&child_hid_sets);static SeDrvLog64 drvlog_hid_enum;if(se64_hot_log_take64(&drvlog_hid_enum,rc)){fprintf(stderr,"original_SetupDiEnumDeviceInterfaces callsite=0x%llx output=0x%llx result=%llu status=%d LastError=%u HID_projection_only=1\n",(unsigned long long)pc,(unsigned long long)output,(unsigned long long)c->r[0],rc,c->last_error);se64_log_tick64();}return rc;
}
static int child_hid_get_class_devs(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001001640);return c->error=SE_TARGET;}
 SeHidNativeSnapshot64 native={.raw_path="/sys/class/hidraw",.bus_path="/sys/bus/hid/devices"};uint64_t pc=c->rip;int rc=se_hid_get_class_devs_import(c,&child_hid_sets,se_hid_native_inventory64,&native);
 static SeDrvLog64 drvlog_hid_get_class_devs;if(se64_hot_log_take64(&drvlog_hid_get_class_devs,rc)){fprintf(stderr,"original_SetupDiGetClassDevsW callsite=0x%llx result=0x%llx status=%d native_raw=%d native_bus=%d errno=%d HID_projection_only_not_global_empty=1\n",(unsigned long long)pc,(unsigned long long)c->r[0],rc,native.raw_count,native.bus_count,native.native_errno);se64_log_tick64();}return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',hidsets+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001001660):return child_hid_destroy(c);\ncase UINT64_C(0x7001001630):return child_hid_enum_interfaces(c);\ncase UINT64_C(0x7001001640):return child_hid_get_class_devs(c);')
    semaphorew=r'''static int child_named_semaphore(SeCpu*c,uint64_t thunk,int wide); /* se64-glm-k32sema: named path defined with the routes wrap */
static int child_create_semaphore_w(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x70010002a0);return c->error=SE_TARGET;}
 if(se_winarg(c,3))return child_named_semaphore(c,UINT64_C(0x70010002a0),1); /* named: shared object-name registry */
 uint64_t pc=c->rip;uint64_t initial=se_winarg(c,1),maximum=se_winarg(c,2);int rc=se_sem_import(c,&semaphores,SE_SEM_CREATE);uint64_t created=c->r[0];se64_sync_record_at(c,pc,SE64_SYNC_CREATE_SEM,&created,1,maximum,created,(uint32_t)initial,(uint32_t)maximum);fprintf(stderr,"original_CreateSemaphoreW callsite=0x%llx result=0x%llx status=%d unnamed_shared_process_registry=1\n",(unsigned long long)pc,(unsigned long long)c->r[0],rc);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',semaphorew+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x70010002a0):return child_create_semaphore_w(c);')
    audio=r'''static SeAudioModule64 child_audio_module;
static SeXAudio27*child_audio_proxy;
static unsigned char child_audio_proxy_bytes[65536];static int child_audio_proxy_mapped;
static int child_load_audio_module(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x70010002b0);return c->error=SE_TARGET;}
 uint64_t pc=c->rip;int absent=se_absent_module_name_is64(c,c->r[1],"imm32.dll");if(absent<0)return c->error;
 if(absent){int rc=se_absent_module_load_library_a64(c);fprintf(stderr,"original_LoadLibraryA_absent callsite=0x%llx name=imm32.dll result=0x%llx LastError=%u status=%d declared_module_absent_profile=1\n",(unsigned long long)pc,(unsigned long long)c->r[0],c->last_error,rc);return rc;}
 int rc=se_audio_module_load_library_a64(c,&child_audio_module);
 fprintf(stderr,"original_LoadLibraryA_audio callsite=0x%llx result=0x%llx status=%d references=%u native_resident_provider=1 no_engine_or_device_claim=1\n",(unsigned long long)pc,(unsigned long long)c->r[0],rc,child_audio_module.references);return rc;
}
static int child_create_audio(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held||!child_audio_module.backend||!child_audio_module.references){c->rip=UINT64_C(0x7001000c30);return c->error=SE_TARGET;}
 if(!turn->space)return c->error=SE_TARGET;
 if(!child_audio_proxy_mapped){if(se_heap_map(c,turn->space,UINT64_C(0x7d60000000),sizeof(child_audio_proxy_bytes),child_audio_proxy_bytes,0))return c->error;child_audio_proxy_mapped=1;}
 if(!child_audio_proxy){child_audio_proxy=se_xaudio27_new(UINT64_C(0x7d60000000),child_audio_module.backend);if(!child_audio_proxy)return c->error=SE_MEMORY;}
 uint64_t pc=c->rip,logical=child_fixture_thread(c);int rc=se_xaudio27_cocreate(c,child_audio_proxy,&com_thread,logical);
 fprintf(stderr,"original_CoCreateInstance_audio callsite=0x%llx guest_tid=%llu result=0x%llx status=%d typed_2_7_proxy_only=1\n",(unsigned long long)pc,(unsigned long long)logical,(unsigned long long)c->r[0],rc);return rc;
}
static int child_audio_call(SeCpu*c,uint64_t target){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held||!child_audio_proxy)return c->error=SE_TARGET;
 uint64_t pc=c->rip,self=se_winarg(c,0),a1=se_winarg(c,1),a2=se_winarg(c,2);int rc=se_xaudio27_route64(c,child_audio_proxy,target);
 static SeAudioTrace64 audio_trace;
 unsigned trace_slot=target>=SE_XAUDIO27_VOICE_THUNK?(unsigned)((target-SE_XAUDIO27_VOICE_THUNK)/16)+32u:(unsigned)((target-SE_XAUDIO27_THUNK)/16);
 if(se64_audio_trace_take64(&audio_trace,trace_slot,rc?rc:c->error,c->r[0]))fprintf(stderr,"original_XAudio27_call target=0x%llx callsite=0x%llx this=0x%llx arg1=0x%llx arg2=0x%llx result=0x%llx status=%d\n",(unsigned long long)target,(unsigned long long)pc,(unsigned long long)self,(unsigned long long)a1,(unsigned long long)a2,(unsigned long long)c->r[0],rc);if(!rc&&target==SE_XAUDIO27_THUNK+3*16)fprintf(stderr,"original_XAudio27_native_count value=%llu\n",(unsigned long long)se_load(c,a1,4));if(rc==SE_TARGET)c->rip=target;return c->error?c->error:rc;
}
static int child_free_library(SeCpu*c){
 if(!child_dispatch_armed||se_winarg(c,0)!=SE_AUDIO_MODULE_HANDLE64)return fixture_platform_module(c,1);
 SeExecutionTurn*turn=c->execution_context;if(!turn||!turn->held)return c->error=SE_TARGET;
 uint64_t resume;if(se_audio_module_return_check64(c,&resume))return c->error;
 if(child_audio_module.references==1&&child_audio_proxy){if(se_xaudio27_delete(child_audio_proxy)!=SE_AUDIO_OK)return c->error=SE_TARGET;child_audio_proxy=NULL;}
 return se_audio_module_free_library64(c,&child_audio_module);
}
'''
    source=replace_once(source,'static int dispatch(SeCpu *c,uint64_t target){',audio+'static int dispatch(SeCpu *c,uint64_t target){')
    source=replace_once(source,'switch(target){','if(se_xaudio27_is_thunk64(target))return child_audio_call(c,target);\nswitch(target){\ncase UINT64_C(0x70010002b0):return child_load_audio_module(c);\ncase UINT64_C(0x7001000c30):return child_create_audio(c);')
    source=replace_once(source,'case UINT64_C(0x7001000170):return fixture_platform_module(c,1);','case UINT64_C(0x7001000170):return child_free_library(c);')
    com=r'''static int child_com_import(SeCpu*c,unsigned operation){
 if(!com_thread.process&&se_com_attach(&com_process,&com_thread,child_fixture_thread(c)))return c->error=SE_TARGET;
 uint64_t pc=c->rip;int rc=se_com_import(c,&com_thread,operation);
 if(child_dispatch_armed)fprintf(stderr,"original_COM_apartment callsite=0x%llx operation=%u guest_tid=%llu apartment=0x%llx references=%u mode=%u result=0x%llx status=%d\n",(unsigned long long)pc,operation,(unsigned long long)com_thread.thread,(unsigned long long)com_thread.apartment,com_thread.references,com_thread.mode,(unsigned long long)c->r[0],rc);
 return rc;
}
'''
    source=replace_once(source,'static int dispatch(SeCpu *c,uint64_t target){',com+'static int dispatch(SeCpu *c,uint64_t target){')
    for operation in ('SE_COM_INITIALIZE','SE_COM_INITIALIZE_EX','SE_COM_UNINITIALIZE'):
        old='if(!com_thread.process&&se_com_attach(&com_process,&com_thread,fixture_thread(NULL)))return c->error=SE_TARGET;return se_com_import(c,&com_thread,'+operation+');'
        source=replace_once(source,old,'return child_com_import(c,'+operation+');')
    tangent=r'''static int child_tanf(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001001e50);return c->error=SE_TARGET;}
 uint64_t pc=c->rip;uint32_t input=(uint32_t)se_lane(c->xmm[0],0,4),mxcsr=c->mxcsr;
 int rc=se_tanf_import64(c);
 static SeDrvLog64 drvlog_original_tanf;
 if(se64_log_take64(&drvlog_original_tanf,rc))fprintf(stderr,"original_tanf callsite=0x%llx input=0x%08x output=0x%08x MXCSR_before=0x%x after=0x%x status=%d native_libm_not_UCRT_oracle=1\n",(unsigned long long)pc,input,(uint32_t)se_lane(c->xmm[0],0,4),mxcsr,c->mxcsr,rc);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',tangent+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001001e50):return child_tanf(c);')
    cosine=r'''static int child_cosf(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001001f70);return c->error=SE_TARGET;}
 uint64_t pc=c->rip;uint32_t input=(uint32_t)se_lane(c->xmm[0],0,4),mxcsr=c->mxcsr;
 int rc=se_cosf_import64(c);
 static SeDrvLog64 drvlog_original_cosf;if(se64_hot_log_take64(&drvlog_original_cosf,rc)){fprintf(stderr,"original_cosf callsite=0x%llx input=0x%08x output=0x%08x MXCSR_before=0x%x after=0x%x status=%d native_libm_not_UCRT_oracle=1\n",(unsigned long long)pc,input,(uint32_t)se_lane(c->xmm[0],0,4),mxcsr,c->mxcsr,rc);se64_log_tick64();}return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',cosine+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001001f70):return child_cosf(c);')
    power=r'''static int child_errno_crt(SeCpu*c,SeCrt*out);
static int child_powf(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 /* crt is _Thread_local: workers read the process-wide _matherr slot from the shared process CRT and use their own errno cell. */
 const SeCrt*process=crt.base?&crt:child_process_crt;
 if(!child_dispatch_armed||!turn||!turn->held||!process||!process->base){fprintf(stderr,"original_powf_guard armed=%d turn=%d held=%d crt=%d main=%d\n",child_dispatch_armed,turn!=0,turn?turn->held:-1,process&&process->base,turn==&main_guest_turn);c->rip=UINT64_C(0x7001001fc0);return c->error=SE_TARGET;}
 SeCrt local;if(child_errno_crt(c,&local))return c->error;if(!local.base)local.base=process->base;
 SeCpu peek=*c;peek.error=0;uint64_t matherr=se_load(&peek,process->base+CRT_MATHERR,8);uint32_t before_errno=(uint32_t)se_load(&peek,local.base+CRT_ERRNO,4);if(peek.error)return c->error=peek.error;
 uint64_t pc=c->rip;uint32_t base=(uint32_t)se_lane(c->xmm[0],0,4),exponent=(uint32_t)se_lane(c->xmm[1],0,4),mxcsr=c->mxcsr;
 int rc=se_powf_import64(c,local.base+CRT_ERRNO,matherr);static unsigned logs;
 peek=*c;peek.error=0;uint32_t after_errno=(uint32_t)se_load(&peek,local.base+CRT_ERRNO,4);
 if(logs++<16||rc||after_errno!=before_errno)fprintf(stderr,"original_powf callsite=0x%llx base=0x%08x exponent=0x%08x output=0x%08x MXCSR_before=0x%x after=0x%x guest_errno_before=%u after=%u custom_matherr=0x%llx status=%d native_libm_not_UCRT_oracle=1\n",(unsigned long long)pc,base,exponent,(uint32_t)se_lane(c->xmm[0],0,4),mxcsr,c->mxcsr,before_errno,after_errno,(unsigned long long)matherr,rc);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',power+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001001fc0):return child_powf(c);')
    floor_float=r'''static int child_floorf(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001001f10);return c->error=SE_TARGET;}
 uint64_t pc=c->rip;uint32_t input=(uint32_t)se_lane(c->xmm[0],0,4),mxcsr=c->mxcsr;
 int rc=se_floorf_import64(c);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_floorf tailthunk=0x%llx input=0x%08x output=0x%08x MXCSR_before=0x%x after=0x%x status=%d native_libm_not_UCRT_oracle=1\n",(unsigned long long)pc,input,(uint32_t)se_lane(c->xmm[0],0,4),mxcsr,c->mxcsr,rc);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',floor_float+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001001f10):return child_floorf(c);')
    logarithm=r'''static int child_logf(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001001e70);return c->error=SE_TARGET;}
 uint64_t pc=c->rip;uint32_t input=(uint32_t)se_lane(c->xmm[0],0,4),mxcsr=c->mxcsr;
 int rc=se_logf_import64(c);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_logf callsite=0x%llx input=0x%08x output=0x%08x MXCSR_before=0x%x after=0x%x status=%d native_libm_not_UCRT_oracle=1\n",(unsigned long long)pc,input,(uint32_t)se_lane(c->xmm[0],0,4),mxcsr,c->mxcsr,rc);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',logarithm+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001001e70):return child_logf(c);')
    wide_lower=r'''static int child_errno_crt(SeCpu*c,SeCrt*out);
static int child_towlower(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001001af0);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,raw=c->r[1];int rc=se_towlower_import64(c);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_towlower callsite=0x%llx raw=0x%llx low16=0x%04x output=0x%llx status=%d ASCII_C_locale_and_Windows_WEOF_profile=1\n",(unsigned long long)pc,(unsigned long long)raw,(unsigned)(uint16_t)raw,(unsigned long long)c->r[0],rc);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',wide_lower+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001001af0):return child_towlower(c);')
    narrow_upper=r'''static int child_toupper(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001001a70);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,raw=c->r[1];int rc=se_toupper_import64(c);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_toupper callsite=0x%llx raw=0x%llx int=%d output=0x%llx main=%d status=%d C_locale_profile=1\n",(unsigned long long)pc,(unsigned long long)raw,(int)(int32_t)(uint32_t)raw,(unsigned long long)c->r[0],turn==&main_guest_turn,rc);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',narrow_upper+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001001a70):return child_toupper(c);')
    narrow_ncmp=r'''static int child_strncmp(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001001b20);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,a=c->r[1],b=c->r[2],n=c->r[8];int rc=se_strncmp_import64(c);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_strncmp callsite=0x%llx a=0x%llx b=0x%llx count=0x%llx output=%d main=%d status=%d sign_only_contract=1\n",(unsigned long long)pc,(unsigned long long)a,(unsigned long long)b,(unsigned long long)n,(int)(uint32_t)c->r[0],turn==&main_guest_turn,rc);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',narrow_ncmp+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001001b20):return child_strncmp(c);')
    ctype_family=r'''static int child_ctype(SeCpu*c,uint64_t thunk,unsigned kind,const char*name){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=thunk;return c->error=SE_TARGET;}
 uint64_t pc=c->rip,raw=c->r[1];int rc=se_ctype_import64(c,kind);static unsigned logs[8];
 if(logs[kind]++<8||rc)fprintf(stderr,"original_ctype function=%s callsite=0x%llx int=%d output=0x%llx main=%d status=%d C_locale_profile=1\n",name,(unsigned long long)pc,(int)(int32_t)(uint32_t)raw,(unsigned long long)c->r[0],turn==&main_guest_turn,rc);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',ctype_family+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x70010019a0):return child_ctype(c,target,SE_CTYPE_SPACE,"isspace");\ncase UINT64_C(0x7001001aa0):return child_ctype(c,target,SE_CTYPE_DIGIT,"isdigit");\ncase UINT64_C(0x7001001b50):return child_ctype(c,target,SE_CTYPE_ALPHA,"isalpha");\ncase UINT64_C(0x7001001a90):return child_ctype(c,target,SE_CTYPE_ALNUM,"isalnum");\ncase UINT64_C(0x7001001a00):return child_ctype(c,target,SE_CTYPE_UPPER,"isupper");\ncase UINT64_C(0x70010019c0):return child_ctype(c,target,SE_CTYPE_XDIGIT,"isxdigit");')
    decimal_atoi=r'''static int child_atoi(SeCpu*c,uint64_t thunk,const char*name){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=thunk;return c->error=SE_TARGET;}
 uint64_t pc=c->rip,text=c->r[1];int rc=se_atoi_import64(c);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_%s callsite=0x%llx text=0x%llx output=%d main=%d status=%d C_locale_no_errno_profile=1\n",name,(unsigned long long)pc,(unsigned long long)text,(int)(int32_t)(uint32_t)c->r[0],turn==&main_guest_turn,rc);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',decimal_atoi+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001002090):return child_atoi(c,target,"atoi");\ncase UINT64_C(0x70010020e0):return child_atoi(c,target,"atol");')
    ceil_float=r'''static int child_ceilf(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001002030);return c->error=SE_TARGET;}
 uint64_t pc=c->rip;uint32_t input=(uint32_t)se_lane(c->xmm[0],0,4),mxcsr=c->mxcsr;
 int rc=se_ceilf_import64(c);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_ceilf tailthunk=0x%llx input=0x%08x output=0x%08x MXCSR_before=0x%x after=0x%x main=%d status=%d native_libm_not_UCRT_oracle=1\n",(unsigned long long)pc,input,(uint32_t)se_lane(c->xmm[0],0,4),mxcsr,c->mxcsr,turn==&main_guest_turn,rc);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',ceil_float+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001002030):return child_ceilf(c);')
    typed_crt=r'''static int child_typed_crt(SeCpu*c,uint64_t thunk,int(*helper)(SeCpu*),const char*name,unsigned id){
 SeExecutionTurn*turn=c->execution_context;
 /* se64-glm-fatalstops: the noreturn CRT failure imports (crtexit64.h
  * log-and-stop family: _purecall/__std_terminate/_invalid_parameter*
  * /_wassert ids) print the labelled fatal line before their stop. */
 int terminal=id==96||id==97||id==98||id==102||id==103;
 if(terminal)se64_fatalstop64(c,name);
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=thunk;return c->error=SE_TARGET;}
 uint64_t pc=c->rip,a0=c->r[1],a1=c->r[2],a2=c->r[8];uint32_t x0=(uint32_t)se_lane(c->xmm[0],0,4);
 uint64_t trig_input=0,trig_return=0;uint32_t trig_mxcsr=0;const char*trig_old_reject=0;
 if(id==22||id==23){trig_input=se_lane(c->xmm[0],0,8);trig_mxcsr=c->mxcsr;trig_old_reject=id==23?se_cos_legacy_reject64(c):se_sin_legacy_reject64(c);SeCpu diagnostic=*c;trig_return=se_load(&diagnostic,c->r[4],8);}
 int rc=helper(c);static unsigned logs[128];
 if((id==22||id==23)&&(logs[id]<8||rc))fprintf(stderr,"original_%s64 thunk=0x%llx return=0x%llx input=0x%016llx output=0x%016llx MXCSR_before=0x%x after=0x%x legacy_reject=%s main=%d status=%d native_libm_not_UCRT_oracle=1\n",name,(unsigned long long)pc,(unsigned long long)trig_return,(unsigned long long)trig_input,(unsigned long long)se_lane(c->xmm[0],0,8),trig_mxcsr,c->mxcsr,trig_old_reject,turn==&main_guest_turn,rc);
 if(id>=128||logs[id]++<8||rc)fprintf(stderr,"original_%s callsite=0x%llx rcx=0x%llx rdx=0x%llx r8=0x%llx xmm0lo=0x%08x rax=0x%llx main=%d status=%d typed_C_locale_or_native_libm_profile=1\n",name,(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)a1,(unsigned long long)a2,x0,(unsigned long long)c->r[0],turn==&main_guest_turn,rc);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',typed_crt+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001001a80):return child_typed_crt(c,target,se_strnlen_import64,"strnlen",0);\ncase UINT64_C(0x7001002270):return child_typed_crt(c,target,se_qsort_import64,"qsort",64);\ncase UINT64_C(0x70010019b0):return child_typed_crt(c,target,se_strspn_import64,"strspn",1);\ncase UINT64_C(0x70010019d0):return child_typed_crt(c,target,se_strcspn_import64,"strcspn",2);\ncase UINT64_C(0x7001001a60):return child_typed_crt(c,target,se_strpbrk_import64,"strpbrk",3);\ncase UINT64_C(0x7001001b70):return child_typed_crt(c,target,se_strncpy_import64,"strncpy",4);\ncase UINT64_C(0x70010020a0):return child_typed_crt(c,target,se_strtol_import64,"strtol",5);\ncase UINT64_C(0x70010020d0):return child_typed_crt(c,target,se_strtoul_import64,"strtoul",6);\ncase UINT64_C(0x7001002120):return child_typed_crt(c,target,se_strtoi64_import64,"_strtoi64",7);\ncase UINT64_C(0x70010020c0):return child_typed_crt(c,target,se_strtoui64_import64,"_strtoui64",8);\ncase UINT64_C(0x70010021a0):return child_typed_crt(c,target,se_strtoull_import64,"strtoull",9);\ncase UINT64_C(0x7001002180):return child_typed_crt(c,target,se_itoa_s_import64_narrow,"_itoa_s",10);\ncase UINT64_C(0x7001002100):return child_typed_crt(c,target,se_itow_s_import64,"_itow_s",11);\ncase UINT64_C(0x7001001fb0):return child_typed_crt(c,target,se_sqrtf_import64,"sqrtf",12);\ncase UINT64_C(0x7001001ff0):return child_typed_crt(c,target,se_sqrt_import64,"sqrt",13);\ncase UINT64_C(0x7001001f60):return child_typed_crt(c,target,se_sinf_native_import64,"sinf",14);\ncase UINT64_C(0x7001002000):return child_typed_crt(c,target,se_atan2_import64,"atan2",50);\ncase UINT64_C(0x7001001e20):return child_typed_crt(c,target,se_atan2f_import64,"atan2f",51);\ncase UINT64_C(0x7001001fa0):return child_typed_crt(c,target,se_fmod_import64,"fmod",52);\ncase UINT64_C(0x7001001f50):return child_typed_crt(c,target,se_fdtest_import64,"_fdtest",54);\ncase UINT64_C(0x70010020f0):return child_typed_crt(c,target,se_atof_import64,"atof",55);\ncase UINT64_C(0x70010020b0):return child_typed_crt(c,target,se_mbstowcs_s_import64,"mbstowcs_s",57);\ncase UINT64_C(0x7001002190):return child_typed_crt(c,target,se_mbsrtowcs_s_import64,"mbsrtowcs_s",60);\ncase UINT64_C(0x7001002080):return child_typed_crt(c,target,se_wcstombs_s_import64,"wcstombs_s",61);\ncase UINT64_C(0x7001002170):return child_typed_crt(c,target,se_wcsrtombs_s_import64,"wcsrtombs_s",62);\ncase UINT64_C(0x7001002110):return child_typed_crt(c,target,se_mbstowcs_import64,"mbstowcs",63);\ncase UINT64_C(0x7001000000):return child_typed_crt(c,target,se_wide_to_utf8_import64,"WideCharToMultiByte_UTF8",58);\ncase UINT64_C(0x70010017b0):return child_typed_crt(c,target,se_rtdynamiccast_image64,"__RTDynamicCast",59);\ncase UINT64_C(0x7001001e80):return child_typed_crt(c,target,se_ceil_import64,"ceil",15);\ncase UINT64_C(0x7001001f90):return child_typed_crt(c,target,se_floor_import64,"floor",16);\ncase UINT64_C(0x7001001e90):return child_typed_crt(c,target,se_exp_import64,"exp",17);\ncase UINT64_C(0x7001001e30):return child_typed_crt(c,target,se_expf_import64,"expf",18);\ncase UINT64_C(0x7001001ea0):return child_typed_crt(c,target,se_log_import64,"log",19);\ncase UINT64_C(0x7001001e60):return child_typed_crt(c,target,se_log2_import64,"log2",20);\ncase UINT64_C(0x7001001ed0):return child_typed_crt(c,target,se_log10f_import64,"log10f",21);\ncase UINT64_C(0x7001001f00):return child_typed_crt(c,target,se_sin_import64,"sin",22);\ncase UINT64_C(0x7001002020):return child_typed_crt(c,target,se_cos_import64,"cos",23);\ncase UINT64_C(0x7001001f20):return child_typed_crt(c,target,se_tan_import64,"tan",24);\ncase UINT64_C(0x7001002050):return child_typed_crt(c,target,se_asin_import64,"asin",25);\ncase UINT64_C(0x7001002040):return child_typed_crt(c,target,se_acos_import64,"acos",26);\ncase UINT64_C(0x7001002060):return child_typed_crt(c,target,se_atan_import64,"atan",27);\ncase UINT64_C(0x7001001ef0):return child_typed_crt(c,target,se_asinf_import64,"asinf",28);\ncase UINT64_C(0x7001001f40):return child_typed_crt(c,target,se_acosf_import64,"acosf",29);\ncase UINT64_C(0x7001001f30):return child_typed_crt(c,target,se_atanf_import64,"atanf",30);\ncase UINT64_C(0x7001001fd0):return child_typed_crt(c,target,se_isnan_import64,"_isnan",31);\ncase UINT64_C(0x7001001fe0):return child_typed_crt(c,target,se_finite_import64,"_finite",32);\ncase UINT64_C(0x7001001e40):return child_typed_crt(c,target,se_fminf_import64,"fminf",33);\ncase UINT64_C(0x7001001990):return child_typed_crt(c,target,se_strncat_s_import64,"strncat_s",34);\ncase UINT64_C(0x7001001a10):return child_typed_crt(c,target,se_wcscpy_s_import64,"wcscpy_s",35);\ncase UINT64_C(0x7001001a30):return child_typed_crt(c,target,se_strupr_s_import64,"_strupr_s",36);\ncase UINT64_C(0x7001001a50):return child_typed_crt(c,target,se_wcscat_s_import64,"wcscat_s",37);\ncase UINT64_C(0x7001001ab0):return child_typed_crt(c,target,se_wcsncpy_s_import64,"wcsncpy_s",38);\ncase UINT64_C(0x7001001700):return child_typed_crt(c,target,se_strrchr_import64,"strrchr",39);\ncase UINT64_C(0x70010016f0):return child_typed_crt(c,target,se_wcschr_import64,"wcschr",40);\ncase UINT64_C(0x7001002140):return child_typed_crt(c,target,se_wcstoull_import64,"wcstoull",41);\ncase UINT64_C(0x7001002150):return child_typed_crt(c,target,se_wcstoul_import64,"wcstoul",42);\ncase UINT64_C(0x7001002160):return child_typed_crt(c,target,se_wcstoll_import64,"wcstoll",43);\ncase UINT64_C(0x7001002130):return child_typed_crt(c,target,se_wtoi_import64,"_wtoi",44);\ncase UINT64_C(0x70010000f0):return child_typed_crt(c,target,se_debug_break_import,"DebugBreak",65);\ncase UINT64_C(0x7001000650):return child_typed_crt(c,target,se_output_debug_string_a_import,"OutputDebugStringA",66);\ncase UINT64_C(0x7001000150):return child_typed_crt(c,target,se_output_debug_string_w_import,"OutputDebugStringW",67);\ncase UINT64_C(0x7001000aa0):return child_typed_crt(c,target,se_map_virtual_key_a_import,"MapVirtualKeyA",68);\ncase UINT64_C(0x7001000ac0):return child_typed_crt(c,target,se_to_unicode_import,"ToUnicode",69);\ncase UINT64_C(0x7001000af0):return child_typed_crt(c,target,se_get_keyboard_layout_import,"GetKeyboardLayout",70);\ncase UINT64_C(0x70010019f0):return child_typed_crt(c,target,se_wcscoll_import,"wcscoll",71);\ncase UINT64_C(0x70010019e0):return child_typed_crt(c,target,se_wcsicoll_import,"_wcsicoll",72);\ncase UINT64_C(0x7001002070):return child_typed_crt(c,target,se_strtod_import64,"strtod",73);\ncase UINT64_C(0x7001002280):return child_typed_crt(c,target,se_gmtime64_s_import64,"_gmtime64_s",74);\ncase UINT64_C(0x70010022f0):return child_typed_crt(c,target,se_localtime64_s_import64,"_localtime64_s",75);\ncase UINT64_C(0x70010022d0):return child_typed_crt(c,target,se_mkgmtime64_import64,"_mkgmtime64",76);\ncase UINT64_C(0x70010022b0):return child_typed_crt(c,target,se_strftime_import64,"strftime",77);\ncase UINT64_C(0x7001000060):return child_typed_crt(c,target,se_local_file_time_to_file_time_import,"LocalFileTimeToFileTime",78);\ncase UINT64_C(0x7001000080):return child_typed_crt(c,target,se_system_time_to_file_time_import,"SystemTimeToFileTime",79);\ncase UINT64_C(0x7001000330):return child_typed_crt(c,target,se_file_time_to_system_time_import,"FileTimeToSystemTime",80);\ncase UINT64_C(0x7001000420):return child_typed_crt(c,target,se_file_time_to_local_file_time_import,"FileTimeToLocalFileTime",81);\ncase UINT64_C(0x70010005c0):return child_typed_crt(c,target,se_compare_file_time_import,"CompareFileTime",82);\ncase UINT64_C(0x7001000490):return child_typed_crt(c,target,se_system_time_to_tz_specific_local_time_import,"SystemTimeToTzSpecificLocalTime",83);\ncase UINT64_C(0x7001000660):return child_typed_crt(c,target,se_get_time_zone_information_import,"GetTimeZoneInformation",84);\ncase UINT64_C(0x7001002430):return child_typed_crt(c,target,se_hidp_get_caps_import,"HidP_GetCaps",85);\ncase UINT64_C(0x7001002440):return child_typed_crt(c,target,se_hidd_string_import,"HidD_GetSerialNumberString",86);\ncase UINT64_C(0x7001002450):return child_typed_crt(c,target,se_hidd_string_import,"HidD_GetProductString",87);\ncase UINT64_C(0x7001002460):return child_typed_crt(c,target,se_hidd_string_import,"HidD_GetManufacturerString",88);\ncase UINT64_C(0x7001002470):return child_typed_crt(c,target,se_hidd_feature_import,"HidD_SetFeature",89);\ncase UINT64_C(0x7001002480):return child_typed_crt(c,target,se_hidd_feature_import,"HidD_GetFeature",90);\ncase UINT64_C(0x7001002490):return child_typed_crt(c,target,se_hidd_free_preparsed_data_import,"HidD_FreePreparsedData",91);\ncase UINT64_C(0x70010024a0):return child_typed_crt(c,target,se_hidd_get_preparsed_data_import,"HidD_GetPreparsedData",92);\ncase UINT64_C(0x70010024c0):return child_typed_crt(c,target,se_hidd_get_attributes_import,"HidD_GetAttributes",93);\ncase UINT64_C(0x70010024d0):return child_typed_crt(c,target,se_hidp_get_value_caps_import,"HidP_GetValueCaps",94);\ncase UINT64_C(0x70010003c0):return child_create_file_w(c);\ncase UINT64_C(0x7001001670):return child_typed_crt(c,target,se__purecall_import64,"_purecall",96);\ncase UINT64_C(0x70010016d0):return child_typed_crt(c,target,se__std_terminate_import64,"__std_terminate",97);\ncase UINT64_C(0x70010017e0):return child_typed_crt(c,target,se__invalid_parameter_noinfo_noreturn_import64,"_invalid_parameter_noinfo_noreturn",98);\ncase UINT64_C(0x70010017f0):return child_typed_crt(c,target,se__seh_filter_dll_import64,"_seh_filter_dll",99);\ncase UINT64_C(0x7001001830):return child_typed_crt(c,target,se__execute_onexit_table_import64,"_execute_onexit_table",100);\ncase UINT64_C(0x7001001890):return child_typed_crt(c,target,se__seh_filter_exe_import64,"_seh_filter_exe",101);\ncase UINT64_C(0x70010018a0):return child_typed_crt(c,target,se__wassert_import64,"_wassert",102);\ncase UINT64_C(0x70010018e0):return child_typed_crt(c,target,se__invalid_parameter_noinfo_import64,"_invalid_parameter_noinfo",103);\ncase UINT64_C(0x7001001680):return child_typed_crt(c,target,se__std_type_info_name_import64,"__std_type_info_name",104);\ncase UINT64_C(0x7001001740):return child_typed_crt(c,target,se__std_type_info_compare_import64,"__std_type_info_compare",105);\ncase UINT64_C(0x7001001760):return child_typed_crt(c,target,se__std_type_info_destroy_list_import64,"__std_type_info_destroy_list",106);\ncase UINT64_C(0x7001000cb0):return child_typed_crt(c,target,se_ntohs_import,"ntohs",107);\ncase UINT64_C(0x7001000d00):return child_typed_crt(c,target,se_htons_import,"htons",108);\ncase UINT64_C(0x7001000e40):return child_typed_crt(c,target,se_htonl_import,"htonl",109);\ncase UINT64_C(0x7001000e50):return child_typed_crt(c,target,se_ntohl_import,"ntohl",110);\ncase UINT64_C(0x7001000ce0):return child_typed_crt(c,target,se_inet_addr_import,"inet_addr",111);\ncase UINT64_C(0x7001000d40):return child_typed_crt(c,target,se_wsa_get_last_error_import,"WSAGetLastError",112);\ncase UINT64_C(0x7001000d80):return child_typed_crt(c,target,se_wsa_async_select_import,"WSAAsyncSelect",113);\ncase UINT64_C(0x7001002240):return child_typed_crt(c,target,se_bsearch_s_import64,"bsearch_s",114);\ncase UINT64_C(0x7001002250):return child_typed_crt(c,target,se_bsearch_import64,"bsearch",115);')
    # round21:se64-glm-routeprep bulk routing of already-contracted headers (no new state objects).
    routeprep_wrap=r"""
static int child_stdio_wide(SeCpu*c,uint64_t thunk,unsigned service,const char*name){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=thunk;return c->error=SE_TARGET;}
 uint64_t pc=c->rip,format=c->r[4];int rc=se_stdio_wide_import64(c,service);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_%s callsite=0x%llx format=0x%llx result=0x%llx status=%d\n",name,(unsigned long long)pc,(unsigned long long)format,(unsigned long long)c->r[0],rc);
 return rc;
}
static int child_crtheap(SeCpu*c,uint64_t thunk,const char*name,int(*helper)(SeCpu*,SeCrt*,SeHeap*)){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=thunk;return c->error=SE_TARGET;}
 uint64_t pc=c->rip,a0=c->r[1],a1=c->r[2];int rc=helper(c,&crt,&heap);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_%s callsite=0x%llx arg0=0x%llx arg1=0x%llx result=0x%llx status=%d\n",name,(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)a1,(unsigned long long)c->r[0],rc);
 return rc;
}
static int child_heaponly(SeCpu*c,uint64_t thunk,const char*name,int(*helper)(SeCpu*,SeHeap*)){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=thunk;return c->error=SE_TARGET;}
 uint64_t pc=c->rip,a0=c->r[1];int rc=helper(c,&heap);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_%s callsite=0x%llx arg0=0x%llx result=0x%llx status=%d\n",name,(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)c->r[0],rc);
 return rc;
}
static int child_hid_detail(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001001650);return c->error=SE_TARGET;}
 uint64_t pc=c->rip;int rc=se_setupdi_get_device_interface_detail_w_import(c,&child_hid_sets);static unsigned logs;
 if(logs++<8||rc)fprintf(stderr,"original_SetupDiGetDeviceInterfaceDetailW callsite=0x%llx result=0x%llx status=%d\n",(unsigned long long)pc,(unsigned long long)c->r[0],rc);
 return rc;
}
static SeDInput8*child_input;static int child_controller_inventory(void*context);
/* rand/srand: the recorded strict-prefix fixture (main thread only) until the prefix ends; then the
 * UCRT per-thread LCG, seeding the main thread from the fixture state so its sequence continues. */
static int child_rand_route(SeCpu*c,int seed){
 if(!child_after_strict_prefix)return fixture_platform_random(c,seed);
 static _Thread_local int seeded;if(!seeded){seeded=1;se_rand_state64=platform_random.value;}
 return child_typed_crt(c,seed?UINT64_C(0x7001002260):UINT64_C(0x7001002230),seed?se_srand_import64:se_rand_import64,seed?"srand":"rand",seed?120:119);
}
static SeXInputShm64*child_xinput_shared;static int child_xinput_fd=-1;
static int child_xinput_open(void){
 if(child_xinput_shared)return 1;const char*path=getenv("SE64_INPUT_SHM");if(!path||!*path)return 0;
 int fd=open(path,O_RDONLY|O_CLOEXEC);if(fd<0)return 0;struct stat st;
 if(fstat(fd,&st)||st.st_size<(off_t)sizeof(SeXInputShm64)){close(fd);return 0;}
 void*m=mmap(NULL,sizeof(SeXInputShm64),PROT_READ,MAP_SHARED,fd,0);if(m==MAP_FAILED){close(fd);return 0;}
 child_xinput_fd=fd;child_xinput_shared=(SeXInputShm64*)m;return 1;
}
static int child_xinput_state(void*context,uint32_t user,uint8_t out[16]){
 static SeXInputSnapshot64 last;static int have_last;SeXInputSnapshot64 state;if(user||!context)return 0;if(se_xinput_shm_read(context,&state)){last=state;have_last=1;}else if(have_last)state=last;else return 0;se_xinput_shm_state_bytes(&state,out);return 1;
}
static int child_xinput_shm_caps(void*context,uint32_t user,uint8_t out[20]){
 SeXInputSnapshot64 state;if(user||!context)return 0;if(!se_xinput_shm_read(context,&state))return -1;(void)state;se_xinput_shm_caps_bytes(out);return 1;
}
static int child_xinput_get_state(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001000c80);return c->error=SE_TARGET;}
 (void)child_xinput_open();
 uint64_t pc=c->rip;uint32_t user=(uint32_t)se_winarg(c,0);int rc=se_xinput_get_state_connected_import(c,child_xinput_state,child_xinput_shared);
 static SeDrvLog64 drvlog_xinput_get_state;if(se64_hot_log_take64(&drvlog_xinput_get_state,rc)){fprintf(stderr,"original_XInputGetState callsite=0x%llx user=%u result=0x%llx status=%d input_bridge=1\n",(unsigned long long)pc,user,(unsigned long long)c->r[0],rc);se64_log_tick64();}return rc;
}
"""
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',routeprep_wrap+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    routeprep_cases=''.join('\ncase UINT64_C(0x%x):return %s;'%(a,x) for a,x in [
     (0x7001001bc0,'child_stdio_wide(c,target,SE_WIO_VSWPRINTF,"__stdio_common_vswprintf")'),
     (0x7001001d60,'child_stdio_wide(c,target,SE_WIO_VSWPRINTF_S,"__stdio_common_vswprintf_s")'),
     (0x7001001d00,'child_stdio_wide(c,target,SE_WIO_VSWPRINTF_P,"__stdio_common_vswprintf_p")'),
     (0x7001001d10,'child_stdio_wide(c,target,SE_WIO_VSNWPRINTF_S,"__stdio_common_vsnwprintf_s")'),
     (0x7001001dc0,'child_stdio_wide(c,target,SE_WIO_VSPRINTF_P,"__stdio_common_vsprintf_p")'),
     (0x7001001ce0,'child_stdio_wide(c,target,SE_WIO_VSNPRINTF_S,"__stdio_common_vsnprintf_s")'),
     (0x7001001c20,'child_stdio_wide(c,target,SE_WIO_VFPRINTF,"__stdio_common_vfprintf")'),
     (0x7001001ca0,'child_stdio_wide(c,target,SE_WIO_VFPRINTF_S,"__stdio_common_vfprintf_s")'),
     (0x7001001c30,'child_stdio_wide(c,target,SE_WIO_VSWSCANF,"__stdio_common_vswscanf")'),
     (0x7001000bf0,'child_crtheap(c,target,"CoTaskMemAlloc",se_co_task_mem_alloc_import)'),
     (0x7001000340,'child_crtheap(c,target,"FormatMessageA",se_format_message_a_import)'),
     (0x7001000230,'child_crtheap(c,target,"GlobalAlloc",se_global_alloc_import)'),
     (0x7001002300,'child_crtheap(c,target,"_aligned_malloc",se_aligned_malloc_import)'),
     (0x70010002e0,'child_crtheap(c,target,"GetProcessHeap",child_get_process_heap)'),
     (0x70010002c0,'child_crtheap(c,target,"HeapAlloc",child_heap_alloc)'),
     (0x70010002d0,'child_heaponly(c,target,"HeapFree",child_heap_free)'),
     (0x7001002380,'child_crtheap(c,target,"localeconv",child_localeconv)'),
     (0x7001001770,'child_crtheap(c,target,"__std_exception_copy",se__std_exception_copy_import64)'),
     (0x7001000bd0,'child_heaponly(c,target,"CoTaskMemFree",se_co_task_mem_free_import)'),
     (0x7001000210,'child_heaponly(c,target,"GlobalLock",se_global_lock_import)'),
     (0x7001000220,'child_heaponly(c,target,"GlobalUnlock",se_global_unlock_import)'),
     (0x7001000380,'child_heaponly(c,target,"LocalFree",se_local_free_import)'),
     (0x7001002310,'child_heaponly(c,target,"_msize",se_msize_import)'),
     (0x7001002350,'child_heaponly(c,target,"_aligned_free",se_aligned_free_import)'),
     (0x7001001780,'child_heaponly(c,target,"__std_exception_destroy",se__std_exception_destroy_import64)'),
     (0x7001001650,'child_hid_detail(c)'),(0x7001000c80,'child_xinput_get_state(c)'),
     (0x7001001eb0,'child_typed_crt(c,target,se_pow_import64,"pow",116)'),(0x7001001ec0,'child_typed_crt(c,target,se_modf_import64,"modf",117)'),(0x7001001f80,'child_typed_crt(c,target,se_modff_import64,"modff",118)'),
     (0x7001002230,'child_rand_route(c,0)'),(0x7001002260,'child_rand_route(c,1)')])
    source=source.replace('case UINT64_C(0x7001002230):return fixture_platform_random(c,0);\n','',1).replace('case UINT64_C(0x7001002260):return fixture_platform_random(c,1);\n','',1)
    source=replace_once(source,'switch(target){','switch(target){'+routeprep_cases)
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',r"""/* KERNEL32 process heap over the shared CRT heap (winheap64.h), and C-locale localeconv
 * storage allocated once from the same guest heap (CRT-owned, valid until setlocale). */
static SeWinHeap64 child_winheap={SE_WINHEAP_HANDLE64};
static int child_get_process_heap(SeCpu*c,SeCrt*crt,SeHeap*h){(void)crt;(void)h;return se_get_process_heap_import(c,&child_winheap);}
static int child_heap_alloc(SeCpu*c,SeCrt*crt,SeHeap*h){return se_heap_alloc_import(c,crt,h,&child_winheap);}
static int child_heap_free(SeCpu*c,SeHeap*h){return se_heap_free_import(c,h,&child_winheap);}
static SeLocale64 child_lconv;
static int child_localeconv(SeCpu*c,SeCrt*crt,SeHeap*h){
 if(!child_lconv.lconv){uint64_t a=se_heap_malloc(c,crt,h,SE_LCONV_SIZE64),b=a?se_heap_malloc(c,crt,h,SE_LCONV_SCRATCH64):0;if(c->error)return c->error;if(!a||!b)return c->error=SE_TARGET;child_lconv=(SeLocale64){a,b,SE_LCONV_SCRATCH64};}
 return se_localeconv_import(c,&child_lconv);
}
"""+'static int fixture_file_call(SeCpu*c,unsigned operation){')

    wide_icmp=r'''static int child_wcsicmp(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001001ae0);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,a=c->r[1],b=c->r[2];int rc=se_wcsicmp_import64(c);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_wcsicmp callsite=0x%llx a=0x%llx b=0x%llx output=0x%llx status=%d ASCII_C_locale_profile=1\n",(unsigned long long)pc,(unsigned long long)a,(unsigned long long)b,(unsigned long long)c->r[0],rc);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',wide_icmp+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001001ae0):return child_wcsicmp(c);')
    event_log=r'''static int child_event_logged(SeCpu*c,unsigned api){
 uint64_t pc=c->rip,a=se_winarg(c,0),ret=se_load(c,c->r[4],8);if(c->error)return c->error;
 int main_turn=c->execution_context==&main_guest_turn;int waiting=0;if(api==SE_EVENT_SET){pthread_mutex_lock(&events.gate);SeEvent*e=se_event_locked(&events,a);waiting=e&&e->waiters;pthread_mutex_unlock(&events.gate);}
 uint64_t detail0=se_winarg(c,1),detail1=se_winarg(c,2);int rc=se_event_import(c,&events,api);uint64_t out=c->r[0];if(api==SE_EVENT_CREATE)se64_sync_record_at(c,pc,SE64_SYNC_CREATE_EVENT,&out,1,detail1,out,(uint32_t)detail1,(uint32_t)detail0);else se64_sync_record_at(c,pc,api==SE_EVENT_SET?SE64_SYNC_SET_EVENT:SE64_SYNC_RESET_EVENT,&a,1,0,out,0,0);if(!rc&&waiting&&child_dispatch_armed&&c->execution_context&&se_execution_handoff(c,c->execution_context,1))return c->error;static unsigned logs;
 if(child_dispatch_armed&&(logs++<512||rc))fprintf(stderr,"original_event api=%s callsite=0x%llx return=0x%llx arg0=0x%llx result=0x%llx status=%d main=%d\n",api==SE_EVENT_SET?"SetEvent":api==SE_EVENT_RESET?"ResetEvent":"CreateEvent",(unsigned long long)pc,(unsigned long long)ret,(unsigned long long)a,(unsigned long long)c->r[0],rc,main_turn);
 return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',event_log+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'case UINT64_C(0x7001000020):return se_event_import(c,&events,SE_EVENT_SET);','case UINT64_C(0x7001000020):return child_event_logged(c,SE_EVENT_SET);')
    source=replace_once(source,'case UINT64_C(0x7001000030):return se_event_import(c,&events,SE_EVENT_RESET);','case UINT64_C(0x7001000030):return child_event_logged(c,SE_EVENT_RESET);')
    source=replace_once(source,'case UINT64_C(0x7001000050):return se_event_import(c,&events,SE_EVENT_CREATE);','case UINT64_C(0x7001000050):return child_event_logged(c,SE_EVENT_CREATE);')
    calloc_shim=r'''static int child_calloc(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held||turn->space!=main_guest_turn.space){fprintf(stderr,"child_calloc_guard armed=%d turn=%p held=%d space=%p heap=%p process=%p guest=%p main=%d\\n",child_dispatch_armed,(void*)turn,turn?turn->held:-1,turn?(void*)turn->space:NULL,(void*)&heap,turn?(void*)turn->process:NULL,(void*)&guest_execution,turn==&main_guest_turn);c->rip=UINT64_C(0x7001002360);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,count=c->r[1],size=c->r[2];SeCrt errno_crt;if(child_errno_crt(c,&errno_crt))return c->error;int rc=se_heap_calloc_import64(c,&errno_crt,turn->space);static unsigned logs;
 if(logs++<16||rc||!c->r[0])fprintf(stderr,"original_calloc callsite=0x%llx count=%llu size=%llu result=0x%llx status=%d existing_process_heap_zeroed=1\n",(unsigned long long)pc,(unsigned long long)count,(unsigned long long)size,(unsigned long long)c->r[0],rc);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',calloc_shim+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001002360):return child_calloc(c);')
    free_shim=r'''static int child_free(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held||turn->space!=main_guest_turn.space){c->rip=UINT64_C(0x7001002330);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,address=c->r[1];int rc=se_heap_free_import64(c,turn->space);if(!rc)se_execution_refresh(c,turn);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_free callsite=0x%llx address=0x%llx status=%d main_process_heap_owned_only=1\n",(unsigned long long)pc,(unsigned long long)address,rc);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',free_shim+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001002330):return child_free(c);')
    formatted=r'''static int child_secure_format64(SeCpu*c){
 if(!child_dispatch_armed)return se_crt_import(c,&crt,SE_CRT_VSPRINTF_S);
 SeCpu peek=*c;peek.error=0;
 uint64_t pc=c->rip,options=se_winarg(&peek,0),buffer=se_winarg(&peek,1),count=se_winarg(&peek,2),format=se_winarg(&peek,3),locale=se_winarg(&peek,4),arguments=se_winarg(&peek,5);
 uint64_t first=peek.error?0:se_load(&peek,arguments,8);char text[129]={0};
 if(!peek.error){for(unsigned i=0;i<128;++i){text[i]=(char)se_load(&peek,format+i,1);if(peek.error||!text[i])break;}}
 static _Thread_local unsigned logs,padded_logs;int report=logs++<16||(strstr(text,"%0")&&padded_logs++<64);
 if(report)fprintf(stderr,"original_vsprintf_s callsite=0x%llx options=0x%llx count=%llu locale=0x%llx arguments=0x%llx first=0x%llx format=%s diagnostic_read_error=%d\n",(unsigned long long)pc,(unsigned long long)options,(unsigned long long)count,(unsigned long long)locale,(unsigned long long)arguments,(unsigned long long)first,text,peek.error);
 int rc=se_crt_import(c,&crt,SE_CRT_VSPRINTF_S);
 if(report||rc)fprintf(stderr,"original_vsprintf_s_return callsite=0x%llx buffer=0x%llx length=%lld status=%d format=%s\n",(unsigned long long)pc,(unsigned long long)buffer,(long long)(int32_t)c->r[0],rc,rc?text:"");
 return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',formatted+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'case UINT64_C(0x7001001cf0):return se_crt_import(c,&crt,SE_CRT_VSPRINTF_S);','case UINT64_C(0x7001001cf0):return child_secure_format64(c);')
    plain_formatted=r'''static int child_plain_format64(SeCpu*c){
 if(!child_dispatch_armed)return se_crt_import(c,&crt,SE_CRT_VSPRINTF);
 SeCpu peek=*c;peek.error=0;
 uint64_t pc=c->rip,options=se_winarg(&peek,0),buffer=se_winarg(&peek,1),count=se_winarg(&peek,2),format=se_winarg(&peek,3),locale=se_winarg(&peek,4),arguments=se_winarg(&peek,5);
 char text[129]={0};
 if(!peek.error){for(unsigned i=0;i<128;++i){text[i]=(char)se_load(&peek,format+i,1);if(peek.error||!text[i])break;}}
 static _Thread_local unsigned logs;int rc=se_crt_import(c,&crt,SE_CRT_VSPRINTF);
 if(logs++<16||rc)fprintf(stderr,"original_vsprintf callsite=0x%llx options=0x%llx buffer=0x%llx count=0x%llx locale=0x%llx arguments=0x%llx format=%s length=%lld status=%d\n",(unsigned long long)pc,(unsigned long long)options,(unsigned long long)buffer,(unsigned long long)count,(unsigned long long)locale,(unsigned long long)arguments,text,(long long)(int32_t)c->r[0],rc);
 return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',plain_formatted+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'case UINT64_C(0x7001001b90):return se_crt_import(c,&crt,SE_CRT_VSPRINTF);','case UINT64_C(0x7001001b90):return child_plain_format64(c);')
    tickcount=r'''static int child_tickcount32(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001000830);return c->error=SE_TARGET;}
 uint64_t pc=c->rip;int rc=se_tickcount32_import(c,se_posix_tickcount32,NULL);
 static _Thread_local unsigned calls;
 if(calls++<8||rc)fprintf(stderr,"original_GetTickCount callsite=0x%llx result=0x%llx status=%d policy=CLOCK_BOOTTIME_DWORD_milliseconds\n",(unsigned long long)pc,(unsigned long long)c->r[0],rc);
 return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',tickcount+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001000830):return child_tickcount32(c);')
    priority=r'''static int child_set_thread_priority(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context?c->execution_context:&main_guest_turn;
 if(!turn||!turn->held){c->rip=UINT64_C(0x7001000350);return c->error=SE_TARGET;}
 uint64_t handle=se_winarg(c,0),raw_priority=se_winarg(c,1);if(c->error)return c->error;
 if(!child_dispatch_armed){
  int32_t priority=(int32_t)(uint32_t)raw_priority;
  if(priority < -2||priority > 2){if(handle!=SE_CURRENT_THREAD_PSEUDO||priority!=15){c->rip=UINT64_C(0x7001000350);return c->error=SE_TARGET;}}
  int valid=handle==SE_CURRENT_THREAD_PSEUDO;
  if(!valid){if(pthread_mutex_lock(&guest_threads.native.gate))return c->error=SE_TARGET;SeThread*t=se_thread_locked(&guest_threads.native,handle);valid=t&&!t->finished;pthread_mutex_unlock(&guest_threads.native.gate);}
  if(!valid){se_win_error(c,6);return se_crt_return(c,0);}
  fprintf(stderr,"original_SetThreadPriority_prefix callsite=0x%llx handle=0x%llx priority=%d result=1 scheduler_effect=deferred_until_child_dispatch\n",(unsigned long long)c->rip,(unsigned long long)handle,priority);
  return se_crt_return(c,1);
 }
 if(handle!=SE_CURRENT_THREAD_PSEUDO){
  uint64_t pc=c->rip;SeOwnedPrioritySnapshot64 snapshot={0};int rc=se_set_owned_priority_import(c,&guest_threads.native,se_owned_priority_native64,&snapshot);fprintf(stderr,"original_SetThreadPriority_owned callsite=0x%llx handle=0x%llx result=%llu status=%d LastError=%u target_native_tid=%d native_nice_before=%d after=%d errno=%d applied=%d policy=SCHED_OTHER_owned_minus_Windows_priority\n",(unsigned long long)pc,(unsigned long long)handle,(unsigned long long)c->r[0],rc,c->last_error,snapshot.tid,snapshot.before,snapshot.after,snapshot.native_errno,snapshot.applied);return rc;
 }
 uint64_t pc=c->rip;SePrioritySnapshot64 snapshot={0};int rc=se_set_self_priority_import(c,se_self_priority_native,&snapshot);fprintf(stderr,"original_SetThreadPriority callsite=0x%llx result=%llu status=%d LastError=%u native_nice_before=%d after=%d errno=%d applied=%d policy=SCHED_OTHER_nice_minus20\n",(unsigned long long)pc,(unsigned long long)c->r[0],rc,c->last_error,snapshot.before,snapshot.after,snapshot.native_errno,snapshot.applied);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',priority+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    if 'case UINT64_C(0x7001000350):return fixture_thread_priority(c);' in source:
        source=replace_once(source,'case UINT64_C(0x7001000350):return fixture_thread_priority(c);','case UINT64_C(0x7001000350):return child_set_thread_priority(c);')
    else:
        source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001000350):return child_set_thread_priority(c);')
    currentthread=r'''static int child_current_thread_handle(SeCpu*c){
 /* GetCurrentThread is a pure Windows pseudo-handle provider. It is needed
  * during the original cold prefix as well as on an armed continuation. */
 uint64_t pc=c->rip;int rc=se_current_thread_import(c);fprintf(stderr,"original_GetCurrentThread callsite=0x%llx result=0x%llx status=%d\n",(unsigned long long)pc,(unsigned long long)c->r[0],rc);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',currentthread+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    if 'case UINT64_C(0x7001000320):return se_startup_import(c,&p,5);' in source:
        source=replace_once(source,'case UINT64_C(0x7001000320):return se_startup_import(c,&p,5);','case UINT64_C(0x7001000320):return child_current_thread_handle(c);')
    else:
        source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001000320):return child_current_thread_handle(c);')
    hidguid=r'''static int child_hid_guid(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x70010024b0);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,output=se_winarg(c,0);int rc=se_hid_guid_import(c);
 fprintf(stderr,"original_HidD_GetHidGuid callsite=0x%llx output=0x%llx status=%d",(unsigned long long)pc,(unsigned long long)output,rc);if(!rc)fprintf(stderr," fields=%llx/%llx/%llx/%llx",(unsigned long long)se_load(c,output,4),(unsigned long long)se_load(c,output+4,2),(unsigned long long)se_load(c,output+6,2),(unsigned long long)se_load(c,output+8,8));fputc('\n',stderr);return c->error?c->error:rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',hidguid+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x70010024b0):return child_hid_guid(c);')
    beginthread=r'''static int child_beginthread(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001001950);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,start=se_winarg(c,0),parameter=se_winarg(c,2);
 int rc=se_guest_beginthread_import(c,turn,&guest_threads);
 fprintf(stderr,"original_beginthread callsite=0x%llx start=0x%llx parameter=0x%llx result=0x%llx status=%d\n",(unsigned long long)pc,(unsigned long long)start,(unsigned long long)parameter,(unsigned long long)c->r[0],rc);return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',beginthread+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001001950):return child_beginthread(c);')
    timers=r'''static int child_time_get_dev_caps(SeCpu*c){
 if(!child_dispatch_armed||c->execution_context!=&main_guest_turn){c->rip=UINT64_C(0x7001002500);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,output=se_winarg(c,0);int rc=se_time_get_dev_caps_import(c,se_timer_caps_native,NULL);fprintf(stderr,"original_timeGetDevCaps callsite=0x%llx output=0x%llx result=%llu status=%d",(unsigned long long)pc,(unsigned long long)output,(unsigned long long)c->r[0],rc);
 if(!rc&&!c->r[0])fprintf(stderr," minimum=%llu maximum=%llu",(unsigned long long)se_load(c,output,4),(unsigned long long)se_load(c,output+4,4));fputc('\n',stderr);return c->error?c->error:rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',timers+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x7001002500):return child_time_get_dev_caps(c);')
    dxgi = r'''static SeDxgiGuestProvider*child_dxgi;static uint8_t child_dxgi_memory[65536];
static int child_create_dxgi_factory(SeCpu*c){
 if(!child_dispatch_armed||!getenv("SE64_NATIVE_DXGI")||c->execution_context!=&main_guest_turn||child_window_phase!=2){c->rip=UINT64_C(0x7001002520);return c->error=SE_TARGET;}
 if(!main_guest_turn.held)return c->error=SE_TARGET;
 uint64_t iid=se_winarg(c,0),output=se_winarg(c,1);if(c->error)return c->error;
 if(!child_dxgi){
  if(se_heap_map(c,&heap,UINT64_C(0x7d10000000),sizeof(child_dxgi_memory),child_dxgi_memory,0))return c->error;
  child_dxgi=se_dxgi_provider_new(UINT64_C(0x7d10000000));if(!child_dxgi)return c->error=SE_MEMORY;
  if(se_dxgi_provider_initialize(c,child_dxgi))return c->error;
  if(se_dxgi_provider_bind_window(c,child_dxgi,child_native_window.handle,child_native_window.native_window))return c->error;
 }
 int rc=se_dxgi_create_factory_import(c,child_dxgi);
 fprintf(stderr,"original_CreateDXGIFactory iid=0x%llx output=0x%llx result=0x%llx proxy=0x%llx status=%d real_native=1\n",(unsigned long long)iid,(unsigned long long)output,(unsigned long long)c->r[0],(unsigned long long)(rc?0:se_load(c,output,8)),rc);return rc;
}
static int child_dxgi_call(SeCpu*c,uint64_t target){
 if(!child_dxgi||!main_guest_turn.held||c->execution_context!=&main_guest_turn)return c->error=SE_TARGET;
 uint64_t pc=c->rip,args[4];for(unsigned i=0;i<4;++i)args[i]=se_winarg(c,i);if(c->error)return c->error;
 int rc=se_dxgi_guest_dispatch(c,child_dxgi,target);
 fprintf(stderr,"original_DXGI_call target=0x%llx callsite=0x%llx this=0x%llx arg1=0x%llx arg2=0x%llx arg3=0x%llx result=0x%llx status=%d\n",(unsigned long long)target,(unsigned long long)pc,(unsigned long long)args[0],(unsigned long long)args[1],(unsigned long long)args[2],(unsigned long long)args[3],(unsigned long long)c->r[0],rc);
 if(rc==SE_TARGET)c->rip=target;return rc;
}
'''
    source = '#include "d3d11/dxgi_guest_api.h"\n' + source
    source = replace_once(source, 'static int fixture_file_call(SeCpu*c,unsigned operation){', dxgi+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source = replace_once(source, 'switch(target){', 'if(target>=UINT64_C(0x7006000000)&&target<UINT64_C(0x7006004000))return child_dxgi_call(c,target);\nswitch(target){\ncase UINT64_C(0x7001002520):return child_create_dxgi_factory(c);')
    # Declared display profile (display_modes64.h): IDXGIOutput::GetDesc and
    # GetDisplayModeList are answered by the provider above (same 1920x1080@60
    # profile), and the one display-metric thunk the image imports
    # (GetSystemMetrics 0x70010008f0) already has the strict-prefix case
    # (se_system_metric_import, SM_REMOTESESSION only), so it is replaced in
    # place: unarmed keeps the prefix behaviour byte-identically, armed adds
    # SM_CXSCREEN/SM_CYSCREEN from the same declared desktop.
    display = r'''static unsigned child_display_metric_logs;
static int child_display_metric(SeCpu*c){
 if(!child_dispatch_armed)return se_system_metric_import(c,&desktop_state);
 int32_t metric=(int32_t)se_winarg(c,0);if(c->error)return c->error;
 if(metric==0||metric==1){
  uint64_t pc=c->rip;int rc=se_display_metric_import64(c,&se_display_1080p64);
  if(child_display_metric_logs++<16)fprintf(stderr,"original_GetSystemMetrics callsite=0x%llx metric=%d value=%llu status=%d\n",(unsigned long long)pc,metric,(unsigned long long)c->r[0],rc);
  return rc;
 }
 return se_system_metric_import(c,&desktop_state);
}
'''
    source = replace_once(source, '#include "desktop64.h"', '#include "desktop64.h"\n#include "display_modes64.h"')
    source = replace_once(source, 'static int fixture_file_call(SeCpu*c,unsigned operation){', display+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source = replace_once(source, 'case UINT64_C(0x70010008f0):return se_system_metric_import(c,&desktop_state);', 'case UINT64_C(0x70010008f0):return child_display_metric(c);')
    # The original shader-cache directory is writable fixture state, separate
    # from the read-only GOG Data bind used by asset reads.
    source = replace_once(source, 'int rc=se_create_directory_a_import(c,&folder_state);',
        'SeFolder64 directory_mappings[3]={folder_mappings[0],folder_mappings[1],{0,"Data","./WritableData"}};SeFolders64 directory_state={directory_mappings,3,folder_state.flags|(child_dispatch_armed?SE_FOLDER_ASCII_CASEFOLD:0)};\n int rc=se_create_directory_a_import(c,&directory_state);')
    source = replace_once(source, 'se_folder_parent(c,&folder_state,path,leaf,&error)', 'se_folder_parent(c,&directory_state,path,leaf,&error)')
    exception_shim=r'''static int child_raise_thread_name(SeCpu*c){
 if(!child_dispatch_armed)return c->error=SE_TARGET;
 fprintf(stderr,"original_thread_name_exception begin pc=0x%llx filter=0x%llx\n",(unsigned long long)c->rip,(unsigned long long)observed_thread_name_scope.filter);
 int rc=se_thread_name_exception64(c,&observed_thread_name_scope);
 fprintf(stderr,"original_thread_name_exception done status=%d resume=0x%llx\n",rc,(unsigned long long)c->rip);return rc;
}
'''
    source='#include "thread_name_exception64.h"\n#include "observed_thread_name_scope.h"\n'+source
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',exception_shim+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','switch(target){\ncase UINT64_C(0x70010001b0):return child_raise_thread_name(c);')
    input_shim=r'''static SeDInput8*child_input;static uint8_t child_input_bytes[65536];
static int child_create_input(SeCpu*c){
 if(!child_dispatch_armed||c->execution_context!=&main_guest_turn)return c->error=SE_TARGET;
 if(!child_input){if(se_heap_map(c,&heap,UINT64_C(0x7d40000000),sizeof(child_input_bytes),child_input_bytes,0))return c->error;child_input=se_dinput8_new(UINT64_C(0x7d40000000),UINT64_C(0x140000000));if(!child_input)return c->error=SE_MEMORY;}
 if(child_window_phase!=2||!se_dinput8_bind_window(child_input,child_native_window.handle,child_native_window.native_window))return c->error=SE_TARGET;
 /* The declared window provider also owns headless focus; SDL has no video window there. */
 if(!se_dinput8_set_focus_provider(child_input,child_win_focus,child_native_window.native_window))return c->error=SE_TARGET;
 uint64_t pc=c->rip;int rc=se_dinput8_create(c,child_input);fprintf(stderr,"original_DirectInput8Create pc=0x%llx result=0x%llx status=%d SDL_events=%d\n",(unsigned long long)pc,(unsigned long long)c->r[0],rc,se_dinput8_events_ready());return rc;
}
static int child_initial_caps(SeCpu*c){
 if(child_dispatch_armed&&!(c->execution_context==&main_guest_turn&&child_window_phase==2&&c->rip==UINT64_C(0x140cdfa3a))){
  /* GetKeyState reads the calling thread's message-queue key state; only the
   * window/pump owner (main guest turn, created window) has queued input, any
   * other thread sees the empty-queue state (key_state64.h contract). */
  SeExecutionTurn*kt=c->execution_context;if(!kt||!kt->held)return c->error=SE_TARGET;
  int owner=kt==&main_guest_turn&&child_window_phase==2;
  uint32_t vk=(uint32_t)se_winarg(c,0);if(c->error)return c->error;
  SeKeyQueue64 queue;memset(&queue,0,sizeof queue);
  if(owner){int down;if(vk==1&&child_xinput_open()){SeXInputSnapshot64 state;if(!se_xinput_shm_read(child_xinput_shared,&state))return c->error=SE_TARGET;down=(state.mouse_buttons&1u)!=0;}
   else{down=vk>=1&&vk<=254?se_native_sdl_vk_down(vk):0;if(down<0){fprintf(stderr,"original_GetKeyState unmapped_vk=0x%x\n",vk);return c->error=SE_TARGET;}}
   int toggled=se_native_sdl_vk_toggled(vk);if(toggled<0)toggled=0;
   queue.down[vk]=(uint8_t)!!down;queue.toggle[vk]=(uint8_t)!!toggled;}
  static unsigned logs;if(logs++<16)fprintf(stderr,"original_GetKeyState vk=0x%x queue_owner=%d typed_header=1\n",vk,owner);
  return se_get_key_state_import64(c,owner?&queue:NULL);
 }
 if(!child_dispatch_armed||c->execution_context!=&main_guest_turn||child_window_phase!=2||c->rip!=UINT64_C(0x140cdfa3a))return c->error=SE_TARGET;
 uint64_t pc=c->rip,key=se_winarg(c,0);int rc=se_dinput8_initial_caps(c,child_input);fprintf(stderr,"original_GetKeyState callsite=0x%llx key=0x%llx result=0x%llx status=%d initial_SDL_snapshot=1\n",(unsigned long long)pc,(unsigned long long)key,(unsigned long long)c->r[0],rc);return rc;
}
static int child_controller_inventory(void*context){int count=se_dinput8_controller_count(context);fprintf(stderr,"original_XInput_native_inventory joysticks=%d no_polling=1\n",count);
#if defined(__ANDROID__)
 if(count<0)count=0; /* headless Android ELF: no SDL joystick subsystem -> zero connected controllers (ERROR_DEVICE_NOT_CONNECTED) */
#endif
 return count;}
static int child_xinput_caps(SeCpu*c){
 SeExecutionTurn*caps_turn=c->execution_context;if(!child_dispatch_armed||!caps_turn||!caps_turn->held||!child_input){c->rip=UINT64_C(0x7001000c70);return c->error=SE_TARGET;}
 uint64_t pc=c->rip;uint32_t user=(uint32_t)se_winarg(c,0);(void)child_xinput_open();int rc=se_xinput_caps_connected_import(c,child_xinput_shm_caps,child_xinput_shared);static unsigned caps_logs;if(caps_logs++<16||rc)fprintf(stderr,"original_XInputGetCapabilities callsite=0x%llx user=%u result=%llu status=%d\n",(unsigned long long)pc,user,(unsigned long long)c->r[0],rc);return rc;
}
static int child_xinput_set_state(SeCpu*c){
 SeExecutionTurn*set_turn=c->execution_context;if(!child_dispatch_armed||!set_turn||!set_turn->held||!child_input){c->rip=UINT64_C(0x7001000c90);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,vibration=se_winarg(c,1);uint32_t user=(uint32_t)se_winarg(c,0);int rc=se_xinput_set_state_import(c,child_controller_inventory,child_input);static SeDrvLog64 drvlog_xinput_set_state;if(se64_hot_log_take64(&drvlog_xinput_set_state,rc)){fprintf(stderr,"original_XInputSetState callsite=0x%llx user=%u vibration=0x%llx result=%llu status=%d no_vibration_delivered=1\n",(unsigned long long)pc,user,(unsigned long long)vibration,(unsigned long long)c->r[0],rc);se64_log_tick64();}if(rc==SE_TARGET)c->rip=UINT64_C(0x7001000c90);return rc;
}
static int child_get_client_rect(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held||child_window_phase!=2){c->rip=UINT64_C(0x7001000a90);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,rect=se_winarg(c,1);int rc=se_get_client_rect_import(c,child_native_window.handle,child_native_window.native_window,child_headless_profile()?child_headless_client_size:se_native_sdl_client_size);
 SeCpu peek=*c;peek.error=0;static SeDrvLog64 drvlog_original_get_client_rect;if(se64_log_take64(&drvlog_original_get_client_rect,rc))fprintf(stderr,"original_GetClientRect callsite=0x%llx window=0x%llx right=%d bottom=%d result=%llu status=%d main=%d\n",(unsigned long long)pc,(unsigned long long)child_native_window.handle,rc?-1:(int)(int32_t)se_load(&peek,rect+8,4),rc?-1:(int)(int32_t)se_load(&peek,rect+12,4),(unsigned long long)c->r[0],rc,turn==&main_guest_turn);
 if(rc==SE_TARGET)c->rip=UINT64_C(0x7001000a90);return rc;
}
static int child_get_foreground_window(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held||child_window_phase!=2){c->rip=UINT64_C(0x70010009a0);return c->error=SE_TARGET;}
 uint64_t pc=c->rip;int rc=se_get_foreground_window_import(c,child_native_window.handle,child_native_window.native_window,child_win_focus);
 static SeDrvLog64 drvlog_foreground_window;if(se64_hot_log_take64(&drvlog_foreground_window,rc)){fprintf(stderr,"original_GetForegroundWindow callsite=0x%llx result=0x%llx status=%d main=%d own_or_NULL_profile=1\n",(unsigned long long)pc,(unsigned long long)c->r[0],rc,turn==&main_guest_turn);se64_log_tick64();}
 if(rc==SE_TARGET)c->rip=UINT64_C(0x70010009a0);return rc;
}
static int child_stat64i32(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001002210);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,pointer=se_winarg(c,0);char path[260]={0};if(c->error)return c->error;
 for(unsigned i=0;i<sizeof(path)-1;++i){path[i]=(char)se_load(c,pointer+i,1);if(c->error)return c->error;if(!path[i])break;}
 int rc=se_stat64i32_import(c,&platform_attributes);
 fprintf(stderr,"original__stat64i32 callsite=0x%llx path=%s main=%d result=%lld status=%d\n",(unsigned long long)pc,path,turn==&main_guest_turn,(long long)(int32_t)c->r[0],rc);
 if(rc==SE_TARGET)c->rip=UINT64_C(0x7001002210);return rc;
}
static int child_errno_crt(SeCpu*c,SeCrt*out);
static int child_access(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x70010021b0);return c->error=SE_TARGET;}
 SeCrt local;if(child_errno_crt(c,&local))return c->error;
 uint64_t pc=c->rip,pointer=se_winarg(c,0),mode=se_winarg(c,1);char path[260]={0};if(c->error)return c->error;
 for(unsigned i=0;i<sizeof(path)-1;++i){SeCpu probe=*c;probe.error=0;char ch=(char)se_load(&probe,pointer+i,1);if(probe.error||!ch)break;path[i]=ch;}
 /* Same mapping as post-prefix GetFileAttributesA: LocalAppData/Documents, Game, WritableData overlay retry. */
 SeFolder64 access_mappings[3]={folder_mappings[0],folder_mappings[1],platform_mapping};SeFolders64 access_folders={access_mappings,3,SE_FOLDER_ASCII_CASEFOLD};SeFileAttributes64 access_state={&access_folders,platform_attributes.guest_cwd};
 SeCpu first=*c;uint32_t old_errno=(uint32_t)se_load(c,local.base+CRT_ERRNO,4);if(c->error)return c->error;
 int rc=se_access_import64(c,&access_state,&local);unsigned overlay=0;
 if(!rc&&(int32_t)c->r[0]==-1&&(c->last_error==2||c->last_error==3)){
  SeCpu primary=*c;uint32_t miss_errno=(uint32_t)se_load(c,local.base+CRT_ERRNO,4);*c=first;se_store(c,local.base+CRT_ERRNO,old_errno,4);se_win_error(c,first.last_error);
  SeFolder64 data_mapping={0,"Z:\\SE64\\Game\\Data","./WritableData"};SeFolders64 data_folders={&data_mapping,1,SE_FOLDER_ASCII_CASEFOLD};SeFileAttributes64 data_state={&data_folders,platform_attributes.guest_cwd};
  int second=se_access_import64(c,&data_state,&local);if(!second&&(int32_t)c->r[0]==0)overlay=1;else{*c=primary;se_store(c,local.base+CRT_ERRNO,miss_errno,4);}}
 fprintf(stderr,"original__access callsite=0x%llx path=%s mode=%u main=%d result=%d LastError=%u status=%d writable_data_overlay=%u\n",(unsigned long long)pc,path,(unsigned)mode,turn==&main_guest_turn,(int)(int32_t)c->r[0],c->last_error,rc,overlay);
 if(rc==SE_TARGET)c->rip=UINT64_C(0x70010021b0);return rc;
}
static SeFind64 child_find;static int child_find_ready;
static int child_find_call(SeCpu*c,uint64_t thunk,int kind){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held||!native_files_ready){c->rip=thunk;return c->error=SE_TARGET;}
 if(!child_find_ready){ /* LocalAppData/Documents (per-run) plus the read-only file roots, like GetFileAttributesA */
  static SeFolder64 find_mappings[10];static SeFolders64 find_folders;size_t n=0;find_mappings[n++]=folder_mappings[0];find_mappings[n++]=folder_mappings[1];
  for(size_t i=0;i<native_files.folders->count&&n<10;++i)find_mappings[n++]=native_files.folders->folders[i];
  if(n<2+native_files.folders->count)return c->error=SE_TARGET;
  find_folders=(SeFolders64){find_mappings,n,native_files.folders->flags|SE_FOLDER_ASCII_CASEFOLD|SE_FOLDER_LONGEST_PREFIX};
  if(se_find64_setup(&child_find,&find_folders,platform_attributes.guest_cwd))return c->error=SE_TARGET;child_find_ready=1;}
 uint64_t pc=c->rip,a0=se_winarg(c,0),a1=se_winarg(c,1);char pattern[260]={0};
 if(kind==0)for(unsigned i=0;i<259;++i){SeCpu probe=*c;probe.error=0;char ch=(char)se_load(&probe,a0+i,1);if(probe.error||!ch)break;pattern[i]=ch;}
 int rc=kind==0?se_find_first_file_a_import(c,&child_find):kind==1?se_find_next_file_a_import(c,&child_find):se_find_close_import(c,&child_find);
 static unsigned logged;if(logged++<64||rc){char name[64]={0};if(!rc&&kind<2&&c->r[0]&&c->r[0]!=UINT64_MAX)for(unsigned i=0;i<63;++i){SeCpu probe=*c;probe.error=0;char ch=(char)se_load(&probe,a1+44+i,1);if(probe.error||!ch)break;name[i]=ch;}
  fprintf(stderr,"original_%s callsite=0x%llx arg0=0x%llx pattern=%s result=0x%llx LastError=%u status=%d first_name=%s readonly_mapping_profile=1\n",kind==0?"FindFirstFileA":kind==1?"FindNextFileA":"FindClose",(unsigned long long)pc,(unsigned long long)a0,pattern,(unsigned long long)c->r[0],c->last_error,rc,name);}
 if(rc==SE_TARGET)c->rip=thunk;return rc;
}
static int child_create_thread(SeCpu*c){
 /* Post-prefix: a guest thread may create threads; the caller's own held turn
  * owns the serialized process state. Prefix/main path unchanged. */
 SeExecutionTurn*turn=child_dispatch_armed&&c->execution_context?c->execution_context:&main_guest_turn;
 uint64_t pc=c->rip,stack=se_winarg(c,1),start=se_winarg(c,2);int rc=se_guest_thread_create_import(c,turn,&guest_threads);
 if(turn!=&main_guest_turn)fprintf(stderr,"original_CreateThread_from_child callsite=0x%llx stack=0x%llx start=0x%llx result=0x%llx status=%d LastError=%u\n",(unsigned long long)pc,(unsigned long long)stack,(unsigned long long)start,(unsigned long long)c->r[0],rc,c->last_error);
 return rc;
}
static SeMsvcp64 child_msvcp;static int child_msvcp_ready;
/* Guest MSVCP140 (no DLL shipped): typed exports + own vftables, lazily mapped
 * into the shared process space on first use. Unimplemented targets fall
 * through to the existing explicit stop. */
static int child_msvcp_call(SeCpu*c,uint64_t target,int*handled){
 *handled=0;SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held||!main_guest_turn.space)return 0;
 if(!child_msvcp_ready){if(se_msvcp64_setup(c,&child_msvcp,main_guest_turn.space,&crt))return c->error;child_msvcp_ready=1;se_execution_refresh(c,turn);}
 uint64_t pc=c->rip,a0=c->r[1],a1=c->r[2];int rc=se_msvcp64_dispatch(c,&child_msvcp,target,handled);static unsigned logs;
 if(*handled&&(logs++<48||rc))fprintf(stderr,"original_MSVCP140 target=0x%llx callsite=0x%llx rcx=0x%llx rdx=0x%llx result=0x%llx status=%d typed_msstl_profile=1\n",(unsigned long long)target,(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)a1,(unsigned long long)c->r[0],rc);
 return rc;
}
static int child_dispatch_message(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held||turn!=&main_guest_turn||!child_queue.hwnd){c->rip=UINT64_C(0x7001000890);return c->error=SE_TARGET;}
 uint64_t msg=c->r[1];if(!msg)return c->error=SE_TARGET;uint64_t hwnd=se_load(c,msg,8);uint32_t message=(uint32_t)se_load(c,msg+8,4);uint64_t wparam=se_load(c,msg+16,8),lparam=se_load(c,msg+24,8);if(c->error)return c->error;
 if(hwnd!=child_queue.hwnd||message!=0x0f)return c->error=SE_TARGET; /* only the synthesized WM_PAINT exists in this profile */
 uint64_t result=0;fprintf(stderr,"original_window_callback begin procedure=0x%llx hwnd=0x%llx message=0xf dispatch=1\n",(unsigned long long)child_window_class->procedure,(unsigned long long)hwnd);
 int rc=se_window_message64(c,child_window_class->procedure,hwnd,0x0f,wparam,lparam,&result);if(rc)return rc;
 fprintf(stderr,"original_window_callback done message=0xf result=0x%llx paint_pending=%d\n",(unsigned long long)result,child_queue.paint_pending);
 return se_crt_return(c,result);
}
static int child_translate_message(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held||turn!=&main_guest_turn){c->rip=UINT64_C(0x70010008e0);return c->error=SE_TARGET;}
 int rc=se_translate_message_main_import(c);if(rc==SE_TARGET)c->rip=UINT64_C(0x70010008e0);return rc;
}
static int child_peek_message(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x70010008a0);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,window=se_winarg(c,1),remove=se_winarg(c,4);int main_thread=turn==&main_guest_turn;
 if(main_thread&&child_queue.hwnd){child_queue.pending_input=child_headless_profile()?child_headless_no_input:se_native_sdl_pending_input;child_queue.cursor=child_headless_profile()?child_headless_cursor:se_native_sdl_cursor_position;child_queue.tick=se_posix_tickcount32;
  int paint=child_queue.paint_pending;uint32_t msg_min=(uint32_t)c->r[8],msg_max=(uint32_t)c->r[9];int rc=se_peek_message_main_import(c,&child_queue);static unsigned logged;
  if(logged++<16||rc){int input=-1;(child_headless_profile()?child_headless_no_input:se_native_sdl_pending_input)(&input);fprintf(stderr,"original_PeekMessageA callsite=0x%llx window=0x%llx min=0x%x max=0x%x remove=0x%llx main=1 result=%llu status=%d paint_pending=%d queued_input=%d main_queue_profile=1\n",(unsigned long long)pc,(unsigned long long)window,(unsigned)msg_min,(unsigned)msg_max,(unsigned long long)remove,(unsigned long long)c->r[0],rc,paint,input);}
  if(rc==SE_TARGET)c->rip=UINT64_C(0x70010008a0);return rc;}
 int rc=se_peek_message_windowless_import(c,main_thread);
 fprintf(stderr,"original_PeekMessageA callsite=0x%llx window=0x%llx remove=0x%llx main=%d result=%llu status=%d windowless_empty_queue_profile=1\n",(unsigned long long)pc,(unsigned long long)window,(unsigned long long)remove,main_thread,(unsigned long long)c->r[0],rc);
 if(rc==SE_TARGET)c->rip=UINT64_C(0x70010008a0);return rc;
}
static SeBink64 child_bink;static int child_bink_ready;
static uint8_t child_bink_handle_bytes[SE_BINK_HANDLE_BYTES] __attribute__((aligned(16)));
static SeBinkMovie64 child_bink_movie;
static int child_bink_call(SeCpu*c,uint64_t thunk){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held||((thunk==UINT64_C(0x7001000f00)||thunk==UINT64_C(0x7001000ef0))&&turn!=&main_guest_turn)){c->rip=thunk;return c->error=SE_TARGET;}
 if(!child_bink_ready){
  if(turn!=&main_guest_turn){c->rip=thunk;return c->error=SE_TARGET;}
  if(se_heap_map(c,&heap,UINT64_C(0x7d70000000),sizeof(child_bink_handle_bytes),child_bink_handle_bytes,0))return c->error;
  se_bink_init(&child_bink,UINT64_C(0x7001000ef0));child_bink_movie=(SeBinkMovie64){.handle=UINT64_C(0x7d70000000),.bytes=child_bink_handle_bytes};child_bink_ready=1;
 }
 uint64_t pc=c->rip,a0=se_winarg(c,0),a1=se_winarg(c,1);int rc;const char*name;
 switch(thunk){
 case UINT64_C(0x7001000f00):name="BinkSetSoundSystem";rc=se_bink_set_sound_system_import(c,&child_bink);break;
 case UINT64_C(0x7001000ef0):name="BinkOpenDirectSound";rc=se_bink_open_direct_sound_import(c,&child_bink);break;
 case UINT64_C(0x7001000ec0):name="BinkOpen";rc=se_bink_open_import(c,&child_bink_movie,platform_attributes.folders,platform_attributes.guest_cwd);break;
 case UINT64_C(0x7001000f30):name="BinkWait";rc=se_bink_wait_import(c,&child_bink_movie,se_bink_now_ms());break;
 case UINT64_C(0x7001000eb0):name="BinkDoFrame";rc=se_bink_do_frame_import(c,&child_bink_movie);break;
 case UINT64_C(0x7001000f10):name="BinkCopyToBufferRect";rc=se_bink_copy_rect_import(c,&child_bink_movie);break;
 case UINT64_C(0x7001000ed0):name="BinkNextFrame";rc=se_bink_next_frame_import(c,&child_bink_movie);break;
 case UINT64_C(0x7001000ee0):name="BinkPause";rc=se_bink_pause_import(c,&child_bink_movie);break;
 case UINT64_C(0x7001000f20):name="BinkClose";rc=se_bink_close_import(c,&child_bink_movie);break;
 default:c->rip=thunk;return c->error=SE_TARGET;
 }
 /* Per-frame calls log only the first frames and every 32nd to keep logs bounded. */
 int quiet=(thunk==UINT64_C(0x7001000f30)||thunk==UINT64_C(0x7001000eb0)||thunk==UINT64_C(0x7001000f10)||thunk==UINT64_C(0x7001000ed0))&&rc==SE_OK&&child_bink_movie.shown>2&&(child_bink_movie.shown&31);
 if(!quiet)fprintf(stderr,"original_bink2w64 %s callsite=0x%llx arg0=0x%llx arg1=0x%llx result=0x%llx status=%d last_error=%u shown=%u decoded=%u copies=%u main=%d dsound_absent_profile=1 native_bink1=1\n",name,(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)a1,(unsigned long long)c->r[0],rc,c->last_error,child_bink_movie.shown,child_bink_movie.frames_decoded,child_bink_movie.copies,turn==&main_guest_turn);
 if(rc==SE_TARGET)c->rip=thunk;return rc;
}
static int child_input_call(SeCpu*c,uint64_t target){
 if(target==UINT64_C(0x70080010b0)){
  SeCpu peek=*c;uint64_t format=se_winarg(&peek,1),objects=se_load(&peek,format+24,8);fprintf(stderr,"original_keyboard_format address=0x%llx",(unsigned long long)format);
  for(unsigned i=0;i<5;++i)fprintf(stderr," dword%u=%llu",i,(unsigned long long)se_load(&peek,format+4*i,4));fprintf(stderr," objects=0x%llx",(unsigned long long)objects);
  for(unsigned i=0,n=se_load(&peek,format+16,4)==11?11:3;i<n;++i)fprintf(stderr," key%u_guid=0x%llx key%u_offset=%llu key%u_type=0x%llx key%u_flags=0x%llx",i,(unsigned long long)se_load(&peek,objects+24*i,8),i,(unsigned long long)se_load(&peek,objects+24*i+8,4),i,(unsigned long long)se_load(&peek,objects+24*i+12,4),i,(unsigned long long)se_load(&peek,objects+24*i+16,4));fprintf(stderr," observer_status=%d\n",peek.error);
 }
 uint64_t pc=c->rip;int rc=se_dinput8_dispatch(c,child_input,target);static SeDrvLog64 drvlog_original_dinput8;if(se64_log_take64(&drvlog_original_dinput8,rc))fprintf(stderr,"original_DInput8_call target=0x%llx callsite=0x%llx this=0x%llx arg1=0x%llx arg2=0x%llx result=0x%llx status=%d\n",(unsigned long long)target,(unsigned long long)pc,(unsigned long long)c->r[1],(unsigned long long)c->r[2],(unsigned long long)c->r[8],(unsigned long long)c->r[0],rc);if(rc==SE_TARGET)c->rip=target;return rc;
}
'''
    source='#include "input/dinput8_api.h"\n'+source
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',input_shim+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    # Typed guest IStream over GMEM_MOVEABLE HGLOBALs (istream_hglobal64.h, agent/se64-vb-istream):
    # process-wide registry + guest COM cells, lazily mapped into the shared main space on
    # first armed use (same pattern as child_msvcp). Unarmed dispatch keeps the previous
    # explicit stops byte-for-byte; HRESULTs never touch LastError. The 0x7f44000000 token
    # band is an opaque HGLOBAL base: never a mapped guest pointer, no Global* import is
    # routed to this registry yet, and the only original callers pass hGlobal=NULL.
    istream_shim=r'''static SeGlobalMemory64 child_gmem;static SeIstreamState64 child_istreams;static int child_istreams_ready;
static int child_istream_setup(SeCpu*c,SeExecutionTurn*turn){
 if(!se_gmem_setup64(&child_gmem,main_guest_turn.space,UINT64_C(0x7f44000000)))return c->error=SE_TARGET;
 if(se_istream_setup64(c,&child_istreams,main_guest_turn.space,&child_gmem))return c->error;
 child_istreams_ready=1;se_execution_refresh(c,turn);return c->error;
}
static int child_istream_create(SeCpu*c){
 if(!child_dispatch_armed)return c->error=SE_TARGET; /* unarmed: previous explicit stop, registers/rip untouched */
 SeExecutionTurn*turn=c->execution_context;
 if(!turn||!turn->held||!main_guest_turn.space)return se_create_stream_on_hglobal_import(c); /* no serialized turn: declared stop */
 if(!child_istreams_ready&&child_istream_setup(c,turn))return c->error;
 uint64_t pc=c->rip,hglobal=se_winarg(c,0),fdelete=se_winarg(c,1),ppstm=se_winarg(c,2);if(c->error)return c->error;
 int rc=se_create_stream_on_hglobal_import64(c,&child_istreams);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_CreateStreamOnHGlobal callsite=0x%llx hglobal=0x%llx fdeleteonrelease=0x%llx ppstm=0x%llx result=0x%llx status=%d LastError=%u istream_profile=1\n",(unsigned long long)pc,(unsigned long long)hglobal,(unsigned long long)fdelete,(unsigned long long)ppstm,(unsigned long long)c->r[0],rc,c->last_error);
 if(rc&&c->rip==pc)c->rip=UINT64_C(0x7001000c10);
 return rc;
}
static int child_istream_call(SeCpu*c,uint64_t target){
 if(!se_istream_is_thunk64(target)){c->rip=target;return c->error=SE_TARGET;} /* gate mismatch keeps the switch-default stop */
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held||!main_guest_turn.space){c->rip=target;return c->error=SE_TARGET;} /* unarmed band: previous default stop */
 if(!child_istreams_ready&&child_istream_setup(c,turn))return c->error;
 uint64_t pc=c->rip,self=c->r[1];int rc=se_istream_dispatch64(c,&child_istreams,target);static unsigned logs;
 if(logs++<48||rc)fprintf(stderr,"original_IStream target=0x%llx callsite=0x%llx this=0x%llx result=0x%llx status=%d LastError=%u istream_profile=1\n",(unsigned long long)target,(unsigned long long)pc,(unsigned long long)self,(unsigned long long)c->r[0],rc,c->last_error);
 return rc;
}
'''
    source=replace_once(source,'static int fixture_file_call(SeCpu*c,unsigned operation){',istream_shim+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source=replace_once(source,'switch(target){','if(target>=UINT64_C(0x7008000000)&&target<UINT64_C(0x7008001200))return child_input_call(c,target);\nif((target>=UINT64_C(0x7001001000)&&target<UINT64_C(0x7001001640))||(target>=SE_MSVCP64_VTHUNK&&target<SE_MSVCP64_VTHUNK+UINT64_C(0x100000))){int msvcp_handled=0;int msvcp_rc=child_msvcp_call(c,target,&msvcp_handled);if(msvcp_handled||msvcp_rc)return msvcp_rc;}\nswitch(target){\ncase UINT64_C(0x7001000c70):return child_xinput_caps(c);\ncase UINT64_C(0x7001000c90):return child_xinput_set_state(c);\ncase UINT64_C(0x7001000f00):return child_bink_call(c,UINT64_C(0x7001000f00));\ncase UINT64_C(0x70010008a0):return child_peek_message(c);\ncase UINT64_C(0x7001000890):return child_dispatch_message(c);\ncase UINT64_C(0x70010003a0):return child_find_call(c,target,0);\ncase UINT64_C(0x7001000130):return child_find_call(c,target,1);\ncase UINT64_C(0x70010003f0):return child_find_call(c,target,2);\ncase UINT64_C(0x70010008e0):return child_translate_message(c);\ncase UINT64_C(0x7001002210):return child_stat64i32(c);\ncase UINT64_C(0x7001000a90):return child_get_client_rect(c);\ncase UINT64_C(0x70010009a0):return child_get_foreground_window(c);\ncase UINT64_C(0x7001000ef0):return child_bink_call(c,UINT64_C(0x7001000ef0));\ncase UINT64_C(0x7001000ec0):return child_bink_call(c,UINT64_C(0x7001000ec0));\ncase UINT64_C(0x7001000f30):return child_bink_call(c,UINT64_C(0x7001000f30));\ncase UINT64_C(0x7001000eb0):return child_bink_call(c,UINT64_C(0x7001000eb0));\ncase UINT64_C(0x7001000f10):return child_bink_call(c,UINT64_C(0x7001000f10));\ncase UINT64_C(0x7001000ed0):return child_bink_call(c,UINT64_C(0x7001000ed0));\ncase UINT64_C(0x7001000ee0):return child_bink_call(c,UINT64_C(0x7001000ee0));\ncase UINT64_C(0x7001000f20):return child_bink_call(c,UINT64_C(0x7001000f20));\ncase UINT64_C(0x7001000ca0):return child_create_input(c);\ncase UINT64_C(0x7001000ad0):return child_initial_caps(c);')
    graphics_frontier = r'''static SeD3D11GuestProvider*child_d3d11;static uint8_t child_d3d11_memory[SE_D3D11_GUEST_MEMORY_BYTES];
static int child_d3d11_map_check(SeCpu*c,void*context,uint64_t guest,uint64_t bytes){
 /* SE64_D3D11_PERMANENT_WINDOWS / SE64_LANE_D3D11_MAP (d3d11_lane_map64.h): entries stay in the table, size 0 = unmapped. */
 if(se_d3d11_pw_enabled64()){if(context!=&main_guest_turn)return c?(c->error=SE_TARGET):SE_TARGET;return se_d3d11_pw_check64(c,context,guest,bytes);}
 /* Any held guest turn sharing the process space may map (turns are serialized). */
 SeExecutionTurn*owner=context,*t=c?c->execution_context:NULL;
 if(!c||owner!=&main_guest_turn||!t||!t->held||!t->space||t->space!=owner->space)return c?(c->error=SE_TARGET):SE_TARGET;
 if(guest<SE_D3D11_GUEST_MAP_BASE||(guest-SE_D3D11_GUEST_MAP_BASE)%SE_D3D11_GUEST_MAP_MAX_BYTES||(guest-SE_D3D11_GUEST_MAP_BASE)/SE_D3D11_GUEST_MAP_MAX_BYTES>=SE_D3D11_GUEST_MAP_WINDOWS||!bytes||bytes>SE_D3D11_GUEST_MAP_MAX_BYTES||guest>UINT64_MAX-bytes)return c->error=SE_MEMORY;
 SeHeap*h=t->space;if(h->count>=SE_HEAP_REGIONS)return c->error=SE_MEMORY;
 for(size_t i=0;i<h->count;++i){SeRegion*r=&h->regions[i];if(r->base>UINT64_MAX-r->size||(guest<r->base+r->size&&r->base<guest+bytes))return c->error=SE_MEMORY;}
 return SE_OK;
}
static int child_d3d11_map_publish(SeCpu*c,void*context,uint64_t guest,uint8_t*native,uint64_t bytes){
 if(se_d3d11_pw_enabled64()){if(context!=&main_guest_turn)return c?(c->error=SE_TARGET):SE_TARGET;
  int pw_rc=se_d3d11_pw_publish64(c,context,guest,native,bytes);
  static unsigned pw_logs;if(c&&(pw_logs++<64||pw_rc)&&!se_d3d11_lane_active64)fprintf(stderr,"original_D3D11_Map_publish guest=0x%llx bytes=%llu rip=0x%llx permanent_window=1 rc=%d\n",(unsigned long long)guest,(unsigned long long)bytes,(unsigned long long)c->rip,pw_rc);
  return pw_rc;}
 int rc=child_d3d11_map_check(c,context,guest,bytes);if(rc)return rc;if(!native)return c->error=SE_MEMORY;
 SeExecutionTurn*t=c->execution_context;rc=se_heap_map(c,t->space,guest,bytes,native,0);if(!rc)se_execution_refresh(c,t);
 static unsigned publish_logs;if(publish_logs++<64||rc)fprintf(stderr,"original_D3D11_Map_publish guest=0x%llx bytes=%llu rip=0x%llx tid=%llu rc=%d regions=%zu\n",(unsigned long long)guest,(unsigned long long)bytes,(unsigned long long)c->rip,(unsigned long long)(c->gs_base?se_load(c,c->gs_base+0x48,8):0),rc,t->space->count);return rc;
}
static int child_d3d11_map_revoke(SeCpu*c,void*context,uint64_t guest,uint8_t*native,uint64_t bytes){
 if(se_d3d11_pw_enabled64()){if(context!=&main_guest_turn)return c?(c->error=SE_TARGET):SE_TARGET;return se_d3d11_pw_revoke64(c,context,guest,native,bytes);}
 SeExecutionTurn*owner=context,*t=c?c->execution_context:owner;
 if(owner!=&main_guest_turn||!t||!t->space||t->space!=owner->space||(c&&!t->held))return c?(c->error=SE_TARGET):SE_TARGET;
 SeHeap*h=t->space;
 static unsigned revoke_logs;if(c&&revoke_logs++<64)fprintf(stderr,"original_D3D11_Unmap_revoke guest=0x%llx bytes=%llu rip=0x%llx tid=%llu\n",(unsigned long long)guest,(unsigned long long)bytes,(unsigned long long)c->rip,(unsigned long long)(c->gs_base?se_load(c,c->gs_base+0x48,8):0));
 /* R21 root 2026-11-16 (Odin arms O6..O9): the turn does NOT exclude turn-free readers (parallel NT direct imports
  * scan the live registry under the regions rdlock, tfrace1 view law) - this swap-remove must hold the wrlock like
  * every other registry writer, or a concurrent scan misses the region moved from the end (valid address SE_MEMORY). */
 pthread_rwlock_wrlock(&h->regions_gate);
 for(size_t i=h->base_count;i<h->count;++i){SeRegion*r=&h->regions[i];
  if(r->base==guest&&r->size==bytes&&r->data==native&&!h->owned[i]){
   --h->count;h->regions[i]=h->regions[h->count];h->owned[i]=h->owned[h->count];h->regions[h->count]=(SeRegion){0};h->owned[h->count]=0;se_regions_unlock64(&h->regions_gate);if(c)se_execution_refresh(c,t);return SE_OK;
  }
 }
 se_regions_unlock64(&h->regions_gate);
 return c?(c->error=SE_TARGET):SE_TARGET;
}
static struct{uint64_t resource,guest,bytes;}child_observed_mappings[SE_D3D11_GUEST_MAP_WINDOWS];
static int child_observed_find(uint64_t resource){for(unsigned k=0;k<SE_D3D11_GUEST_MAP_WINDOWS;++k)if(child_observed_mappings[k].resource==resource)return (int)k;return -1;}
static int child_device_swapchain_frontier(SeCpu*c){
 if(child_dispatch_armed&&c->execution_context==&main_guest_turn&&main_guest_turn.held){
  uint64_t args[12];for(unsigned i=0;i<12;++i)args[i]=se_winarg(c,i);if(c->error)return c->error;
  fprintf(stderr,"original_D3D11CreateDeviceAndSwapChain");for(unsigned i=0;i<12;++i)fprintf(stderr," arg%u=0x%llx",i,(unsigned long long)args[i]);fputc('\n',stderr);
  if(args[4]&&(uint32_t)args[5]<=16){fprintf(stderr,"original_D3D11_feature_levels count=%u",(uint32_t)args[5]);for(unsigned i=0;i<(uint32_t)args[5];++i)fprintf(stderr," level%u=0x%x",i,(uint32_t)se_load(c,args[4]+4*i,4));fputc('\n',stderr);if(c->error)return c->error;}
  if(args[7]){if(!se_ptr(c,args[7],72,0))return c->error;fprintf(stderr,"original_DXGI_SWAP_CHAIN_DESC");for(unsigned i=0;i<72;i+=4)fprintf(stderr," dword%u=0x%x",i,(uint32_t)se_load(c,args[7]+i,4));fputc('\n',stderr);}
  if(getenv("SE64_NATIVE_D3D11")&&child_dxgi&&child_window_phase==2){
   void*adapter=se_dxgi_adapter_native(c,child_dxgi,args[0]);if(c->error||!adapter)return c->error?c->error:SE_TARGET;
   if(!child_d3d11){
    if(se_heap_map(c,&heap,UINT64_C(0x7d20000000),sizeof(child_d3d11_memory),child_d3d11_memory,0))return c->error;
    child_d3d11=se_d3d11_provider_new(UINT64_C(0x7d20000000));if(!child_d3d11)return c->error=SE_MEMORY;
    if(se_d3d11_provider_initialize(c,child_d3d11))return c->error;
    SeD3D11GuestMapping mapping={&main_guest_turn,child_d3d11_map_check,child_d3d11_map_publish,child_d3d11_map_revoke};
    if(se_d3d11_provider_set_mapping(child_d3d11,&mapping))return c->error=SE_TARGET;
   }
   int rc=se_d3d11_create_swapchain_import(c,child_d3d11,adapter,args[0],child_native_window.native_window,child_native_window.handle);
   fprintf(stderr,"original_D3D11_swapchain_result HRESULT=0x%llx status=%d real_native=1\n",(unsigned long long)c->r[0],rc);return rc;
  }
 }
 c->rip=UINT64_C(0x7001002420);return c->error=SE_TARGET;
}
static void child_private_original_capture(const char*name,const uint8_t*data,size_t bytes){
 int fd=open(name,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0600);if(fd<0)_exit(13);
 ssize_t wrote=write(fd,data,bytes);int closed=close(fd);if(wrote!=(ssize_t)bytes||closed)_exit(13);
}
static void child_capture_original_input_layout(SeCpu*c,uint64_t pc,const uint64_t args[4]){
 if(!getenv("SE64_CAPTURE_ORIGINAL_SHADERS"))return;
 SeCpu peek=*c;peek.error=0;
 uint64_t length=se_winarg(&peek,4),output=se_winarg(&peek,5),ret=se_load(&peek,c->r[4],8);uint32_t count=(uint32_t)args[2];
 fprintf(stderr,"original_input_layout_args callsite=0x%llx table=0x%llx count=%u signature=0x%llx length=%llu output=0x%llx return=0x%llx observer_error=%d\n",(unsigned long long)pc,(unsigned long long)args[1],count,(unsigned long long)args[3],(unsigned long long)length,(unsigned long long)output,(unsigned long long)ret,peek.error);
 if(peek.error||!count||count>32||!length||length>(UINT64_C(1)<<20))return;
 const uint8_t*table=se_ptr(&peek,args[1],(uint64_t)count*32,0),*signature=se_ptr(&peek,args[3],length,0);char names[32][129];unsigned sizes[32];
 if(peek.error)return;
 for(unsigned i=0;i<count&&!peek.error;++i){uint64_t name=se_load(&peek,args[1]+(uint64_t)i*32,8);sizes[i]=0;
  for(unsigned j=0;j<129;++j){if(name>UINT64_MAX-j){peek.error=SE_MEMORY;break;}names[i][j]=(char)se_load(&peek,name+j,1);if(peek.error)break;if(!names[i][j]){sizes[i]=j+1;break;}}
  if(!sizes[i]){fprintf(stderr,"original_input_layout_capture_error element=%u observer_error=%d unterminated_or_unmapped=1\n",i,peek.error);return;}
 }
 if(peek.error)return;
 static unsigned captures;unsigned index=captures++;if(index>=32)return;
 char name[96];snprintf(name,sizeof(name),"original-input-layout-%u-elements.bin",index);child_private_original_capture(name,table,(size_t)count*32);
 snprintf(name,sizeof(name),"original-input-layout-%u-signature.dxbc",index);child_private_original_capture(name,signature,(size_t)length);
 for(unsigned i=0;i<count;++i){snprintf(name,sizeof(name),"original-input-layout-%u-semantic-%u.bin",index,i);child_private_original_capture(name,(const uint8_t*)names[i],sizes[i]);}
 fprintf(stderr,"original_input_layout_capture index=%u elements=%u signature_bytes=%llu read_only_clone=1 private_original_bytes=1\n",index,count,(unsigned long long)length);
}
static void child_capture_original_bc1(SeCpu*c,uint64_t description,uint64_t initial){
 if(!getenv("SE64_CAPTURE_INITIAL_TEXTURES")||!initial)return;
 SeCpu peek=*c;peek.error=0;uint32_t d[11];for(unsigned i=0;i<11;++i)d[i]=(uint32_t)se_load(&peek,description+4*i,4);
 const uint32_t observed[11]={512,512,9,1,71,1,0,0,8,0,0};
 if(peek.error||memcmp(d,observed,sizeof(d)))return;
 const uint8_t*desc=se_ptr(&peek,description,44,0),*table=se_ptr(&peek,initial,9*16,0),*payloads[9];
 uint64_t addresses[9],spans[9];uint32_t pitches[9],slices[9],rows[9],rowbytes[9];
 for(unsigned i=0;i<9&&!peek.error;++i){
  uint32_t width=d[0]>>i,height=d[1]>>i;if(!width)width=1;if(!height)height=1;
  addresses[i]=se_load(&peek,initial+16*i,8);pitches[i]=(uint32_t)se_load(&peek,initial+16*i+8,4);slices[i]=(uint32_t)se_load(&peek,initial+16*i+12,4);
  rows[i]=(height+3)/4;rowbytes[i]=((width+3)/4)*8;
  if(pitches[i]<rowbytes[i]){peek.error=SE_TARGET;break;}
  spans[i]=(uint64_t)(rows[i]-1)*pitches[i]+rowbytes[i];
  if(spans[i]>(UINT64_C(1)<<20)){peek.error=SE_TARGET;break;}
  payloads[i]=se_ptr(&peek,addresses[i],(size_t)spans[i],0);
 }
 if(peek.error||!desc||!table){fprintf(stderr,"original_BC1_capture_error observer_error=%d guest_state_unchanged=1\n",peek.error);return;}
 static unsigned captures;unsigned index=captures++;if(index>=64)return;char name[96];
 snprintf(name,sizeof(name),"original-bc1-%u.desc",index);child_private_original_capture(name,desc,44);
 snprintf(name,sizeof(name),"original-bc1-%u.subresources",index);child_private_original_capture(name,table,9*16);
 for(unsigned i=0;i<9;++i){
  snprintf(name,sizeof(name),"original-bc1-%u-mip%u.bin",index,i);child_private_original_capture(name,payloads[i],(size_t)spans[i]);
  fprintf(stderr,"original_BC1_capture index=%u mip=%u source=0x%llx row_pitch=%u slice_pitch=%u logical_rows=%u logical_row_bytes=%u span=%llu capture=%s observer_only=1\n",index,i,(unsigned long long)addresses[i],pitches[i],slices[i],rows[i],rowbytes[i],(unsigned long long)spans[i],name);
 }
}
static int child_compare_original_bc1(SeCpu*c,uint64_t description,uint64_t initial,uint64_t output,uint64_t pc){
 SeCpu peek=*c;peek.error=0;uint32_t d[11];for(unsigned i=0;i<11;++i)d[i]=(uint32_t)se_load(&peek,description+4*i,4);
 if(peek.error)return c->error=SE_TARGET;
 unsigned block=0;switch(d[4]){case 71:case 72:case 80:case 81:block=8;break;case 74:case 75:case 77:case 78:case 83:case 84:case 95:case 96:case 98:case 99:block=16;break;default:return SE_OK;}
 if(!d[0]||!d[1]||!d[2]||d[2]>15||d[3]!=1)return c->error=SE_TARGET;
 uint64_t texture=se_load(&peek,output,8);uint8_t*expected[15]={0};uint32_t counts[15]={0};uint64_t total=0;int result=SE_OK;
 // Own all logical rows before any native staging probe can allocate or run.
 for(unsigned mip=0;mip<d[2]&&!peek.error;++mip){
  uint64_t width=d[0]>>mip,height=d[1]>>mip;if(!width)width=1;if(!height)height=1;
  uint64_t rowbytes=((width+3)/4)*block,rows=(height+3)/4,source=se_load(&peek,initial+16*mip,8);
  uint32_t pitch=(uint32_t)se_load(&peek,initial+16*mip+8,4);uint64_t span=(rows-1)*pitch+rowbytes,bytes=rows*rowbytes;
  if(peek.error||!source||pitch<rowbytes||span>(UINT64_C(64)<<20)||bytes>(UINT64_C(64)<<20)||total>(UINT64_C(64)<<20)-bytes||source>UINT64_MAX-span){peek.error=SE_TARGET;break;}
  total+=bytes;counts[mip]=(uint32_t)bytes;expected[mip]=malloc((size_t)bytes);if(!expected[mip]){peek.error=SE_MEMORY;break;}
  for(uint64_t row=0;row<rows;++row){const uint8_t*from=se_ptr(&peek,source+row*pitch,(size_t)rowbytes,0);if(!from)break;memcpy(expected[mip]+row*rowbytes,from,(size_t)rowbytes);}
 }
 if(peek.error)result=peek.error;
 else for(unsigned mip=0;mip<d[2];++mip){
  SeCpu probe=*c;probe.error=0;int equal=se_d3d11_probe_texture2d_bc1_mip_bytes(&probe,child_d3d11,texture,mip,expected[mip],counts[mip]);
  static unsigned compare_logs;if(compare_logs++<64||!equal||probe.error)fprintf(stderr,"original_BC_GPU_compare callsite=0x%llx format=%u mip=%u bytes=%u equal=%d observer_error=%d\n",(unsigned long long)pc,d[4],mip,counts[mip],equal,probe.error);
  if(!equal||probe.error){result=SE_TARGET;break;}
 }
 for(unsigned mip=0;mip<15;++mip)free(expected[mip]);return result?(c->error=result):SE_OK;
}
static int child_d3d11_call(SeCpu*c,uint64_t target){
 SeExecutionTurn*d3d11_turn=c->execution_context;
 if(!child_d3d11||!d3d11_turn||!d3d11_turn->held||d3d11_turn->space!=main_guest_turn.space)return c->error=SE_TARGET;
 if(d3d11_turn!=&main_guest_turn){static unsigned non_main_calls;if(++non_main_calls<=64)fprintf(stderr,"original_D3D11_nonmain_turn target=0x%llx callsite=0x%llx serialized_process_turn=1\n",(unsigned long long)target,(unsigned long long)c->rip);}
 uint64_t pc=c->rip,args[4];for(unsigned i=0;i<4;++i)args[i]=se_winarg(c,i);if(c->error)return c->error;
 if(target==UINT64_C(0x70050000b0))child_capture_original_input_layout(c,pc,args);
 if(target==UINT64_C(0x7005000030)&&args[1]){
  if(!se_ptr(c,args[1],24,0))return c->error;
  fprintf(stderr,"original_D3D11_buffer_desc callsite=0x%llx width=%u usage=%u bind=0x%x cpu=0x%x misc=0x%x stride=%u initial=0x%llx\n",(unsigned long long)pc,(unsigned)se_load(c,args[1],4),(unsigned)se_load(c,args[1]+4,4),(unsigned)se_load(c,args[1]+8,4),(unsigned)se_load(c,args[1]+12,4),(unsigned)se_load(c,args[1]+16,4),(unsigned)se_load(c,args[1]+20,4),(unsigned long long)args[2]);
 }
 if(target==UINT64_C(0x7005000050)&&args[1]){
  if(!se_ptr(c,args[1],44,0))return c->error;
  fprintf(stderr,"original_D3D11_texture_desc callsite=0x%llx",(unsigned long long)pc);for(unsigned i=0;i<11;++i)fprintf(stderr," dword%u=0x%x",i,(unsigned)se_load(c,args[1]+4*i,4));fputc('\n',stderr);
  if(args[2]){if(!se_ptr(c,args[2],16,0))return c->error;fprintf(stderr,"original_D3D11_texture_initial source=0x%llx row_pitch=%u slice_pitch=%u\n",(unsigned long long)se_load(c,args[2],8),(unsigned)se_load(c,args[2]+8,4),(unsigned)se_load(c,args[2]+12,4));child_capture_original_bc1(c,args[1],args[2]);}
 }
 if(target==UINT64_C(0x7005000040)&&args[1]){
  SeCpu peek=*c;peek.error=0;const uint8_t*description=se_ptr(&peek,args[1],32,0);
  if(!description)fprintf(stderr,"original_D3D11_texture1d_capture_error callsite=0x%llx read_error=%d observer_only=1\n",(unsigned long long)pc,peek.error);
  else{
   fprintf(stderr,"original_D3D11_texture1d_desc callsite=0x%llx initial=0x%llx output=0x%llx",(unsigned long long)pc,(unsigned long long)args[2],(unsigned long long)args[3]);
   for(unsigned i=0;i<8;++i)fprintf(stderr," dword%u=0x%x",i,(unsigned)se_load(&peek,args[1]+4*i,4));fputc('\n',stderr);
   if(getenv("SE64_CAPTURE_INITIAL_TEXTURES")){
    static unsigned captures;unsigned index=captures++;if(index<64){
     char name[64];snprintf(name,sizeof(name),"original-texture1d-%u.desc",index);
     int fd=open(name,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0600);if(fd<0)_exit(13);
     ssize_t wrote=write(fd,description,32);int closed=close(fd);if(wrote!=32||closed)_exit(13);
     fprintf(stderr,"original_D3D11_texture1d_capture bytes=32 capture=%s observer_only=1\n",name);
    }
   }
  }
 }
 if(target==UINT64_C(0x7005000060)&&args[1]){
  SeCpu peek=*c;peek.error=0;const uint8_t*description=se_ptr(&peek,args[1],36,0);
  if(!description)fprintf(stderr,"original_D3D11_texture3d_capture_error callsite=0x%llx read_error=%d observer_only=1\n",(unsigned long long)pc,peek.error);
  else{
   fprintf(stderr,"original_D3D11_texture3d_desc callsite=0x%llx initial=0x%llx output=0x%llx",(unsigned long long)pc,(unsigned long long)args[2],(unsigned long long)args[3]);
   for(unsigned i=0;i<9;++i)fprintf(stderr," dword%u=0x%x",i,(unsigned)se_load(&peek,args[1]+4*i,4));fputc('\n',stderr);
   if(getenv("SE64_CAPTURE_INITIAL_TEXTURES")){
    static unsigned captures;unsigned index=captures++;if(index<64){
     char name[64];snprintf(name,sizeof(name),"original-texture3d-%u.desc",index);
     int fd=open(name,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0600);if(fd<0)_exit(13);
     ssize_t wrote=write(fd,description,36);int closed=close(fd);if(wrote!=36||closed)_exit(13);
     fprintf(stderr,"original_D3D11_texture3d_capture bytes=36 capture=%s observer_only=1\n",name);
    }
   }
  }
 }
 if(target==UINT64_C(0x7005000180)&&args[1]){
  if(!se_ptr(c,args[1],8,0))return c->error;
  fprintf(stderr,"original_D3D11_query_desc callsite=0x%llx query=%u misc=0x%x\n",(unsigned long long)pc,(unsigned)se_load(c,args[1],4),(unsigned)se_load(c,args[1]+4,4));
 }
 if((target==UINT64_C(0x7005000090)||target==UINT64_C(0x7005000080)||target==UINT64_C(0x7005000070)||target==UINT64_C(0x70050000a0))&&args[2]){
  if(!se_ptr(c,args[2],(target==UINT64_C(0x7005000070)||target==UINT64_C(0x70050000a0))?24:20,0))return c->error;
  fprintf(stderr,"original_D3D11_view_desc target=0x%llx callsite=0x%llx format=%u dimension=%u payload=%u,%u,%u\n",(unsigned long long)target,(unsigned long long)pc,(unsigned)se_load(c,args[2],4),(unsigned)se_load(c,args[2]+4,4),(unsigned)se_load(c,args[2]+8,4),(unsigned)se_load(c,args[2]+12,4),(unsigned)se_load(c,args[2]+16,4));
 }
 if(target==UINT64_C(0x70050000c0)||target==UINT64_C(0x70050000f0)||target==UINT64_C(0x7005000120)){
  unsigned stage=target==UINT64_C(0x7005000120)?2:target==UINT64_C(0x70050000f0)?1:0;const char*name_stage=stage==2?"CS":stage==1?"PS":"VS";
  uint64_t output=se_winarg(c,4);if(c->error)return c->error;
  fprintf(stderr,"original_D3D11_shader_desc callsite=0x%llx stage=%s bytes=%llu linkage=0x%llx output=0x%llx\n",(unsigned long long)pc,name_stage,(unsigned long long)args[2],(unsigned long long)args[3],(unsigned long long)output);
  if(getenv("SE64_CAPTURE_ORIGINAL_SHADERS")){
   static unsigned counts_logged[3];static uint64_t previous_counts[3];
   {SeCpu peek=*c;peek.error=0;uint64_t sp=c->r[4];
    uint64_t ret=se_load(&peek,sp,8),parent=se_load(&peek,sp+0x60,8);
    if(stage==2&&!peek.error&&ret==UINT64_C(0x140e4c6c9)&&(parent==UINT64_C(0x14151ded2)||parent==UINT64_C(0x14151df72))){
     uint32_t cs=(uint32_t)se_load(&peek,sp+0xb0,4);if(!peek.error&&counts_logged[stage]<64&&(!counts_logged[stage]||previous_counts[stage]!=cs)){previous_counts[stage]=cs;++counts_logged[stage];fprintf(stderr,"original_shader_compute_count CS=%u stack_ancestry_checked=1 read_only=1\n",cs);}
    }
    if(stage<2&&!peek.error&&ret==(stage?UINT64_C(0x140e4c43a):UINT64_C(0x140e4c01e))&&parent==(stage?UINT64_C(0x14150d232):UINT64_C(0x14150d1e2))){
     uint32_t vs=(uint32_t)se_load(&peek,sp+0xc8,4),ps=(uint32_t)se_load(&peek,sp+0xd0,4);
     uint64_t pair=((uint64_t)vs<<32)|ps;
     if(!peek.error&&counts_logged[stage]<64&&(!counts_logged[stage]||previous_counts[stage]!=pair)){previous_counts[stage]=pair;++counts_logged[stage];fprintf(stderr,"original_shader_bulk_counts stage=%s VS=%u PS=%u stack_ancestry_checked=1 read_only=1\n",name_stage,vs,ps);}
    }
   }
  }
  if(getenv("SE64_CAPTURE_ORIGINAL_SHADERS")&&args[2]&&args[2]<=(UINT64_C(1)<<20)){
   static unsigned captures[3];unsigned index=captures[stage]++;
   if(index<64){const uint8_t*data=se_ptr(c,args[1],args[2],0);if(!data)return c->error;
    char name[64];snprintf(name,sizeof(name),"original-shader-%s-%u.dxbc",name_stage,index);FILE*f=fopen(name,"wb");if(!f)_exit(13);int failed=fwrite(data,1,(size_t)args[2],f)!=(size_t)args[2];failed|=fclose(f)!=0;if(failed)_exit(13);
    fprintf(stderr,"original_D3D11_shader_capture stage=%s bytes=%llu capture=%s\n",name_stage,(unsigned long long)args[2],name);
   }
  }
 }
 uint64_t mapped_output=0;uint8_t*map_expected=NULL;uint64_t map_expected_bytes=0,map_old_guest=0;
 if(target==UINT64_C(0x70050010e0)){
  SeCpu peek=*c;peek.error=0;uint32_t flags=(uint32_t)se_winarg(&peek,4);mapped_output=se_winarg(&peek,5);
  static unsigned map_args_logs;static int map_trace=-1;if(map_trace<0)map_trace=getenv("SE64_MAP_TRACE")!=NULL;
  static SeDrvLog64 drvlog_map_args;if(map_trace||se64_hot_bound_take64(&drvlog_map_args,&map_args_logs,4096,peek.error)){fprintf(stderr,"original_D3D11_Map_args callsite=0x%llx resource=0x%llx subresource=%u type=%u flags_UINT32=0x%x output=0x%llx observer_error=%d\n",(unsigned long long)pc,(unsigned long long)args[1],(unsigned)args[2],(unsigned)args[3],flags,(unsigned long long)mapped_output,peek.error);se64_log_tick64();}
 }
 if(target==UINT64_C(0x70050010f0)&&args[1]&&child_observed_find(args[1])>=0&&getenv("SE64_CAPTURE_INITIAL_TEXTURES")){
  SeCpu peek=*c;peek.error=0;int om=child_observed_find(args[1]);map_expected_bytes=child_observed_mappings[om].bytes;map_old_guest=child_observed_mappings[om].guest;
  uint8_t*from=se_ptr(&peek,map_old_guest,map_expected_bytes,0);if(!from)return c->error=SE_MEMORY;
  map_expected=malloc((size_t)map_expected_bytes);if(!map_expected)return c->error=SE_MEMORY;memcpy(map_expected,from,(size_t)map_expected_bytes);
 }
 uint32_t present_interval=target==UINT64_C(0x7005008080)?(uint32_t)args[1]:UINT32_MAX;
 /* Bridge lock: native D3D11 calls stay serialized even when Present runs without the guest turn. */
 static pthread_mutex_t bridge_lock=PTHREAD_MUTEX_INITIALIZER;static uint64_t d3d11_ns,present_ns,present_count,wall_start;
 struct timespec t0,t1;clock_gettime(CLOCK_MONOTONIC,&t0);if(!wall_start)wall_start=(uint64_t)t0.tv_sec*1000000000u+(uint64_t)t0.tv_nsec;
 int rc;
 if(present_interval!=UINT32_MAX&&child_after_strict_prefix){
  /* Native Present runs WITHOUT the guest turn on a private CPU copy whose only memory is this
   * thread's return slot and the proxy vtable slot (all the bridge Present path reads). */
  uint8_t*slot=se_ptr(c,c->r[4],8,0);if(!slot)fprintf(stderr,"d3d11_unlocked_present_precheck_slot error=%d\n",c->error);if(!slot)return c->error?c->error:(c->error=SE_MEMORY);
  uint8_t*proxy_slot=se_ptr(c,c->r[1],8,0);if(!proxy_slot)fprintf(stderr,"d3d11_unlocked_present_precheck_proxy error=%d\n",c->error);if(!proxy_slot)return c->error?c->error:(c->error=SE_MEMORY);
  /* plus the static swapchain proxy vtable slot that object() validates */
  SeRegion only[2]={{c->r[4],8,slot,0},{c->r[1],8,proxy_slot,0}};SeCpu local=*c;local.regions=only;local.region_count=2;
  if(se_execution_leave(d3d11_turn))return c->error=SE_TARGET;
  pthread_mutex_lock(&bridge_lock);rc=se_d3d11_guest_dispatch(&local,child_d3d11,target);pthread_mutex_unlock(&bridge_lock);
  if(se_execution_enter(d3d11_turn))return c->error=SE_TARGET;
  se_execution_refresh(c,d3d11_turn);c->r[0]=local.r[0];c->rip=local.rip;c->r[4]=local.r[4];c->error=local.error;
  if(local.error||rc){static unsigned dl;if(dl++<8)fprintf(stderr,"d3d11_unlocked_present_failed rc=%d local_error=%d rsp=0x%llx rcx=0x%llx rip=0x%llx\n",rc,local.error,(unsigned long long)local.r[4],(unsigned long long)local.r[1],(unsigned long long)local.rip);}
 }else{pthread_mutex_lock(&bridge_lock);rc=se_d3d11_guest_dispatch(c,child_d3d11,target);pthread_mutex_unlock(&bridge_lock);}
 clock_gettime(CLOCK_MONOTONIC,&t1);{uint64_t dt=(uint64_t)(t1.tv_sec-t0.tv_sec)*1000000000u+(uint64_t)(t1.tv_nsec-t0.tv_nsec);d3d11_ns+=dt;if(present_interval!=UINT32_MAX){present_ns+=dt;
  ++present_count;se64_perf_present64();
  /* Opt-in test script SE64_SCRIPT_KEYS="present:sdl_scancode:down,..." (e.g. 3300:40:1,3304:40:0 = Enter). */
  {static char*script;static int parsed;if(!parsed){parsed=1;const char*v=getenv("SE64_SCRIPT_KEYS");if(v)script=strdup(v);}
   if(script){char*p=script;while(*p){unsigned long long at=strtoull(p,&p,10);if(*p!=':')break;int sc=(int)strtol(p+1,&p,10);if(*p!=':')break;int down=(int)strtol(p+1,&p,10);
     if(at==present_count){int ok=se_native_sdl_inject_key(sc,down);fprintf(stderr,"scripted_key present=%llu scancode=%d down=%d queued=%d\n",(unsigned long long)present_count,sc,down,ok);}
     if(*p==',')++p;else break;}}}
  if(present_count%100==0){uint64_t wall=(uint64_t)t1.tv_sec*1000000000u+(uint64_t)t1.tv_nsec-wall_start;fprintf(stderr,"d3d11_timing presents=%llu wall_ms=%llu d3d11_ms=%llu present_ms=%llu\n",(unsigned long long)present_count,(unsigned long long)(wall/1000000u),(unsigned long long)(d3d11_ns/1000000u),(unsigned long long)(present_ns/1000000u));se64_log_tick64();}}}
 if(!rc&&present_interval!=UINT32_MAX&&!c->error&&child_after_strict_prefix){
  const char*vsync_profile=getenv("SE64_PRESENT_VSYNC");
  if(vsync_profile&&vsync_profile[0]=='1'&&!vsync_profile[1]){
   /* Opt-in Windows Present semantics: wait for the requested number of 60 Hz
    * vblanks, yielding the process-wide guest turn for the whole wait. */
   static SePresentPacer64 present_pacer;static int present_pacer_ready;
   if(!present_pacer_ready){
    uint64_t hz=60;const char*rate=getenv("SE64_PRESENT_HZ");
    if(rate&&*rate)hz=strtoull(rate,0,10);
    uint64_t period=se_present_period_from_hz64(hz);
    if(!period||se_present_pacer_init64(&present_pacer,period,1))return c->error=SE_TARGET;
    present_pacer_ready=1;
   }
   struct SePacingCtx64 ctx={d3d11_turn,0};
   SePresentHooks64 hooks;memset(&hooks,0,sizeof hooks);
   hooks.now_ns=se_pacing_now_ns64;hooks.turn_leave=se_pacing_turn_leave64;
   hooks.turn_enter=se_pacing_turn_enter64;hooks.wait_ns=se_pacing_wait_ns64;
   hooks.yield=se_pacing_yield64;
   if(se_present_pacer_present64(&present_pacer,&hooks,&ctx,(uint32_t)present_interval)||ctx.failed)return c->error=SE_TARGET;
   se_execution_refresh(c,d3d11_turn);
  }else{
  /* Present pacing profile: SyncInterval 1 waits for the next 60Hz tick, 0 only yields; either way
   * the guest turn is released so serialized loading threads run (a real vsync blocks this thread). */
  static uint64_t next_vsync;struct timespec now;clock_gettime(CLOCK_MONOTONIC,&now);uint64_t t=(uint64_t)now.tv_sec*1000000000u+(uint64_t)now.tv_nsec;
  static int present_min_ms=-1;static uint64_t present_prev_end;
  if(present_min_ms<0){present_min_ms=0;const char*mi=getenv("SE64_PRESENT_MIN_INTERVAL_MS");
   if(mi&&*mi){char*miend;unsigned long miv=strtoul(mi,&miend,10);
    /* explicit stop for anything outside the opt-in 1..100000 ms profile (misconfiguration must be loud) */
    if(miend==mi||*miend||!miv||miv>100000ul)return c->error=SE_TARGET;
    present_min_ms=(int)miv;}}
  if(present_interval&&(!next_vsync||next_vsync+50000000u<t))next_vsync=t;
  uint64_t until=present_interval?(next_vsync+=16666667u):t;
  /* Opt-in SE64_PRESENT_MIN_INTERVAL_MS floor: a Present must not return earlier than N ms after
   * the previous Present returned. Paces only SyncInterval>=1 (SyncInterval 0 queues without a
   * wait, matching the Windows profile); an already-slower frame waits nothing. Generic wall-clock
   * rule, no game state detection; the wait below is the same leave/sleep/enter sequence a real
   * vsync block runs through, so serialized loading threads get the sleep, not main's redraw. */
  if(present_interval&&present_min_ms>0)until=se_present_min_floor64(until,present_prev_end,(uint64_t)present_min_ms);
  if(se_execution_leave(d3d11_turn))return c->error=SE_TARGET;
  if(until>t){struct timespec d={(time_t)((until-t)/1000000000u),(long)((until-t)%1000000000u)};while(nanosleep(&d,&d)&&errno==EINTR){}}
  else sched_yield();
  if(se_execution_enter(d3d11_turn))return c->error=SE_TARGET;
  se_execution_refresh(c,d3d11_turn);
  /* anchor for the next floor: when this Present returned (0 on a clock error disables the floor, never stalls) */
  if(present_interval&&present_min_ms>0)present_prev_end=se_pacing_now_ns64(NULL);
  }
 }
 if(!rc&&target==UINT64_C(0x70050010e0)&&!(uint32_t)c->r[0]){
  SeCpu peek=*c;peek.error=0;uint32_t description[8];
  uint64_t data=se_load(&peek,mapped_output,8);uint32_t row=(uint32_t)se_load(&peek,mapped_output+8,4),depth=(uint32_t)se_load(&peek,mapped_output+12,4);
  uint64_t observed_bytes=0;uint32_t buffer_desc[6];
  if(!peek.error&&se_d3d11_probe_buffer_description(&peek,child_d3d11,args[1],buffer_desc)){if(!buffer_desc[0]||buffer_desc[0]>SE_D3D11_GUEST_MAP_MAX_BYTES||(data<SE_D3D11_GUEST_MAP_BASE||(data-SE_D3D11_GUEST_MAP_BASE)%SE_D3D11_GUEST_MAP_MAX_BYTES||(data-SE_D3D11_GUEST_MAP_BASE)/SE_D3D11_GUEST_MAP_MAX_BYTES>=SE_D3D11_GUEST_MAP_WINDOWS)||!se_ptr(&peek,data,buffer_desc[0],1))return c->error=SE_TARGET;observed_bytes=buffer_desc[0];}
  else if(peek.error=0,se_d3d11_probe_texture1d_description(&peek,child_d3d11,args[1],description)){if(description[3]!=41||!description[0]||(uint64_t)description[0]*4>SE_D3D11_GUEST_MAP_MAX_BYTES)return c->error=SE_TARGET;observed_bytes=(uint64_t)description[0]*4;}
  else{peek.error=0;/* Texture2D movie tile: the bridge published the whole DepthPitch window. */
   if((data<SE_D3D11_GUEST_MAP_BASE||(data-SE_D3D11_GUEST_MAP_BASE)%SE_D3D11_GUEST_MAP_MAX_BYTES||(data-SE_D3D11_GUEST_MAP_BASE)/SE_D3D11_GUEST_MAP_MAX_BYTES>=SE_D3D11_GUEST_MAP_WINDOWS)||!row||!depth||depth%row||depth>SE_D3D11_GUEST_MAP_MAX_BYTES||!se_ptr(&peek,data,depth,1))return c->error=SE_TARGET;observed_bytes=depth;}
  {int om=child_observed_find(0);if(om<0)return c->error=SE_TARGET;child_observed_mappings[om].resource=args[1];child_observed_mappings[om].guest=data;child_observed_mappings[om].bytes=observed_bytes;}
  static unsigned map_result_logs;static SeDrvLog64 drvlog_map_result;if(getenv("SE64_MAP_TRACE")||se64_hot_bound_take64(&drvlog_map_result,&map_result_logs,4096,0)){fprintf(stderr,"original_D3D11_Map_result callsite=0x%llx guest_data=0x%llx bytes=%llu row_pitch=%u depth_pitch=%u direct_native_projection=1\n",(unsigned long long)pc,(unsigned long long)data,(unsigned long long)observed_bytes,row,depth);se64_log_tick64();}
 }
 if(map_expected){
  if(rc){free(map_expected);return rc;}
  SeCpu peek=*c;peek.error=0;int revoked=se_ptr(&peek,map_old_guest,1,0)==NULL&&peek.error==SE_MEMORY;peek=*c;peek.error=0;
  uint32_t d2[11],bd[6];int equal,stale_buffer=0;
  if(se_d3d11_probe_buffer_description(&peek,child_d3d11,args[1],bd)){stale_buffer=1;equal=bd[0]==map_expected_bytes&&se_d3d11_probe_buffer_bytes(&peek,child_d3d11,args[1],map_expected,(uint32_t)map_expected_bytes);}
  else if(peek.error=0,se_d3d11_probe_texture2d_description(&peek,child_d3d11,args[1],d2)){
   /* Texture2D tile: compare the tight Width*4 rows of the RowPitch-strided capture with an independent GPU readback. */
   uint32_t row=d2[1]?(uint32_t)(map_expected_bytes/d2[1]):0,tight=d2[0]*4;uint8_t*packed=row>=tight&&(uint64_t)row*d2[1]==map_expected_bytes?malloc((size_t)tight*d2[1]):NULL;
   if(packed){for(uint32_t y=0;y<d2[1];++y)memcpy(packed+(size_t)y*tight,map_expected+(size_t)y*row,tight);}
   equal=packed&&se_d3d11_probe_texture_pixels(&peek,child_d3d11,args[1],packed,tight*d2[1]);free(packed);
  }else{peek.error=0;equal=se_d3d11_probe_texture1d_bytes(&peek,child_d3d11,args[1],map_expected,(uint32_t)map_expected_bytes);}
  static unsigned captures;unsigned index=captures++;
  if(index<64){char name[64];snprintf(name,sizeof(name),"original-map-write-%u.bin",index);int fd=open(name,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0600);if(fd<0)_exit(13);ssize_t wrote=write(fd,map_expected,(size_t)map_expected_bytes);int closed=close(fd);if(wrote!=(ssize_t)map_expected_bytes||closed)_exit(13);fprintf(stderr,"original_D3D11_Map_capture bytes=%llu capture=%s private_original_bytes=1\n",(unsigned long long)map_expected_bytes,name);}
  free(map_expected);{int om=child_observed_find(args[1]);if(om>=0){child_observed_mappings[om].resource=0;child_observed_mappings[om].guest=0;child_observed_mappings[om].bytes=0;}}
  fprintf(stderr,"original_D3D11_Map_GPU_compare callsite=0x%llx bytes=%llu equal=%d guest_mapping_revoked=%d stale_buffer_window=%d\n",(unsigned long long)pc,(unsigned long long)map_expected_bytes,equal,revoked,stale_buffer);
  /* Unmapped buffer windows stay published on the same native memory (Windows keeps the CPU
   * address valid); only texture windows are revoked at Unmap. */
  if(!equal||(stale_buffer?revoked:!revoked))return c->error=SE_TARGET;
 }

 if(!rc&&target==UINT64_C(0x70050010f0)&&args[1]){int om=child_observed_find(args[1]);if(om>=0){child_observed_mappings[om].resource=0;child_observed_mappings[om].guest=0;child_observed_mappings[om].bytes=0;}}
 if(!rc&&!c->r[0]&&target==UINT64_C(0x7005000050)&&args[2]&&getenv("SE64_CAPTURE_INITIAL_TEXTURES")){if(child_compare_original_bc1(c,args[1],args[2],args[3],pc))return c->error;}
 if(!rc&&!c->r[0]&&target==UINT64_C(0x7005000050)&&args[2]&&getenv("SE64_CAPTURE_INITIAL_TEXTURES")&&(uint32_t)se_load(c,args[1]+16,4)==28){
  uint32_t width=(uint32_t)se_load(c,args[1],4),height=(uint32_t)se_load(c,args[1]+4,4),format=(uint32_t)se_load(c,args[1]+16,4),pitch=(uint32_t)se_load(c,args[2]+8,4);
  uint64_t bytes=(uint64_t)width*height*4,source=se_load(c,args[2],8),texture=se_load(c,args[3],8);if(c->error)return c->error;
  if(format!=28||!width||!height||bytes>UINT64_C(1048576))return c->error=SE_TARGET;
  uint8_t*expected=malloc((size_t)bytes);if(!expected)return c->error=SE_MEMORY;
  for(uint32_t row=0;row<height;++row){uint8_t*from=se_ptr(c,source+(uint64_t)row*pitch,(uint64_t)width*4,0);if(!from){free(expected);return c->error;}memcpy(expected+(size_t)row*width*4,from,(size_t)width*4);}
  int equal=se_d3d11_probe_texture_pixels(c,child_d3d11,texture,expected,(uint32_t)bytes);free(expected);
  fprintf(stderr,"original_D3D11_texture_GPU_compare callsite=0x%llx pixels=%llu equal=%d\n",(unsigned long long)pc,(unsigned long long)width*height,equal);if(!equal)return c->error=SE_TARGET;
 }

 static unsigned long long d3d11_logged;static int d3d11_quiet=-1;if(d3d11_quiet<0){const char*q=getenv("SE64_QUIET_D3D11");d3d11_quiet=q&&q[0]=='1';}
 static SeDrvLog64 drvlog_d3d11_call;if(se64_quiet_bound_take64(&drvlog_d3d11_call,&d3d11_logged,4096,rc,d3d11_quiet)){fprintf(stderr,"original_D3D11_call target=0x%llx callsite=0x%llx this=0x%llx arg1=0x%llx arg2=0x%llx arg3=0x%llx result=0x%llx status=%d\n",(unsigned long long)target,(unsigned long long)pc,(unsigned long long)args[0],(unsigned long long)args[1],(unsigned long long)args[2],(unsigned long long)args[3],(unsigned long long)c->r[0],rc);se64_log_tick64();}
 if(rc==SE_TARGET)c->rip=target;return rc;
}
'''
    source = '#define SE64_D3D11_PROBE_READBACK 1\n#include "d3d11/guest_bridge_api.h"\n#include "d3d11/guest_slots.h"\n#include "d3d11_lane_map64.h"\n' + source
    source = '#include \"trace_stream64.h\"\nstatic SeTraceStream64 child_file_trace,child_token_trace;\n' + source
    source = replace_once(source, 'static int fixture_file_call(SeCpu*c,unsigned operation){', graphics_frontier+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source = replace_once(source, 'switch(target){', 'if((target>=SE_D3D11_GUEST_THUNKS&&target-SE_D3D11_GUEST_THUNKS<SE_D3D11_GUEST_THUNK_BANK_BYTES)||(target>=SE_D3D11_GUEST_OVERFLOW_THUNKS&&target-SE_D3D11_GUEST_OVERFLOW_THUNKS<SE_D3D11_GUEST_OVERFLOW_THUNK_BYTES)||(target>=SE_D3D11_GUEST_OVERFLOW2_THUNKS&&target-SE_D3D11_GUEST_OVERFLOW2_THUNKS<SE_D3D11_GUEST_OVERFLOW2_THUNK_BYTES))return child_d3d11_call(c,target);\nswitch(target){\ncase UINT64_C(0x7001002420):return child_device_swapchain_frontier(c);')
    # Tokenization after the strict checkpoint can exceed the old fixed trace.
    # Keep its first128 records and exact unarmed behavior; use a bounded local
    # row afterwards. The existing validated strtok_s implementation is shared.
    source = replace_once(source,
        ' if(platform_token_count==128)return c->error=SE_TARGET;unsigned index=(unsigned)platform_token_count;\n'
        ' for(unsigned i=0;i<3;++i)platform_tokens[index][i]=se_winarg(c,i);if(c->error)return c->error;\n'
        ' int result=se_strtok_s_import(c);if(result)return result;\n'
        ' platform_tokens[index][3]=c->r[0];platform_tokens[index][4]=se_load(c,platform_tokens[index][2],8);if(c->error)return c->error;++platform_token_count;return 0;',
        r''' if(platform_token_count>=128&&!child_dispatch_armed)return c->error=SE_TARGET;
 if(platform_token_count==UINT64_MAX)return c->error=SE_TARGET;
 uint64_t overflow[5]={0};uint64_t*row=platform_token_count<128?platform_tokens[platform_token_count]:overflow;
 for(unsigned i=0;i<3;++i)row[i]=se_winarg(c,i);if(c->error)return c->error;
 int result=se_strtok_s_import(c);
 if(!result){row[3]=c->r[0];row[4]=se_load(c,row[2],8);if(c->error)return c->error;}
 if(child_dispatch_armed){static SeDrvLog64 drvlog_token_call;if(se64_hot_log_take64(&drvlog_token_call,result)){fprintf(stderr,"original_token_call index=%llu source=0x%llx delimiters=0x%llx context=0x%llx result=0x%llx next=0x%llx status=%d\n",(unsigned long long)platform_token_count,(unsigned long long)row[0],(unsigned long long)row[1],(unsigned long long)row[2],(unsigned long long)row[3],(unsigned long long)row[4],result);se64_log_tick64();}}
 if(child_dispatch_armed)se_trace_append64(&child_token_trace,"original-token-trace.bin",platform_token_count,result,row,5);
 if(result)return result;++platform_token_count;return 0;''')
    # Keep the strict prefix's fixed record layout. Beyond its first128 calls,
    # armed diagnostics use a local row and append-only evidence streams.
    source = replace_once(source,
        ' if(original_file_call_count==128)return c->error=SE_TARGET;uint64_t*row=original_file_calls[original_file_call_count];',
        ' if(original_file_call_count>=128&&!child_dispatch_armed)return c->error=SE_TARGET;'
        'if(original_file_call_count==UINT64_MAX)return c->error=SE_TARGET;'
        'uint64_t overflow_row[11]={0};uint64_t*row=original_file_call_count<128?original_file_calls[original_file_call_count]:overflow_row;')
    source = replace_once(source, ' int result=operation==0?se_create_file_a_import(c,&native_files):', r''' if(child_dispatch_armed){fprintf(stderr,"original_file_call operation=%u",operation);for(unsigned i=0;i<row[1];++i)fprintf(stderr," arg%u=0x%llx",i,(unsigned long long)row[4+i]);fputc('\n',stderr);}
 if(child_dispatch_armed&&operation==0){char path[260]={0};for(unsigned i=0;i<sizeof(path)-1;++i){path[i]=(char)se_load(c,row[4]+i,1);if(c->error)return c->error;if(!path[i])break;}fprintf(stderr,"original_file_path path=%s\n",path);}
 int result=operation==0?se_create_file_a_import(c,&native_files):''')
    source = replace_once(source, ' if(result)return result;row[2]=c->r[0];row[3]=c->last_error;++original_file_call_count;return 0;', r''' if(child_dispatch_armed){
  fprintf(stderr,"original_file_result operation=%u result=0x%llx LastError=%u status=%d",operation,(unsigned long long)c->r[0],c->last_error,result);
  if(operation==2&&!result&&c->r[0]){uint32_t count=(uint32_t)se_load(c,row[7],4);fprintf(stderr," bytes=%u first=",count);for(unsigned i=0;i<count&&i<16;++i)fprintf(stderr,"%02x",(unsigned)se_load(c,row[5]+i,1));}
  if(operation==2&&!result&&c->r[0]&&getenv("SE64_CAPTURE_READS")){
   uint32_t count=(uint32_t)se_load(c,row[7],4);const uint8_t*data=count?se_ptr(c,row[5],count,0):NULL;if(!data&&count)return c->error;
   char name[64];snprintf(name,sizeof(name),"native-read-%llu.bin",(unsigned long long)original_file_call_count);FILE*copy=fopen(name,"wb");
   if(!copy)_exit(13);int failed=count&&fwrite(data,1,count,copy)!=count;failed|=fclose(copy)!=0;if(failed)_exit(13);
   fprintf(stderr," capture=%s",name);
  }
  fputc('\n',stderr);
 }
 if(child_dispatch_armed){row[2]=c->r[0];row[3]=c->last_error;se_trace_append64(&child_file_trace,"original-file-trace.bin",original_file_call_count,result,row,11);}
 if(result)return result;row[2]=c->r[0];row[3]=c->last_error;++original_file_call_count;return 0;''')
    source = replace_once(source, 'if(!guest_threads_ready){', 'child_dispatch_armed=getenv("SE64_CHILD_DISPATCH")!=NULL;if(child_dispatch_armed){memcpy(child_fixture_seed,fixture,sizeof(fixture));win.thread_id=child_win_thread;if(!child_mutexes_ready){if(se_mutex_setup64(&child_mutexes))abort();child_mutexes.thread_id=child_fixture_thread;child_mutexes_ready=1;}child_process_crt=&crt;child_process_vm=&vm;}\n        if(!guest_threads_ready){if(se_vm_setup(c,&child_stack32_vm,&heap,UINT64_C(0xe00000000),UINT64_C(0x4000000),UINT64_C(0x4000000)))abort();')
    _first_id_anchor = '.first_id=65536,.stack32_vm=&guest_stack32_vm};' if '.first_id=65536,.stack32_vm=&guest_stack32_vm};' in source else '.first_id=65536};'
    source = replace_once(source, _first_id_anchor, '.first_id=65536,.start=child_dispatch_armed?child_fixture_start:NULL,.context=child_dispatch_armed?child_fixture_seed:NULL,.is_job_thread=child_dispatch_armed?child_is_job_thread:NULL,.stack32_vm=&child_stack32_vm};')
    # GetThreadId identity provider (threads.h): se_guest_threads_setup memsets the
    # registry, so the provider is installed right after it; unarmed runs keep the
    # child_get_thread_id gate stop and never call the provider.
    source = replace_once(source, 'if(se_guest_threads_setup(&guest_threads,&guest_execution,&heap,c,&config))abort();',
                          'if(se_guest_threads_setup(&guest_threads,&guest_execution,&heap,c,&config))abort();\n            if(child_dispatch_armed){guest_threads.native.thread_id=child_thread_id_provider;guest_threads.native.thread_id_context=NULL;}')
    source = replace_once(source, '{uint64_t state[385]={0};pthread_mutex_lock(&guest_threads.native.gate);', RUN_PHASE+'    {uint64_t state[385]={0};pthread_mutex_lock(&guest_threads.native.gate);')
    source = replace_once(source, 'if(p->finished||guest_threads.slots[i].cpu.steps)abort();', 'if(!child_dispatch_armed&&(p->finished||guest_threads.slots[i].cpu.steps))abort();')
    source = replace_once(source, '    if(vm_ready&&se_vm_destroy(&c,&vm))abort();', '    if(child_dispatch_armed){if(fflush(output)||fclose(output))_exit(8);_exit(0);} /* diagnostic process exit; no guest teardown claim */\n    if(vm_ready&&se_vm_destroy(&c,&vm))abort();')
    source = source.replace('only the originally unsuspended starter was initially dispatchable;', 'binary stream mixes pre-child and post-child snapshots and is not an oracle record; only the originally unsuspended starter was initially dispatchable;')
    # Post-prefix continuation only: oracle recording tables keep their first rows; later calls to the same
    # typed helpers run unrecorded instead of an artificial SE_TARGET at table capacity (prefix unchanged).
    import re as _re
    _pat=_re.compile(r'if\(((?:native|original)_\w+?_count)==(\d+)\)return c->error=SE_TARGET;uint64_t\*(row|record)=(\w+)\[\1\];')
    _out=[];_pos=0;_hits=0;_names=[]
    for _m in _pat.finditer(source):
        _end=source.index('\n}\n',_m.end());_body=source[_m.end():_end];_inc='++'+_m.group(1)+';'
        if _body.count(_inc)!=1:raise SystemExit('recording overflow pattern '+_m.group(1))
        _out.append(source[_pos:_m.start()]);_hits+=1;_names.append(_m.group(1))
        if _body.count(_m.group(1))!=1:raise SystemExit('recording overflow count use '+_m.group(1))
        _out.append('int record_over=%s>=%s;if(record_over&&!child_dispatch_armed)return c->error=SE_TARGET;uint64_t record_overflow_row[32];uint64_t*%s=record_over?record_overflow_row:%s[%s];'%(_m.group(1),_m.group(2),_m.group(3),_m.group(4),_m.group(1)))
        _out.append(_body.replace(_inc,'if(record_over)++%s_unrecorded;else %s'%(_m.group(1),_inc)));_pos=_end
    _out.append(source[_pos:])
    source=''.join(_out)
    if _hits!=10:raise SystemExit('recording overflow hits %d'%_hits)
    source=replace_once(source,'static int child_dispatch_armed;','static int child_dispatch_armed;'+''.join('static uint64_t %s_unrecorded;'%n for n in _names))
    source = replace_once(source, 'case UINT64_C(0x70010001c0):return se_guest_thread_create_import(c,&main_guest_turn,&guest_threads);', 'case UINT64_C(0x70010001c0):return child_create_thread(c);')
    source = replace_once(source, 'static uint64_t module_a_borrow_count,', r'''/* Per-thread UCRT errno: main keeps the process CRT cell; each guest worker
 * slot owns one cell in a shared mapped page (64 bytes per slot). */

/* crt is _Thread_local: build the state per call so each guest thread's own
 * process-CRT copy is read, exactly like the former inline glue. */
#define CHILD_ERRNO_STATE ((SeErrnoCrt64){&crt,&main_guest_turn,&guest_threads,&child_errno_ready,child_errno_cells,sizeof(child_errno_cells),UINT64_C(0x7e80000000)})
static int child_errno_crt(SeCpu*c,SeCrt*out){SeErrnoCrt64 s=CHILD_ERRNO_STATE;return se_errno_crt_pick64(c,out,&s);}
/* Post-prefix stdio: the same stream registry, widened once to LocalAppData/Documents plus the
 * read-only Game roots (ASCII casefold, longest prefix) like FindFirstFileA, so the original
 * plugin loader can fopen_s/fread/fseek ESM files. Read profile only; writes stay stops. */
static SeFolder64 child_stream_mappings[10];static SeFolders64 child_stream_folders;static int child_streams_wide;
static int child_streams_widen(SeCpu*c){
 if(child_streams_wide)return 0;if(!native_files_ready||!plugin_streams_ready)return c->error=SE_TARGET;
 size_t n=0;child_stream_mappings[n++]=folder_mappings[0];child_stream_mappings[n++]=folder_mappings[1];
 for(size_t i=0;i<native_files.folders->count&&n<10;++i)child_stream_mappings[n++]=native_files.folders->folders[i];
 if(n<2+native_files.folders->count)return c->error=SE_TARGET;
 child_stream_folders=(SeFolders64){child_stream_mappings,n,native_files.folders->flags|SE_FOLDER_ASCII_CASEFOLD|SE_FOLDER_LONGEST_PREFIX};
 if(pthread_mutex_lock(&plugin_streams.gate))return c->error=SE_TRAP;plugin_streams.folders=&child_stream_folders;plugin_streams.save_writer=1;pthread_mutex_unlock(&plugin_streams.gate); /* round21:se64-vb-createdira fopen_s save-writer profile (save-scoped writes only) */
 child_streams_wide=1;return 0;
}
static int child_stdio_call(SeCpu*c,uint64_t target){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held||child_streams_widen(c)){c->rip=target;return c->error?c->error:(c->error=SE_TARGET);}
 uint64_t pc=c->rip,a0=se_winarg(c,0),a1=se_winarg(c,1),a2=se_winarg(c,2),a3=se_winarg(c,3);if(c->error)return c->error;
 SeCrt local;int rc;const char*name;
 switch (target){
 case UINT64_C(0x7001001bd0):name="feof";rc=se_feof_import(c,&plugin_streams);break;
 case UINT64_C(0x7001001c00):name="fread";rc=se_fread_import(c,&plugin_streams);break;
 case UINT64_C(0x7001001c70):name="rewind";rc=se_rewind_import(c,&plugin_streams);break;
 case UINT64_C(0x7001001cb0):name="ftell";rc=se_ftell_import(c,&plugin_streams);break;
 case UINT64_C(0x7001001cc0):name="fseek";rc=se_fseek_import(c,&plugin_streams);break;
 case UINT64_C(0x7001001cd0):name="fopen";if(child_errno_crt(c,&local))return c->error;rc=se_fopen_import(c,&plugin_streams,&local);break;
 case UINT64_C(0x7001001d70):name="ungetc";rc=se_ungetc_import(c,&plugin_streams);break;
 case UINT64_C(0x7001001d80):name="setvbuf";rc=se_setvbuf_import(c,&plugin_streams);break;
 case UINT64_C(0x7001001da0):name="_fseeki64";rc=se_fseeki64_import(c,&plugin_streams);break;
 case UINT64_C(0x7001001db0):name="fsetpos";rc=se_fsetpos_import(c,&plugin_streams);break;
 case UINT64_C(0x7001001de0):name="fgetpos";rc=se_fgetpos_import(c,&plugin_streams);break;
 case UINT64_C(0x7001001df0):name="fgetc";rc=se_fgetc_import(c,&plugin_streams);break;
 case UINT64_C(0x7001001e10):name="fflush";rc=se_fflush_import(c,&plugin_streams);break;
 case UINT64_C(0x7001001c10):name="__acrt_iob_func";rc=se_acrt_iob_import(c,&plugin_streams);break;
case UINT64_C(0x7001001d90):name="fwrite";rc=se_fwrite_import(c,&plugin_streams);break;
case UINT64_C(0x7001001dd0):name="fputc";rc=se_fputc_import(c,&plugin_streams);break;
case UINT64_C(0x7001002200):name="_lock_file";rc=se_lock_file_import(c,&plugin_streams);break;
case UINT64_C(0x70010021d0):name="_unlock_file";rc=se_unlock_file_import(c,&plugin_streams);break;
case UINT64_C(0x7001001c60):name="__stdio_common_vfscanf";rc=se_vfscanf_import64(c,&plugin_streams,0);break;
case UINT64_C(0x7001001c80):name="_wfopen_s";if(child_errno_crt(c,&local))return c->error;rc=se_wfopen_s_import(c,&plugin_streams,&local);break;
case UINT64_C(0x7001001d50):name="__stdio_common_vfwscanf";rc=se_vfscanf_import64(c,&plugin_streams,1);break;
case UINT64_C(0x7001001e00):name="_get_stream_buffer_pointers";rc=se_get_stream_buffer_pointers_import(c,&plugin_streams);break;
 default:c->rip=target;return c->error=SE_TARGET;
 }
 static unsigned logs;if(rc||(target!=UINT64_C(0x7001001c00)&&target!=UINT64_C(0x7001001d90))||logs<64){if(target==UINT64_C(0x7001001c00)||target==UINT64_C(0x7001001d90))++logs;
  fprintf(stderr,"original_%s callsite=0x%llx a0=0x%llx a1=0x%llx a2=0x%llx a3=0x%llx result=0x%llx main=%d status=%d\n",name,(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)a1,(unsigned long long)a2,(unsigned long long)a3,(unsigned long long)c->r[0],turn==&main_guest_turn,rc);}
 if(rc==SE_TARGET)c->rip=target;return rc;
}
static int child_fopen_s(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;if(!child_dispatch_armed||!turn)return fixture_plugin_open(c);
 if(child_streams_widen(c)){c->rip=UINT64_C(0x7001001c40);return c->error;}
 SeCrt local;if(child_errno_crt(c,&local))return c->error;uint64_t pc=c->rip,name=se_winarg(c,1);char path[96]={0};
 for(unsigned i=0;i<95;++i){SeCpu probe=*c;probe.error=0;char ch=(char)se_load(&probe,name+i,1);if(probe.error||!ch)break;path[i]=ch;}
 int rc=se_fopen_s_import(c,&plugin_streams,&local);
 fprintf(stderr,"original_fopen_s_child callsite=0x%llx path=%s result=%llu LastError=%u status=%d errno_cell=0x%llx\n",(unsigned long long)pc,path,(unsigned long long)c->r[0],c->last_error,rc,(unsigned long long)(local.base+CRT_ERRNO));
 if(rc==SE_TARGET)c->rip=UINT64_C(0x7001001c40);
 return rc;
}
static int child_fiopen(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x7001001490);return c->error=SE_TARGET;}
 SeCrt local;if(child_errno_crt(c,&local))return c->error;uint64_t pc=c->rip,name=se_winarg(c,0),mode=se_winarg(c,1);char path[128]={0};
 for(unsigned i=0;i<127;++i){SeCpu probe=*c;probe.error=0;char ch=(char)se_load(&probe,name+i,1);if(probe.error||!ch)break;path[i]=ch;}
 int rc=se_fiopen_import(c,&plugin_streams,&local);
 fprintf(stderr,"original__Fiopen callsite=0x%llx path=%s mode=0x%x result=0x%llx LastError=%u status=%d readonly_profile=1\n",(unsigned long long)pc,path,(unsigned)mode,(unsigned long long)c->r[0],c->last_error,rc);
 if(rc==SE_TARGET)c->rip=UINT64_C(0x7001001490);return rc;
}
static int child_errno_import(SeCpu*c){SeErrnoCrt64 s=CHILD_ERRNO_STATE;return se_errno_import64(c,&s,child_dispatch_armed,UINT64_C(0x7001001960));}
'''+'static uint64_t module_a_borrow_count,')
    source = replace_once(source, 'case UINT64_C(0x7001001c40):return fixture_plugin_open(c);', 'case UINT64_C(0x7001001c40):return child_fopen_s(c);\ncase UINT64_C(0x7001001960):return child_errno_import(c);\ncase UINT64_C(0x7001001490):return child_fiopen(c);')
    # Post-prefix only: CreateFileA relative names join the declared logical cwd (the prefix never used one).
    source = replace_once(source, 'static int fixture_file_call(SeCpu*c,unsigned operation){', 'static int fixture_file_call(SeCpu*c,unsigned operation){\n if(child_dispatch_armed&&native_files_ready&&!native_files.guest_cwd)native_files.guest_cwd=platform_attributes.guest_cwd;')
    source = replace_once(source, 'static uint64_t module_a_borrow_count,', r'''static int child_create_directory(SeCpu*c){
 /* Post-prefix profile: relative names join the declared logical cwd (as CreateFileA does), Win32 ASCII casefold,
  * longest-prefix mappings: Game\Data -> per-run WritableData (mkdir-only), other Game names -> per-run ./Game
  * (read-only GOG Data stays a separate bind). Rows are still recorded while the 16-row table has room. */
 if(!child_dispatch_armed)return fixture_create_directory(c);
 uint64_t pc=c->rip,path=se_winarg(c,0);char text[96]={0};for(unsigned i=0;i<95;++i){SeCpu probe=*c;probe.error=0;char ch=(char)se_load(&probe,path+i,1);if(probe.error||!ch)break;text[i]=ch;}
 SeFolder64 directory_mappings[4]={folder_mappings[0],folder_mappings[1],{0,"Z:\\SE64\\Game","./Game"},{0,"Z:\\SE64\\Game\\Data","./WritableData"}};
 SeFolders64 directory_state={directory_mappings,4,folder_state.flags|SE_FOLDER_ASCII_CASEFOLD|SE_FOLDER_LONGEST_PREFIX};
 int rc=se_create_directory_a_save_import(c,&directory_state,platform_attributes.guest_cwd);
 if(!rc&&directory_count<16){unsigned index=(unsigned)directory_count++;memcpy(directory_calls[index].path,text,sizeof(text));directory_calls[index].result=(uint32_t)c->r[0];directory_calls[index].error=c->last_error;directory_calls[index].exists=c->r[0]||c->last_error==183;}
 fprintf(stderr,"original_CreateDirectoryA_postprefix callsite=0x%llx path=%s result=%llu LastError=%u status=%d cwd_join=1 ascii_casefold=1 game_and_data_mkdir_only=1 save_profile_gate=1\n",(unsigned long long)pc,text,(unsigned long long)c->r[0],c->last_error,rc);
 return rc;
}
'''+'static uint64_t module_a_borrow_count,')
    source = replace_once(source, 'case UINT64_C(0x70010000a0):return fixture_create_directory(c);', 'case UINT64_C(0x70010000a0):return child_create_directory(c);')
    # Post-prefix GetFileAttributesA: Game mapping (read-only GOG Data bind + per-run created Game dirs); a miss under
    # Game\Data is retried in the per-run WritableData mkdir-only alias, so directories it created stay visible.
    source = replace_once(source, 'static uint64_t module_a_borrow_count,', r''+"""static int child_file_attributes_plain(SeCpu*c){
 if(!child_dispatch_armed){c->rip=UINT64_C(0x70010005b0);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,pointer=se_winarg(c,0);char text[96]={0};for(unsigned i=0;i<95;++i){SeCpu probe=*c;probe.error=0;char ch=(char)se_load(&probe,pointer+i,1);if(probe.error||!ch)break;text[i]=ch;}
 SeFolder64 attribute_mappings[3]={folder_mappings[0],folder_mappings[1],platform_mapping};SeFolders64 attribute_folders={attribute_mappings,3,SE_FOLDER_ASCII_CASEFOLD};SeFileAttributes64 attribute_state={&attribute_folders,platform_attributes.guest_cwd};
 SeCpu first=*c;int rc=se_file_attributes_a_import(c,&attribute_state);unsigned overlay=0;
 if(!rc&&(uint32_t)c->r[0]==UINT32_C(0xffffffff)&&(c->last_error==2||c->last_error==3)){
  SeCpu primary=*c;*c=first;SeFolder64 data_mapping={0,"Z:\\\\SE64\\\\Game\\\\Data","./WritableData"};SeFolders64 data_folders={&data_mapping,1,SE_FOLDER_ASCII_CASEFOLD};SeFileAttributes64 data_state={&data_folders,platform_attributes.guest_cwd};
  int second=se_file_attributes_a_import(c,&data_state);if(!second&&(uint32_t)c->r[0]!=UINT32_C(0xffffffff))overlay=1;else *c=primary;}
 fprintf(stderr,"original_GetFileAttributesA callsite=0x%llx path=%s result=0x%llx LastError=%u status=%d writable_data_overlay=%u\\n",(unsigned long long)pc,text,(unsigned long long)c->r[0],c->last_error,rc,overlay);
 return rc;
}
"""+'static uint64_t module_a_borrow_count,')
    source = replace_once(source, 'case UINT64_C(0x70010000a0):return child_create_directory(c);', 'case UINT64_C(0x70010000a0):return child_create_directory(c);\ncase UINT64_C(0x70010005b0):return child_file_attributes_plain(c);')
    # Post-prefix writer profile: GENERIC_WRITE+CREATE_ALWAYS only under the per-run LocalAppData/Documents mappings
    # (disjoint from the Game read registry checked by check_read_trace), own token range, explicit open-conflict stops.
    source = replace_once(source, 'static uint64_t module_a_borrow_count,', r''+"""static SeFile64 child_writer_files;static int child_writer_ready;static SeFolder64 child_writer_mappings[2];static SeFolders64 child_writer_folders;
static int child_writer_setup(void){
 if(child_writer_ready)return 0;child_writer_mappings[0]=folder_mappings[0];child_writer_mappings[1]=folder_mappings[1];
 child_writer_folders=(SeFolders64){child_writer_mappings,2,SE_FOLDER_ASCII_CASEFOLD};
 if(se_file64_setup(&child_writer_files,&child_writer_folders))return -1;child_writer_files.writable=1;child_writer_files.guest_cwd=platform_attributes.guest_cwd;child_writer_files.sequence=UINT64_C(0x40000000);child_writer_ready=1;return 0;
}
static int child_writer_token(uint64_t token){return child_writer_ready&&se_file64_index(&child_writer_files,token)>=0;}
static int child_create_file_any(SeCpu*c){
 if(!child_dispatch_armed||(uint32_t)se_winarg(c,1)!=UINT32_C(0x40000000))return fixture_file_call(c,0);
 if(child_writer_setup())return c->error=SE_TRAP;
 uint64_t pc=c->rip,pointer=se_winarg(c,0);char text[160]={0};for(unsigned i=0;i<159;++i){SeCpu probe=*c;probe.error=0;char ch=(char)se_load(&probe,pointer+i,1);if(probe.error||!ch)break;text[i]=ch;}
 unsigned disposition=(unsigned)se_winarg(c,4);int rc=se_create_file_a_import(c,&child_writer_files);
 fprintf(stderr,"original_file_write_open callsite=0x%llx path=%s disposition=%u result=0x%llx LastError=%u status=%d writer_profile=LocalAppData_Documents\\n",(unsigned long long)pc,text,disposition,(unsigned long long)c->r[0],c->last_error,rc);
 return rc;
}
static int child_create_file_w(SeCpu*c){
 /* round21:se64-vb-createdira CreateFileW route: the saves2 scoped save-profile backend
 * * (se_create_file_w_import, new (SeCpu*,SeFile64*) signature) now gets the writer registry:
 * * the same per-run LocalAppData/Documents mappings, casefold and declared logical cwd as the
 * * CreateFileA writer route. Unarmed (strict prefix) keeps the explicit stop of the old route. */
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=UINT64_C(0x70010003c0);return c->error=SE_TARGET;}
 if(child_writer_setup())return c->error=SE_TRAP;
 uint64_t pc=c->rip;int rc=se_create_file_w_import(c,&child_writer_files);
 fprintf(stderr,"original_file_wide_open callsite=0x%llx result=0x%llx LastError=%u status=%d save_profile_scoped=1\\n",(unsigned long long)pc,(unsigned long long)c->r[0],c->last_error,rc);
 return rc;
}
static int child_write_file(SeCpu*c){
 uint64_t token=se_winarg(c,0);if(!child_dispatch_armed||!child_writer_token(token)){c->rip=UINT64_C(0x70010003e0);return c->error=SE_TARGET;}
 uint32_t count=(uint32_t)se_winarg(c,2);int rc=se_write_file_import(c,&child_writer_files);
 fprintf(stderr,"original_file_write handle=0x%llx requested=%u result=%llu LastError=%u status=%d\\n",(unsigned long long)token,count,(unsigned long long)c->r[0],c->last_error,rc);return rc;
}
static int child_flush_file(SeCpu*c){
 uint64_t token=se_winarg(c,0);if(!child_dispatch_armed||!child_writer_token(token)){c->rip=UINT64_C(0x70010004b0);return c->error=SE_TARGET;}
 int rc=se_flush_file_buffers_import(c,&child_writer_files);fprintf(stderr,"original_file_flush handle=0x%llx result=%llu LastError=%u status=%d\\n",(unsigned long long)token,(unsigned long long)c->r[0],c->last_error,rc);return rc;
}
static int child_fgets(SeCpu*c){
 if(!child_dispatch_armed){c->rip=UINT64_C(0x7001001b80);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,token=se_winarg(c,2);uint32_t count=(uint32_t)se_winarg(c,1);int rc=se_fgets_import(c,&plugin_streams);
 fprintf(stderr,"original_fgets callsite=0x%llx stream=0x%llx count=%u result=0x%llx status=%d\\n",(unsigned long long)pc,(unsigned long long)token,count,(unsigned long long)c->r[0],rc);return rc;
}
static int child_fclose(SeCpu*c){
 if(!child_dispatch_armed){c->rip=UINT64_C(0x7001001ba0);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,token=se_winarg(c,0);int rc=se_fclose_import(c,&plugin_streams);
 fprintf(stderr,"original_fclose callsite=0x%llx stream=0x%llx result=0x%llx status=%d\\n",(unsigned long long)pc,(unsigned long long)token,(unsigned long long)c->r[0],rc);return rc;
}
/* Post-prefix SRW locks; thunk order Initialize/ReleaseExclusive/ReleaseShared/AcquireExclusive/AcquireShared/TryExclusive/TryShared. */
static int child_srwlock(SeCpu*c,unsigned index){
 static const unsigned ops[7]={SE_SRW_INIT64,SE_SRW_RELEASE_EXCLUSIVE64,SE_SRW_RELEASE_SHARED64,SE_SRW_ACQUIRE_EXCLUSIVE64,SE_SRW_ACQUIRE_SHARED64,SE_SRW_TRY_EXCLUSIVE64,SE_SRW_TRY_SHARED64};
 uint64_t thunk=UINT64_C(0x70010006c0)+16*index;if(!child_dispatch_armed||index>6){c->rip=thunk;return c->error=SE_TARGET;}
 uint64_t pc=c->rip,lock=se_winarg(c,0);int rc=se_srwlock_import64(c,c->execution_context,ops[index]);
 if(!rc&&(index==1||index==2)&&c->execution_context&&se_execution_handoff(c,c->execution_context,0))return c->error;static unsigned logs;
 if(logs++<32||rc)fprintf(stderr,"original_srwlock callsite=0x%llx op=%u lock=0x%llx result=%llu status=%d\\n",(unsigned long long)pc,index,(unsigned long long)lock,(unsigned long long)c->r[0],rc);
 if(rc&&!c->error)c->error=rc;if(rc)c->rip=c->rip==pc?thunk:c->rip;return rc;
}
/* GetThreadId(GetCurrentThread()) identity provider for the thread registry
 * (threads.h): per-caller resolution on the calling native thread, same value the
 * GetCurrentThreadId route reports (children: TEB ClientId, which equals the
 * DWORD CreateThread reported; main: fixture id). */
static uint64_t child_thread_id_provider(void*raw){(void)raw;return child_current_cpu?se_load(child_current_cpu,child_current_cpu->gs_base+0x48,8):fixture_thread(NULL);}
static int child_get_thread_id(SeCpu*c){
 /* Registry handles return the CreateThread DWORD; the GetCurrentThread
  * pseudo-handle (-2) resolves to the calling thread's id through the
  * identity provider installed on the registry after setup. */
 uint64_t h=se_winarg(c,0);if(!child_dispatch_armed){c->rip=UINT64_C(0x7001000730);return c->error=SE_TARGET;}
 uint64_t pc=c->rip;int rc=se_thread_import(c,&guest_threads.native,SE_THREAD_GET_ID);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_GetThreadId callsite=0x%llx handle=0x%llx result=%llu LastError=%u status=%d\\n",(unsigned long long)pc,(unsigned long long)h,(unsigned long long)c->r[0],c->last_error,rc);return rc;
}
static uint64_t fixture_time(void *p);
static SeAdvancingClock64 child_xtime_clock;
static int child_xtime_ticks(SeCpu*c){
 /* Post-prefix MSVCP140 _Xtime_get_ticks: fixture wall time anchor advancing with native monotonic time. */
 if(!child_dispatch_armed){c->rip=UINT64_C(0x7001001530);return c->error=SE_TARGET;}
 uint64_t ft;if(se_advancing_filetime64(&child_xtime_clock,((UINT64_C(1793113200)+UINT64_C(11644473600))*UINT64_C(10000000)),&ft))return c->error=SE_TARGET;
 uint64_t pc=c->rip;int rc=se_xtime_get_ticks_import64(c,ft);static unsigned logs;
 if(logs++<8||rc)fprintf(stderr,"original_Xtime_get_ticks callsite=0x%llx filetime=%llu ticks=%lld status=%d advancing_anchored_profile=1\\n",(unsigned long long)pc,(unsigned long long)ft,(long long)c->r[0],rc);return rc;
}
/* Post-prefix MSVCP UTC: declared cold-profile wall time 1793113200 (2026-10-27T15:00Z, same as time()) as FILETIME.
 * The prefix oracle's GetSystemTimeAsFileTime fixture value (~year 29800) overflows MS STL tick*100 nanosecond math. */
#define CHILD_DECLARED_UTC_FILETIME ((UINT64_C(1793113200)+UINT64_C(11644473600))*UINT64_C(10000000))
static int child_utc_clock(void*p,uint64_t*out){(void)p;return se_advancing_filetime64(&child_xtime_clock,CHILD_DECLARED_UTC_FILETIME,out);}
static int child_thrd_sleep(SeCpu*c){
 /* MSVCP140 _Thrd_sleep: absolute UTC xtime on the same advancing fixture clock as _Xtime_get_ticks. */
 if(!child_dispatch_armed||!c->execution_context){c->rip=UINT64_C(0x7001001560);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,xt=se_winarg(c,0);int64_t sec=0;int32_t nsec=0;{SeCpu p=*c;p.error=0;sec=(int64_t)se_load(&p,xt,8);nsec=(int32_t)(uint32_t)se_load(&p,xt+8,4);}
 int rc=se_thrd_sleep_import64(c,c->execution_context,child_utc_clock,NULL);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_Thrd_sleep callsite=0x%llx sec=%lld nsec=%d status=%d advancing_anchored_profile=1\\n",(unsigned long long)pc,(long long)sec,nsec,rc);
 if(rc&&c->rip==pc)c->rip=UINT64_C(0x7001001560);return rc;
}
static int child_cxx_throw(SeCpu*c){
 /* Diagnostic explicit stop: unwinding/catch is not implemented; log the thrown C++ types. */
 char names[8][128];unsigned n=0;uint64_t object=se_winarg(c,0),info=se_winarg(c,1),ret=0;{SeCpu p=*c;p.error=0;ret=se_load(&p,c->r[4],8);}
 int ok=se_cxx_throw_types64(c,UINT64_C(0x140000000),info,names,8,&n);
 fprintf(stderr,"original_CxxThrowException_stop return=0x%llx object=0x%llx throwinfo=0x%llx decode=%d types=%u",(unsigned long long)ret,(unsigned long long)object,(unsigned long long)info,ok,n);
 for(unsigned i=0;i<n;++i)fprintf(stderr," %s",names[i]);fputc('\\n',stderr);
 c->rip=UINT64_C(0x7001001690);return c->error=SE_TARGET;
}
static int child_file_close(SeCpu*c){
 uint64_t token=se_winarg(c,0);if(!child_writer_token(token))return fixture_file_call(c,3);
 int rc=se_file_close_handle_import(c,&child_writer_files);fprintf(stderr,"original_file_write_close handle=0x%llx result=%llu status=%d\\n",(unsigned long long)token,(unsigned long long)c->r[0],rc);return rc;
}
"""+'static uint64_t module_a_borrow_count,')
    source = replace_once(source, 'case UINT64_C(0x70010004a0):return fixture_file_call(c,0);', 'case UINT64_C(0x70010004a0):return child_create_file_any(c);\ncase UINT64_C(0x70010003e0):return child_write_file(c);\ncase UINT64_C(0x70010004b0):return child_flush_file(c);\ncase UINT64_C(0x7001001b80):return child_fgets(c);\ncase UINT64_C(0x7001001ba0):return child_fclose(c);\ncase UINT64_C(0x7001001bd0):case UINT64_C(0x7001001c00):case UINT64_C(0x7001001c60):case UINT64_C(0x7001001c70):case UINT64_C(0x7001001cb0):case UINT64_C(0x7001001cc0):case UINT64_C(0x7001001cd0):case UINT64_C(0x7001001d50):case UINT64_C(0x7001001d70):case UINT64_C(0x7001001d80):case UINT64_C(0x7001001da0):case UINT64_C(0x7001001db0):case UINT64_C(0x7001001de0):case UINT64_C(0x7001001df0):case UINT64_C(0x7001001e10):case UINT64_C(0x7001001c10):case UINT64_C(0x7001001c80):case UINT64_C(0x7001001d90):case UINT64_C(0x7001001dd0):case UINT64_C(0x7001001e00):case UINT64_C(0x70010021d0):case UINT64_C(0x7001002200):return child_stdio_call(c,target);\ncase UINT64_C(0x70010021f0):return child_mutate_call(c,target,6);\ncase UINT64_C(0x70010006c0):return child_srwlock(c,0);\ncase UINT64_C(0x70010006d0):return child_srwlock(c,1);\ncase UINT64_C(0x70010006e0):return child_srwlock(c,2);\ncase UINT64_C(0x70010006f0):return child_srwlock(c,3);\ncase UINT64_C(0x7001000700):return child_srwlock(c,4);\ncase UINT64_C(0x7001000710):return child_srwlock(c,5);\ncase UINT64_C(0x7001000720):return child_srwlock(c,6);\ncase UINT64_C(0x7001000730):return child_get_thread_id(c);\ncase UINT64_C(0x70010001f0):return child_dispatch_armed?se_is_debugger_present_import64(c):(c->error=SE_TARGET);\ncase UINT64_C(0x7001001530):return child_xtime_ticks(c);\ncase UINT64_C(0x7001001560):return child_thrd_sleep(c);\ncase UINT64_C(0x7001001690):return child_cxx_throw(c);\ncase UINT64_C(0x7001000c40):return child_dispatch_armed?se_cocreateguid_import64(c):(c->error=SE_TARGET);')
    source = replace_once(source, 'if(se_winarg(c,0)>=SE_FILE64_BASE&&se_winarg(c,0)<=SE_FILE64_BASE+UINT32_MAX)return fixture_file_call(c,3);', 'if(se_winarg(c,0)>=SE_FILE64_BASE&&se_winarg(c,0)<=SE_FILE64_BASE+UINT32_MAX)return child_file_close(c);')
    winhttp_wrap=r"""static SeWinHttp child_winhttp;static pthread_once_t child_winhttp_once=PTHREAD_ONCE_INIT;static int child_winhttp_ready;
static void child_winhttp_init(void){child_winhttp_ready=!se_winhttp_setup(&child_winhttp);}
/* Post-prefix WINHTTP offline profile; thunks 0x7001000f40..0x7001001010 in IAT order. */
/* One persistent WinHTTP pool thread delivers every async callback in submission order
 * (a thread per delivery exhausted guest thread slots under the game's retry loop). */
static pthread_mutex_t child_wh_queue_lock=PTHREAD_MUTEX_INITIALIZER;static pthread_cond_t child_wh_queue_cond=PTHREAD_COND_INITIALIZER;
static uint64_t child_wh_queue[1024];static unsigned child_wh_head,child_wh_tail;static int child_wh_pool_started;
static int child_winhttp_deliver(SeCpu*c){
 if(!child_dispatch_armed||!child_winhttp_ready){c->rip=UINT64_C(0x7012000000);return c->error=SE_TARGET;}
 uint64_t rsp=c->r[4];
 for(;;){
  uint64_t event=c->r[1];int rc=se_winhttp_deliver64(c,&child_winhttp);static unsigned logs;
  if(logs++<32||rc)fprintf(stderr,"original_WinHttp_callback_delivered event=%llu status=0x200000 result=API_SEND_REQUEST error=12007 rc=%d offline_profile=1 pool_thread=1\n",(unsigned long long)event,rc);
  if(rc)return rc;
  SeExecutionTurn*turn=c->execution_context;if(!turn||se_execution_leave(turn))return c->error=SE_TARGET;
  pthread_mutex_lock(&child_wh_queue_lock);while(child_wh_head==child_wh_tail)pthread_cond_wait(&child_wh_queue_cond,&child_wh_queue_lock);
  event=child_wh_queue[child_wh_head++%1024u];pthread_mutex_unlock(&child_wh_queue_lock);
  if(se_execution_enter(turn))return c->error=SE_TARGET;se_execution_refresh(c,turn);
  c->r[4]=rsp;c->r[1]=event;c->rip=UINT64_C(0x7012000000);
 }
}
static int child_winhttp_call(SeCpu*c,uint64_t thunk){
 static const char*const names[14]={"WriteData","ReadData","CloseHandle","QueryDataAvailable","Connect","SetOption","SetStatusCallback","SetTimeouts","Open","OpenRequest","AddRequestHeaders","QueryHeaders","ReceiveResponse","SendRequest"};
 unsigned index=(unsigned)((thunk-UINT64_C(0x7001000f40))/16);
 if(!child_dispatch_armed||index>13||pthread_once(&child_winhttp_once,child_winhttp_init)||!child_winhttp_ready){c->rip=thunk;return c->error=SE_TARGET;}
 uint64_t pc=c->rip,a0=se_winarg(c,0),a1=se_winarg(c,1),a2=se_winarg(c,2);if(c->error)return c->error;int rc;SeWinHttp*s=&child_winhttp;
 switch(index){
 case 0:rc=se_winhttp_write_data_import(c,s);break;case 1:rc=se_winhttp_read_data_import(c,s);break;case 2:rc=se_winhttp_close_handle_import(c,s);break;
 case 3:rc=se_winhttp_query_data_available_import(c,s);break;case 4:rc=se_winhttp_connect_import(c,s);break;case 5:rc=se_winhttp_set_option_import(c,s);break;
 case 6:rc=se_winhttp_set_status_callback_import(c,s);break;case 7:rc=se_winhttp_set_timeouts_import(c,s);break;case 8:rc=se_winhttp_open_import(c,s);break;
 case 9:rc=se_winhttp_open_request_import(c,s);break;case 10:rc=se_winhttp_add_request_headers_import(c,s);break;case 11:rc=se_winhttp_query_headers_import(c,s);break;
 case 12:rc=se_winhttp_receive_response_import(c,s);break;default:rc=se_winhttp_send_request_import(c,s);break;}
 if(!rc&&index==13&&s->last_event>=0){ /* async REQUEST_ERROR: deliver on a separate guest thread (WinHTTP worker) */
  SeExecutionTurn*turn=c->execution_context;uint64_t h=0;
  if(child_wh_pool_started){pthread_mutex_lock(&child_wh_queue_lock);if(child_wh_tail-child_wh_head<1024u){child_wh_queue[child_wh_tail++%1024u]=(uint64_t)s->last_event;h=1;pthread_cond_signal(&child_wh_queue_cond);}pthread_mutex_unlock(&child_wh_queue_lock);}
  else{h=turn&&turn->held?se_guest_thread_create(c,turn,&guest_threads,0,0,UINT64_C(0x7012000000),(uint64_t)s->last_event,0,0):0;if(h)child_wh_pool_started=1;}
  static unsigned async_logs;if(async_logs++<64||!h||c->error){fprintf(stderr,"original_WinHttp_async_delivery event=%d thread=0x%llx status=%d\n",s->last_event,(unsigned long long)h,c->error);se64_log_tick64();}
  if(!h){c->rip=thunk;return c->error=c->error?c->error:SE_TARGET;}}
 static unsigned logs;if(logs++<64||rc)fprintf(stderr,"original_WinHttp%s callsite=0x%llx a0=0x%llx a1=0x%llx a2=0x%llx result=0x%llx LastError=%u status=%d offline_profile=1\n",names[index],(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)a1,(unsigned long long)a2,(unsigned long long)c->r[0],c->last_error,rc);
 if(rc&&c->rip==pc)c->rip=thunk;return rc;
}
"""
    ini_write_wrap=r"""static int child_ini_write(SeCpu*c){
 /* WritePrivateProfileStringA on the writable LocalAppData/Documents mappings only. */
 if(!child_dispatch_armed||child_writer_setup()){c->rip=UINT64_C(0x7001000610);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,g[4];char t[4][96];for(unsigned k=0;k<4;++k){g[k]=se_winarg(c,k);t[k][0]=0;SeCpu p=*c;p.error=0;if(g[k])for(unsigned i=0;i<95;++i){t[k][i]=(char)se_load(&p,g[k]+i,1);if(p.error){t[k][i]=0;break;}if(!t[k][i])break;t[k][i+1]=0;}}
 int rc=se_ini_write_string_a_import(c,&child_writer_folders);static unsigned logs;
 if(logs++<64||rc)fprintf(stderr,"original_WritePrivateProfileStringA callsite=0x%llx section=%s key=%s value=%s file=%s result=%llu LastError=%u status=%d writable_profile=1\n",(unsigned long long)pc,t[0],g[1]?t[1]:"(NULL)",g[2]?t[2]:"(NULL)",t[3],(unsigned long long)c->r[0],c->last_error,rc);
 if(rc&&c->rip==pc)c->rip=UINT64_C(0x7001000610);return rc;
}
static int child_ini_read_int(SeCpu*c){
 /* Post-prefix GetPrivateProfileIntA: the same native INI integer profile and
  * per-run LocalAppData/Documents roots as the recorded prefix fixture, but
  * uncapped (the fixture's 8192-row recording budget is prefix-only) and
  * logged like every other armed route. Unarmed calls keep fixture_ini_integer. */
 if(!child_dispatch_armed){c->rip=UINT64_C(0x70010005f0);return c->error=SE_TARGET;}
 uint64_t pc=c->rip;int rc=se_ini_int_a_import(c,&folder_state);static unsigned logs;
 if(logs++<64||rc)fprintf(stderr,"original_GetPrivateProfileIntA callsite=0x%llx result=%llu status=%d native_ini_profile=1\\n",(unsigned long long)pc,(unsigned long long)c->r[0],rc);
 if(rc&&c->rip==pc)c->rip=UINT64_C(0x70010005f0);return rc;
}
static int child_ini_read_string(SeCpu*c){
 /* Post-prefix GetPrivateProfileStringA: same native profile/roots as the
  * prefix fixture, uncapped; missing-file default+LastError 2 and the
  * nSize-1 truncation rule come from the verified ini_string_value64.h. */
 if(!child_dispatch_armed){c->rip=UINT64_C(0x7001000600);return c->error=SE_TARGET;}
 uint64_t pc=c->rip;int rc=se_ini_string_a_import(c,&folder_state);static unsigned logs;
 if(logs++<64||rc)fprintf(stderr,"original_GetPrivateProfileStringA callsite=0x%llx result=%llu LastError=%u status=%d native_ini_profile=1\\n",(unsigned long long)pc,(unsigned long long)c->r[0],c->last_error,rc);
 if(rc&&c->rip==pc)c->rip=UINT64_C(0x7001000600);return rc;
}
"""
    geo_wrap=r"""static int child_geo(SeCpu*c,int info){
 /* Declared location profile United States (GeoID 244); other classes/types stop. */
 uint64_t thunk=info?UINT64_C(0x70010006a0):UINT64_C(0x70010006b0);if(!child_dispatch_armed){c->rip=thunk;return c->error=SE_TARGET;}
 uint64_t pc=c->rip,a0=se_winarg(c,0),a1=se_winarg(c,1),a3=se_winarg(c,3);int rc=info?se_get_geo_info_w_import(c):se_get_user_geo_id_import(c);
 fprintf(stderr,"original_%s callsite=0x%llx a0=0x%llx a1=0x%llx cch=%llu result=%llu status=%d declared_geo_profile=US\n",info?"GetGeoInfoW":"GetUserGeoID",(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)a1,(unsigned long long)a3,(unsigned long long)c->r[0],rc);
 if(rc&&c->rip==pc)c->rip=thunk;return rc;
}
"""
    perf_wrap=r"""static uint64_t fixture_counter(void *p);
static SeAdvancingCounter64 child_perf_counter={.gate=PTHREAD_MUTEX_INITIALIZER};
static int child_perf(SeCpu*c,uint64_t target){
 /* Post-prefix: QPC/_Query_perf_counter advance from the prefix fixture counter with native ns; frequency 1e9. */
 int counter=target==UINT64_C(0x70010003b0)||target==UINT64_C(0x7001001540);uint64_t value=SE_PERF_FREQUENCY64;
 if(counter&&se_advancing_counter64(&child_perf_counter,se_perf_post_prefix_anchor64(fixture_counter(NULL)),&value)){fprintf(stderr,"original_perf_stop target=0x%llx anchor=0x%llx\\n",(unsigned long long)target,(unsigned long long)fixture_counter(NULL));c->rip=target;return c->error=SE_TARGET;}
 uint64_t pc=c->rip;int rc=target<UINT64_C(0x7001001000)?se_kernel_perf_import64(c,value):se_msvcp_perf_import64(c,value);static unsigned logs;
 if(logs++<8||rc)fprintf(stderr,"original_perf target=0x%llx callsite=0x%llx value=%llu status=%d advancing_anchored_profile=1\n",(unsigned long long)target,(unsigned long long)pc,(unsigned long long)value,rc);
 if(rc&&c->rip==pc)c->rip=target;return rc;
}
"""
    galaxy_wrap=r"""static unsigned child_galaxy_uninitialized_ticks;
static int child_galaxy_process_data(SeCpu*c){
 /* Galaxy64.dll ?ProcessData@api@galaxy@@YAXXZ before any Init: the shipped DLL
  * checks its initialized flag first (0x1800c8ddf) and only records an
  * InvalidState error for GetError, then returns. Declared profile: no effect,
  * VOID return; GetError/Init and every other Galaxy export still stop. */
 return se_galaxy_process_data64(c,&child_galaxy_uninitialized_ticks,child_dispatch_armed,UINT64_C(0x7001001060));
}
"""
    from redist64 import REDIST
    redist_cases=''.join(f'case UINT64_C({t:#x}):*image={k};*impl=UINT64_C({i:#x});return "{n}";' for k,r in enumerate(REDIST) for t,(i,n) in sorted(r['thunks'].items()))
    redist_specs=','.join('{"SE64_REDIST_%s_IMAGE",UINT64_C(%#x),UINT64_C(%#x)}'%(r['name'].rsplit('.',1)[0].upper(),r['image_base'],r['size_of_image']) for r in REDIST)
    redist_wrap=r'''static const struct{const char*env;uint64_t base,size;}child_redist_specs[]={REDIST_SPECS};
static uint8_t*child_redist_images[sizeof child_redist_specs/sizeof child_redist_specs[0]];static unsigned child_redist_logged;
static const char*child_redist_thunk(uint64_t target,unsigned*image,uint64_t*impl){switch(target) {REDIST_CASES default:return NULL;}}
static int child_redist_jump(SeCpu*c,uint64_t target){
 /* Import thunk -> original redistributable DLL entry (pinned, tools/se64/redist64.py), as the
  * IAT JMP would: the caller's return address stays on the stack and the original body RETs.
  * Each image is mapped read-only into the shared process space on first use, after the prefix. */
 SeExecutionTurn*turn=c->execution_context;unsigned k=0;uint64_t impl=0;const char*name=child_redist_thunk(target,&k,&impl);
 if(!child_dispatch_armed||!name||!turn||!turn->held||turn->space!=main_guest_turn.space||c->error){c->rip=target;return c->error?c->error:(c->error=SE_TARGET);}
 if(!child_redist_images[k]){
  const char*path=getenv(child_redist_specs[k].env);FILE*f=path?fopen(path,"rb"):NULL;const uint64_t size=child_redist_specs[k].size,base=child_redist_specs[k].base;
  uint8_t*image=f?malloc(size):NULL;int ok=image&&fread(image,1,size,f)==size&&fgetc(f)==EOF;if(f)fclose(f);
  if(!ok){free(image);fprintf(stderr,"redist_image_unavailable env=%s path=%s\n",child_redist_specs[k].env,path?path:"(unset)");c->rip=target;return c->error=SE_TARGET;}
  SeHeap*h=turn->space;if(se_heap_map(c,h,base,size,image,0)){free(image);fprintf(stderr,"redist_map_failed env=%s\n",child_redist_specs[k].env);c->rip=target;return c->error;}
  pthread_rwlock_wrlock(&h->regions_gate);h->regions[h->count-1].writable=0;se_regions_unlock64(&h->regions_gate);se_execution_refresh(c,turn);child_redist_images[k]=image;
  fprintf(stderr,"redist_mapped env=%s base=0x%llx size=0x%llx readonly=1\n",child_redist_specs[k].env,(unsigned long long)base,(unsigned long long)size);
 }
 if(child_redist_logged<64){++child_redist_logged;fprintf(stderr,"redist_jump import=%s thunk=0x%llx impl=0x%llx\n",name,(unsigned long long)target,(unsigned long long)impl);}
 c->rip=impl;return SE_TAIL_PENDING;
}
'''.replace('REDIST_CASES',redist_cases).replace('REDIST_SPECS',redist_specs)
    source = replace_once(source, 'static int child_file_close(SeCpu*c){', winhttp_wrap+ini_write_wrap+geo_wrap+perf_wrap+galaxy_wrap+redist_wrap+'static int child_file_close(SeCpu*c){')
    routes21_wrap=r'''
/* round21:se64-glm-routes - routing of already-contracted import headers
 * (thread_misc64, wait_multi64, winmm_time64, crt_time64, win_time64,
 * kernel_misc64, file_mutate64, object_names64, registry64, modulepath64,
 * window_state64, input_state64, ws2_32_64). Every wrapper is post-prefix
 * only: unarmed turns keep the byte-identical SE_TARGET stop at the import. */
static int child_routes_gate(SeCpu*c,uint64_t thunk){
 SeExecutionTurn*turn=c->execution_context;
 if(!child_dispatch_armed||!turn||!turn->held){c->rip=thunk;return c->error=SE_TARGET;}
 return 0;
}
/* thread_misc64.h: GetExitCodeThread/SuspendThread/TerminateThread/SwitchToThread/
 * SleepEx/SetThreadAffinityMask/SetThreadIdealProcessor/_beginthreadex.
 * TerminateThread keeps its explicit stop (asynchronous guest-thread kill is
 * not modeled) but is now named and logged instead of the dispatch default;
 * se64-glm-fatalstops additionally prints the labelled fatal line (caller
 * RIP, guest tid, LastError/errno, top 16 stack returns) before the stop. */
static SeThreadPolicy child_thread_policy;static int child_thread_policy_ready;
static int child_thread_misc(SeCpu*c,uint64_t thunk,unsigned api){
 if(child_routes_gate(c,thunk)){if(api==7)se64_fatalstop64(c,"TerminateThread");return c->error;}
 if(!child_thread_policy_ready){if(se_thread_policy_setup(&child_thread_policy))return c->error=SE_TRAP;child_thread_policy_ready=1;}
 SeExecutionTurn*turn=c->execution_context;uint64_t pc=c->rip,a0=se_winarg(c,0);if(c->error)return c->error;int rc;
 if(api==7)se64_fatalstop64(c,"TerminateThread");
 switch (api){
 case 0:rc=se_get_exit_code_thread_import64(c,&guest_threads.native);break;
 case 1:rc=se_suspend_thread_import64(c);break;
 case 2:rc=se_switch_to_thread_import64(c,turn);break;
 case 3:rc=se_sleep_ex_import64(c,turn);break;
 case 4:rc=se_thread_affinity_import64(c,&child_thread_policy,&guest_threads.native);break;
 case 5:rc=se_thread_ideal_processor_import64(c,&child_thread_policy,&guest_threads.native);break;
 case 7:rc=se_terminate_thread_import64(c);break;
 default:rc=se_beginthreadex_import64(c,turn,&guest_threads);break;
 }
 static const char*const names[8]={"GetExitCodeThread","SuspendThread","SwitchToThread","SleepEx","SetThreadAffinityMask","SetThreadIdealProcessor","_beginthreadex","TerminateThread"};
 static unsigned logs[8];if(logs[api]++<16||rc)fprintf(stderr,"original_%s callsite=0x%llx arg0=0x%llx result=0x%llx status=%d LastError=%u main=%d\n",names[api],(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)c->r[0],rc,c->last_error,turn==&main_guest_turn);
 if(rc==SE_TARGET)c->rip=thunk;return rc;
}
static int child_endthreadex(SeCpu*c){
 if(!child_dispatch_armed){se64_fatalstop64(c,"_endthreadex");c->rip=UINT64_C(0x70010018b0);return c->error=SE_TARGET;}
 uint64_t code=se_winarg(c,0);if(c->error)return c->error;
 uint64_t mutex_tid=0;if(se_mutex_thread_id64(c,&child_mutexes,&mutex_tid)){se64_fatalstop64(c,"_endthreadex");return c->error;}
 if(!se_mutex_can_exit64(&child_mutexes,mutex_tid)){se64_fatalstop64(c,"_endthreadex");return c->error=SE_TARGET;}
 se64_fatalstop64(c,"_endthreadex");
 fprintf(stderr,"child_import _endthreadex code=0x%llx\n",(unsigned long long)code);
 return se_endthreadex_import64(c);
}
/* wait_multi64.h: WaitForMultipleObjects over events/semaphores/threads/mutexes.
 * se64-glm-k32sema: Win64 order RCX=nCount, RDX=lpHandles, R8=bWaitAll, R9=ms
 * (the sync-record pre-read used to load the handle array from arg0). */
static int child_wait_multi(SeCpu*c){
 if(child_routes_gate(c,UINT64_C(0x7001000550)))return c->error;
 SeExecutionTurn*turn=c->execution_context;uint64_t pc=c->rip,count=se_winarg(c,0),ptr=se_winarg(c,1),wait_all=se_winarg(c,2),ms=se_winarg(c,3);if(c->error)return c->error;
 uint64_t handles[64]={0};unsigned nh=(unsigned)(count>64?64:count);for(unsigned i=0;i<nh;++i){handles[i]=se_load(c,ptr+8*i,8);if(c->error)return c->error;}
 se64_sync_record_at(c,pc,SE64_SYNC_WAIT_IN,handles,nh,ms,0,(uint32_t)wait_all,0);
 int rc=se_execution_wait_multi_import64(c,turn,&events,&semaphores,&guest_threads.native,&child_mutexes);
 se64_sync_record_at(c,pc,SE64_SYNC_WAIT_OUT,handles,nh,ms,c->r[0],(uint32_t)wait_all,0);static unsigned logs;
 if(logs++<32||rc)fprintf(stderr,"original_WaitForMultipleObjects callsite=0x%llx count=%llu wait_all=%llu ms=%llu result=0x%llx status=%d LastError=%u main=%d\n",(unsigned long long)pc,(unsigned long long)count,(unsigned long long)wait_all,(unsigned long long)ms,(unsigned long long)c->r[0],rc,c->last_error,turn==&main_guest_turn);
 if(rc==SE_TARGET)c->rip=UINT64_C(0x7001000550);return rc;
}
/* winmm_time64.h: timeGetTime on the same CLOCK policy as GetTickCount;
 * timeBegin/EndPeriod keep the balanced per-period reference count only. */
static SeWinmmPeriods64 child_winmm_periods;
static int child_winmm(SeCpu*c,uint64_t thunk,unsigned api){
 if(child_routes_gate(c,thunk))return c->error;
 uint64_t pc=c->rip,a0=se_winarg(c,0);if(c->error)return c->error;int rc;
 switch (api){
 case 0:rc=se_winmm_time_get_time_import(c,se_posix_tickcount32,NULL);break;
 case 1:rc=se_winmm_time_begin_period_import(c,&child_winmm_periods);break;
 default:rc=se_winmm_time_end_period_import(c,&child_winmm_periods);break;
 }
 static const char*const names[3]={"timeGetTime","timeBeginPeriod","timeEndPeriod"};
 static unsigned logs[3];if(logs[api]++<16||rc)fprintf(stderr,"original_%s callsite=0x%llx arg0=%llu result=0x%llx status=%d LastError=%u\n",names[api],(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)c->r[0],rc,c->last_error);
 if(rc==SE_TARGET)c->rip=thunk;return rc;
}
/* Declared advancing wall clock (same anchor as _Xtime_get_ticks) for
 * GetLocalTime/_ftime64: seconds + milliseconds since the Unix epoch. */
static const SeWallLive64 child_wall_live={child_utc_clock,NULL};
static int child_wall_milli(void*state,uint64_t*seconds,uint32_t*millis){
 (void)state;return se_wall_live_milli64((void*)&child_wall_live,seconds,millis);
}
/* crt_time64.h: per-thread struct tm cells in the shared process space. */

static int child_crt_time_state(SeCpu*c,SeCrtTime64*out){
 SeExecutionTurn*turn=c->execution_context;unsigned index=0;
 if(turn&&turn!=&main_guest_turn){
  for(unsigned i=0;i<SE_THREAD_MAX;++i)if(&guest_threads.slots[i].turn==turn){index=i+1;break;}
  if(!index||!turn->held||!turn->space)return c->error=SE_TARGET;
 }
 if(!child_tm_ready){SeExecutionTurn*owner=index?turn:&main_guest_turn;if(!owner->space)return c->error=SE_TARGET;
  if(se_heap_map(c,owner->space,UINT64_C(0x7e60000000),sizeof(child_tm_cells),child_tm_cells,0))return c->error;child_tm_ready=1;}
 out->tm_gmt=UINT64_C(0x7e60000000)+128*(uint64_t)index;out->tm_local=out->tm_gmt+36;return 0;
}
static int child_gmtime_local(SeCpu*c,uint64_t thunk,int local){
 if(child_routes_gate(c,thunk))return c->error;
 SeCrtTime64 state;if(child_crt_time_state(c,&state))return c->error;
 uint64_t pc=c->rip;int rc=local?se_localtime64_import64(c,&state):se_gmtime64_import64(c,&state);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_%s callsite=0x%llx result=0x%llx status=%d UTC_no_dst_profile=1\n",local?"_localtime64":"_gmtime64",(unsigned long long)pc,(unsigned long long)c->r[0],rc);
 if(rc==SE_TARGET)c->rip=thunk;return rc;
}
static int child_ftime64(SeCpu*c){
 if(child_routes_gate(c,UINT64_C(0x70010022a0)))return c->error;
 uint64_t pc=c->rip;int rc=se_ftime64_import64(c,child_wall_milli,NULL);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original__ftime64 callsite=0x%llx result=0x%llx status=%d advancing_anchored_profile=1\n",(unsigned long long)pc,(unsigned long long)c->r[0],rc);
 if(rc==SE_TARGET)c->rip=UINT64_C(0x70010022a0);return rc;
}
/* win_time64.h: GetLocalTime (UTC profile == GetSystemTime). */
static int child_get_local_time(SeCpu*c){
 if(child_routes_gate(c,UINT64_C(0x7001000070)))return c->error;
 uint64_t pc=c->rip;int rc=se_get_local_time_import(c,child_wall_milli,NULL);static unsigned logs;
 if(logs++<8||rc)fprintf(stderr,"original_GetLocalTime callsite=0x%llx result=0x%llx status=%d advancing_anchored_profile=1\n",(unsigned long long)pc,(unsigned long long)c->r[0],rc);
 if(rc==SE_TARGET)c->rip=UINT64_C(0x7001000070);return rc;
}
/* kernel_misc64.h. */
static SeKernelMisc64 child_kernel_misc;static int child_kernel_misc_ready;
static int child_kernel_misc_setup(SeCpu*c){
 if(child_kernel_misc_ready)return 0;
 SeExecutionTurn*turn=c->execution_context;if(!turn||!turn->held||!turn->space)return c->error=SE_TARGET;
 static uint8_t page[4096];static const char text[]="\"Z:\\SE64\\Game\\SkyrimSE.exe\"";
 if(se_heap_map(c,turn->space,UINT64_C(0x7e30000000),sizeof(page),page,0))return c->error;
 memcpy(page,text,sizeof(text));
 child_kernel_misc.command_line=UINT64_C(0x7e30000000);child_kernel_misc.computer_name="SE64";child_kernel_misc.drive_root="Z:";child_kernel_misc.native_root=".";
 child_kernel_misc_ready=1;return 0;
}
static int child_kernel_misc_call(SeCpu*c,uint64_t thunk,unsigned api){
 if(child_routes_gate(c,thunk))return c->error;
 uint64_t pc=c->rip,a0=se_winarg(c,0);if(c->error)return c->error;int rc;
 switch (api){
 case 0:if(child_kernel_misc_setup(c))return c->error;rc=se_get_disk_free_space_ex_a_import(c,&child_kernel_misc);break;
 case 1:rc=se_get_current_process_import(c);break;
 case 2:if(child_kernel_misc_setup(c))return c->error;rc=se_get_command_line_a_import(c,&child_kernel_misc);break;
 case 3:if(child_kernel_misc_setup(c))return c->error;rc=se_get_computer_name_a_import(c,&child_kernel_misc);break;
 default:rc=se_is_processor_feature_present_import(c);break;
 }
 static const char*const names[5]={"GetDiskFreeSpaceExA","GetCurrentProcess","GetCommandLineA","GetComputerNameA","IsProcessorFeaturePresent"};
 static unsigned logs[5];if(logs[api]++<8||rc)fprintf(stderr,"original_%s callsite=0x%llx arg0=0x%llx result=0x%llx status=%d LastError=%u\n",names[api],(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)c->r[0],rc,c->last_error);
 if(rc==SE_TARGET)c->rip=thunk;return rc;
}
static int child_muldiv(SeCpu*c){
 if(child_routes_gate(c,UINT64_C(0x70010000d0)))return c->error;
 uint64_t pc=c->rip;int rc=se_muldiv_import(c);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_MulDiv callsite=0x%llx result=0x%llx status=%d\n",(unsigned long long)pc,(unsigned long long)c->r[0],rc);
 if(rc==SE_TARGET)c->rip=UINT64_C(0x70010000d0);return rc;
}
/* file_mutate64.h: mutations on the writable LocalAppData/Documents mappings;
 * handle metadata resolves the writer registry first, then the read registry. */
static int child_mutate_call(SeCpu*c,uint64_t thunk,unsigned api){
 if(child_routes_gate(c,thunk))return c->error;
 if(child_writer_setup())return c->error=SE_TRAP;
 SeFileMutate64 mutate={&child_writer_folders,platform_attributes.guest_cwd,&child_writer_files};
 uint64_t pc=c->rip,a0=se_winarg(c,0);if(c->error)return c->error;int rc;const char*name;
 switch (api){
 case 0:name="DeleteFileA";rc=se_delete_file_a_import(c,&mutate);break;
 case 1:name="MoveFileA";rc=se_move_file_a_import(c,&mutate);break;
 case 2:name="GetFullPathNameA";rc=se_get_full_path_name_a_import(c,platform_attributes.guest_cwd);break;
 case 3:{name="GetFileInformationByHandle";SeFile64*registry=child_writer_token(a0)?&child_writer_files:&native_files;rc=se_get_file_information_by_handle_import(c,registry);break;}
 case 4:{name="SetEndOfFile";SeFile64*registry=child_writer_token(a0)?&child_writer_files:&native_files;rc=se_set_end_of_file_import(c,registry);break;}
 case 6:{name="rename";SeCrt local;if(child_errno_crt(c,&local))return c->error;rc=se_rename_import64(c,&mutate,&local);break;}
 default:{name="_makepath_s";SeCrt local;if(child_errno_crt(c,&local))return c->error;rc=se_makepath_s_import(c,&local);break;}
 }
 static unsigned logs[7];if(logs[api]++<16||rc)fprintf(stderr,"original_%s callsite=0x%llx arg0=0x%llx result=0x%llx status=%d LastError=%u writer_mappings_and_read_handle_registry=1\n",name,(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)c->r[0],rc,c->last_error);
 if(rc==SE_TARGET)c->rip=thunk;return rc;
}
/* object_names64.h: named events/mutexes in one process-wide name table. */
static SeNames child_object_names;static int child_object_names_ready;
static int child_named_object(SeCpu*c,uint64_t thunk,unsigned api){
 if(child_routes_gate(c,thunk))return c->error;
 if(!child_object_names_ready){if(se_names_setup(&child_object_names))return c->error=SE_TRAP;child_object_names_ready=1;}
 uint64_t pc=c->rip,a0=se_winarg(c,0),a3=se_winarg(c,3);if(c->error)return c->error;int rc;
 switch (api){
 case 0:rc=se_create_event_w_import64(c,&events,&child_object_names);break;
 case 1:rc=se_open_event_a_import64(c,&child_object_names);break;
 default:rc=se_open_mutex_a_import64(c,&child_object_names);break;
 }
 static const char*const names[3]={"CreateEventW","OpenEventA","OpenMutexA"};
 static unsigned logs[3];if(logs[api]++<16||rc)fprintf(stderr,"original_%s callsite=0x%llx arg0=0x%llx name_arg=0x%llx result=0x%llx status=%d LastError=%u\n",names[api],(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)a3,(unsigned long long)c->r[0],rc,c->last_error);
 if(rc==SE_TARGET)c->rip=thunk;return rc;
}
/* semaphore.h + object_names64.h (se64-glm-k32sema): CreateSemaphoreA/W named
 * path through the SAME process-wide name table as CreateEventW/CreateMutexA
 * (job-system census: every original CreateSemaphoreA/W callsite is unnamed,
 * so armed unnamed creates keep the plain registry bit-identical; only a
 * non-NULL name pointer reaches the table). */
static int child_named_semaphore(SeCpu*c,uint64_t thunk,int wide){
 if(child_routes_gate(c,thunk))return c->error;
 if(!child_object_names_ready){if(se_names_setup(&child_object_names))return c->error=SE_TRAP;child_object_names_ready=1;}
 uint64_t pc=c->rip,initial=se_winarg(c,1),maximum=se_winarg(c,2),name=se_winarg(c,3);if(c->error)return c->error;
 int rc=wide?se_create_semaphore_w_import64(c,&semaphores,&child_object_names):se_create_semaphore_a_import64(c,&semaphores,&child_object_names);
 uint64_t created=c->r[0];
 se64_sync_record_at(c,pc,SE64_SYNC_CREATE_SEM,&created,1,maximum,created,(uint32_t)initial,(uint32_t)maximum);
 fprintf(stderr,"original_CreateSemaphore%c callsite=0x%llx name_arg=0x%llx result=0x%llx status=%d LastError=%u shared_name_registry=1\n",wide?'W':'A',(unsigned long long)pc,(unsigned long long)name,(unsigned long long)created,rc,c->last_error);
 if(rc==SE_TARGET)c->rip=thunk;return rc;
}
/* registry64.h: volatile per-process registry (no host registry access). */
static SeRegistry64 child_registry;
static int child_registry_call(SeCpu*c,uint64_t thunk,unsigned api){
 if(child_routes_gate(c,thunk))return c->error;
 uint64_t pc=c->rip;int rc;
 switch (api){
 case 0:rc=se_reg_create_key_ex_a_import(c,&child_registry);break;
 case 1:rc=se_reg_set_value_ex_a_import(c,&child_registry);break;
 case 2:rc=se_reg_query_value_ex_a_import(c,&child_registry);break;
 default:rc=se_reg_close_key_import(c,&child_registry);break;
 }
 static const char*const names[4]={"RegCreateKeyExA","RegSetValueExA","RegQueryValueExA","RegCloseKey"};
 static unsigned logs[4];if(logs[api]++<16||rc)fprintf(stderr,"original_registry function=%s callsite=0x%llx result=0x%llx status=%d LastError=%u volatile_process_profile=1\n",names[api],(unsigned long long)pc,(unsigned long long)c->r[0],rc,c->last_error);
 if(rc==SE_TARGET)c->rip=thunk;return rc;
}
/* modulepath64.h: _getcwd returns the declared logical cwd. */
static int child_getcwd(SeCpu*c){
 if(child_routes_gate(c,UINT64_C(0x7001001bf0)))return c->error;
 SeCrt local;if(child_errno_crt(c,&local))return c->error;
 static SeModulePath64 child_module_path;child_module_path.logical_cwd=platform_attributes.guest_cwd;
 uint64_t pc=c->rip,a0=se_winarg(c,0);if(c->error)return c->error;int rc=se_getcwd_import(c,&local,&child_module_path);static unsigned logs;
 if(logs++<8||rc)fprintf(stderr,"original__getcwd callsite=0x%llx buffer=0x%llx result=0x%llx status=%d\n",(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)c->r[0],rc);
 if(rc==SE_TARGET)c->rip=UINT64_C(0x7001001bf0);return rc;
}
/* setjmp64.h: vcruntime __intrinsic_setjmp/longjmp; unwinding longjmp (Frame!=0) stops. */
static int child_setjmp(SeCpu*c,int jump){
 uint64_t thunk=jump?UINT64_C(0x70010016c0):UINT64_C(0x7001001750);if(child_routes_gate(c,thunk))return c->error;
 uint64_t pc=c->rip,a0=se_winarg(c,0),a1=se_winarg(c,1);if(c->error)return c->error;
 int rc=jump?se_longjmp_import64(c):se_intrinsic_setjmp_import64(c);static unsigned logs;
 if(logs++<32||rc)fprintf(stderr,"original_%s callsite=0x%llx env=0x%llx arg1=0x%llx rip=0x%llx status=%d\n",jump?"longjmp":"__intrinsic_setjmp",(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)a1,(unsigned long long)c->rip,rc);
 if(rc==SE_TARGET)c->rip=thunk;return rc;
}
/* vcruntime64.h: MSVCP140 ?uncaught_exception@std@@YA_NXZ is the STL wrapper
 * over VCRUNTIME140 __uncaught_exceptions(); no guest throw can be in flight
 * (the throw import is an explicit stop), so the exact answer is false. */
static int child_uncaught_exception(SeCpu*c){
 if(child_routes_gate(c,UINT64_C(0x70010014b0)))return c->error;
 uint64_t pc=c->rip;int rc=se_uncaught_exception_import64(c);static unsigned logs;
 if(logs++<8||rc)fprintf(stderr,"original_uncaught_exception callsite=0x%llx result=0x%llx status=%d no_throw_in_flight_profile=1\n",(unsigned long long)pc,(unsigned long long)c->r[0],rc);
 if(rc==SE_TARGET)c->rip=UINT64_C(0x70010014b0);return rc;
}
/* window_state64.h: the single declared top-level window. */
static SeWindowState64 child_top_window;static int child_top_window_ready;
static int child_top_window_init(SeCpu*c){
 if(child_top_window_ready)return 0;
 if(!child_dispatch_armed||child_window_phase!=2||!child_window_class)return c->error=SE_TARGET;
 int width=1920,height=1080;
 if(!child_headless_profile()&&!se_native_sdl_client_size(child_native_window.native_window,&width,&height))return c->error=SE_TARGET;
 if(width<1||height<1||width>8192||height>8192)return c->error=SE_TARGET;
 SeWindowState64 state;memset(&state,0,sizeof(state));
 state.handle=child_native_window.handle;state.class_atom=child_window_class->atom;state.class_name=child_window_class->name;state.style=child_window_style;
 state.window[2]=(int32_t)width;state.window[3]=(int32_t)height;state.client[2]=(int32_t)width;state.client[3]=(int32_t)height;
 memcpy(state.title,child_window_title,sizeof(state.title));state.alive=1;state.minimized=0;
 child_top_window=state;child_top_window_ready=1;return 0;
}
static int child_window_state_call(SeCpu*c,uint64_t thunk,int iconic){
 if(child_routes_gate(c,thunk))return c->error;
 if(child_top_window_init(c))return c->error;
 uint64_t pc=c->rip,a0=se_winarg(c,0);if(c->error)return c->error;int rc=iconic?se_is_iconic_import(c,&child_top_window):se_set_window_pos_import(c,&child_top_window);static unsigned logs[2];
 if(logs[iconic]++<16||rc)fprintf(stderr,"original_%s callsite=0x%llx hwnd=0x%llx result=0x%llx minimized=%d status=%d single_declared_window_profile=1\n",iconic?"IsIconic":"SetWindowPos",(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)c->r[0],child_top_window.minimized,rc);
 if(rc==SE_TARGET)c->rip=thunk;return rc;
}
/* Verified headers from se64-glm-imports2 (root re-ran their contracts): drives, file
 * attributes/time/info, CreateMutexA, own-window state, MessageBoxA (MB_OK log profile),
 * _wstat64, wide/positional stdout/stderr printf. Each header's own profile stops otherwise. */
static int child_routes2_call(SeCpu*c,uint64_t thunk,unsigned api){
 if(child_routes_gate(c,thunk))return c->error;
 uint64_t pc=c->rip,a0=se_winarg(c,0);if(c->error)return c->error;int rc;const char*name;
 switch (api){
 case 0:name="GetDriveTypeA";if(child_kernel_misc_setup(c))return c->error;rc=se_get_drive_type_a_import(c,&child_kernel_misc);break;
 case 1:name="GetLogicalDriveStringsA";if(child_kernel_misc_setup(c))return c->error;rc=se_get_logical_drive_strings_a_import(c,&child_kernel_misc);break;
 case 2:case 3:case 4:case 5:{
  if(child_writer_setup())return c->error=SE_TRAP;
  SeFileMutate64 mutate={&child_writer_folders,platform_attributes.guest_cwd,&child_writer_files};
  SeFile64*registry=child_writer_token(a0)?&child_writer_files:&native_files;
  if(api==2){name="SetFileAttributesA";rc=se_set_file_attributes_a_import(c,&mutate);}
  else if(api==3){name="SetFileTime";rc=se_set_file_time_import(c,registry);}
  else if(api==4){name="GetFileInformationByHandleEx";rc=se_get_file_information_by_handle_ex_import(c,registry);}
  else{name="_wstat64";SeCrt local;if(child_errno_crt(c,&local))return c->error;rc=se_wstat64_import(c,&mutate,&local);}
  break;}
 case 6:name="CreateMutexA";
  if(!child_object_names_ready){if(se_names_setup(&child_object_names))return c->error=SE_TRAP;child_object_names_ready=1;}
  if(!child_mutexes_ready){c->rip=thunk;return c->error=SE_TARGET;}
  rc=se_create_mutex_a_import64(c,&child_mutexes,&child_object_names);break;
 case 7:case 8:case 9:case 10:case 11:case 12:
  if(child_top_window_init(c))return c->error;
  if(api==7){name="GetWindowRect";rc=se_get_window_rect_import(c,&child_top_window);}
  else if(api==8){name="SetWindowTextA";rc=se_set_window_text_a_import(c,&child_top_window);}
  else if(api==9){name="GetClassNameA";rc=se_get_class_name_a_import(c,&child_top_window);}
  else if(api==10){name="GetWindowTextA";rc=se_get_window_text_a_import(c,&child_top_window);}
  else if(api==11){name="GetWindowInfo";rc=se_get_window_info_import(c,&child_top_window);}
  else{name="MessageBoxA";rc=se_message_box_a_import(c,&child_top_window);}
  break;
 case 17:{name="GetModuleFileNameW";static SeModulePath64 module_path;module_path.logical_cwd=platform_attributes.guest_cwd;rc=se_get_module_file_name_w_import(c,&module_path);break;}
 default:{static const unsigned svc[4]={SE_PIO_VFPRINTF_P,SE_PIO_VFWPRINTF,SE_PIO_VFWPRINTF_S,SE_PIO_VFWPRINTF_P};static const char*const names[4]={"__stdio_common_vfprintf_p","__stdio_common_vfwprintf","__stdio_common_vfwprintf_s","__stdio_common_vfwprintf_p"};
  name=names[api-13];rc=se_posprintf_import64(c,svc[api-13]);break;}
 }
 static unsigned logs[18];if(logs[api]++<16||rc)fprintf(stderr,"original_%s callsite=0x%llx arg0=0x%llx result=0x%llx status=%d LastError=%u imports2_profile=1\n",name,(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)c->r[0],rc,c->last_error);
 if(rc==SE_TARGET)c->rip=thunk;return rc;
}
/* round21:se64-glm-routes2 UCRT termination imports over crtexit64.h (already
 * staged+included by the driver; the family was dead code - the imports census
 * left exit/_exit/_cexit/_c_exit/abort/terminate/_endthread/
 * _register_thread_local_exe_atexit_callback/_crt_at_quick_exit unrouted).
 * exit/_cexit run the process crt.h guest atexit table (the same table
 * child_atexit registers into); exit/_exit/abort/terminate then report the
 * host-observed SE_PROCESS_EXIT status with the exit code recorded in one
 * process-wide SeCrtExit64; _cexit/_c_exit return to the guest; the
 * thread-local-exe registrar uses the documented one-slot fast-fail.
 * _endthread unwinds the guest thread via thread_misc64.h (same model as the
 * routed _endthreadex). TerminateProcess kills the single guest process:
 * the exact -1 pseudo handle is terminal, unknown handles explicitly stop (the crt_exit64.h
 * duplicate family from se64-glm-imports is NOT included: its names and
 * SeCrtExit64 collide with this verified header in one TU).
 * se64-glm-fatalstops: every path in this termination family prints the
 * labelled fatal line (fatalstop64.h: import name, caller RIP, guest tid,
 * LastError/errno, top 16 stack returns) BEFORE the existing stop/exit, on
 * the unarmed gate stop as well; stderr only, guest state untouched. */
/* Guest turns serialize stream mutation; inventory owns native FILE pointers.
 * Flush only writers: input fflush is not a UCRT output-cleanup operation. */
static int child_exit_flush(SeCpu*c,void*context){
 (void)context;
 if(plugin_streams_ready){
  if(pthread_mutex_lock(&plugin_streams.gate))return SE_TRAP;
  int failed=0;
  for(unsigned i=0;i<plugin_streams.count;++i)
   if(plugin_streams.streams[i].writer&&fflush(plugin_streams.streams[i].stream))failed=1;
  pthread_mutex_unlock(&plugin_streams.gate);
  if(failed)return SE_TARGET; /* flushing failed: no orderly termination claim */
 }
 if(fflush(stdout)||fflush(stderr))return SE_TARGET;
 return SE_OK;
}
static SeCrtExit64 child_crt_exit; /* static zero init */
static const char*const child_crt_exit_names[10]={"exit","_exit","_cexit","_c_exit","abort","terminate","_endthread","_register_thread_local_exe_atexit_callback","_crt_at_quick_exit","TerminateProcess"};
static int child_crt_exit_call(SeCpu*c,uint64_t thunk,unsigned api){
 if(child_routes_gate(c,thunk)){se64_fatalstop64(c,child_crt_exit_names[api<10?api:9]);return c->error;}
 uint64_t pc=c->rip;int rc;const char*name;se64_fatalstop64(c,child_crt_exit_names[api<10?api:9]);
 switch(api){
 case 0:name="exit";child_crt_exit.flush=child_exit_flush;rc=se_exit_import64(c,child_process_crt,&child_crt_exit);break;
 case 1:name="_exit";rc=se__exit_import64(c,&child_crt_exit);break;
 case 2:name="_cexit";rc=se_cexit_import64(c,child_process_crt);break;
 case 3:name="_c_exit";rc=se__c_exit_import64(c,&child_crt_exit);break;
 case 4:name="abort";rc=se_abort_import64(c,&child_crt_exit);break;
 case 5:name="terminate";rc=se_terminate_import64(c,&child_crt_exit);break;
 case 6:name="_endthread";rc=se_endthread_import64(c);break;
 case 7:name="_register_thread_local_exe_atexit_callback";rc=se__register_thread_local_exe_atexit_callback_import64(c,&child_crt_exit);break;
 case 8:name="_crt_at_quick_exit";rc=se__crt_at_quick_exit_import64(c,&child_crt_exit);break;
 default:{name="TerminateProcess";(void)se_winarg(c,0);(void)se_winarg(c,1);if(c->error)return c->error;c->rip=thunk;rc=SE_TARGET;break;}
 }
 static unsigned logs[10];if(logs[api]++<8||rc)fprintf(stderr,"original_%s callsite=0x%llx arg0=0x%llx result=0x%llx status=%d terminal_or_callback_profile=1\n",name,(unsigned long long)pc,(unsigned long long)se_winarg(c,0),(unsigned long long)c->r[0],rc);
 if(rc&&api!=6)c->rip=thunk;return rc;
}
/* round21:se64-glm-routes2 USER32 window lifecycle/hook/child imports over the
 * single declared top-level window (window_state64.h, child_windows64.h,
 * windows_hooks64.h): DestroyWindow/UnregisterClassA state changes, the three
 * hook thunks (registered hooks are never invoked: no guest event injection),
 * EnumChildWindows/GetDlgItem for the childless declared window. */
static SeWindowsHooks64 child_window_hooks; /* static zero init: no hooks registered */
static int child_window_routes(SeCpu*c,uint64_t thunk,unsigned api){
 if(child_routes_gate(c,thunk))return c->error;
 uint64_t pc=c->rip,a0=se_winarg(c,0);if(c->error)return c->error;int rc;const char*name;
 if(api<=1||api>=5){if(child_top_window_init(c))return c->error;}
 switch(api){
 case 0:name="DestroyWindow";rc=se_destroy_window_import(c,&child_top_window);break;
 case 1:name="UnregisterClassA";rc=se_unregister_class_a_import(c,&child_window_classes,child_top_window_ready?&child_top_window:0);break;
 case 2:name="SetWindowsHookExA";rc=se_set_windows_hook_ex_a_import(c,&child_window_hooks);break;
 case 3:name="UnhookWindowsHookEx";rc=se_unhook_windows_hook_ex_import(c,&child_window_hooks);break;
 case 4:name="CallNextHookEx";rc=se_call_next_hook_ex_import(c,&child_window_hooks);break;
 case 5:name="EnumChildWindows";rc=se_enum_child_windows_import(c,&child_top_window);break;
 default:name="GetDlgItem";rc=se_get_dlg_item_import(c,&child_top_window);break;
 }
 static unsigned logs[7];if(logs[api]++<16||rc)fprintf(stderr,"original_%s callsite=0x%llx hwnd=0x%llx result=0x%llx status=%d LastError=%u single_declared_window_profile=1\n",name,(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)c->r[0],rc,c->last_error);
 if(rc==SE_TARGET)c->rip=thunk;return rc;
}
/* round21:se64-glm-routes2 SHELL32 ShellExecuteA: nothing is ever executed; the
 * request is reported to the host stderr sink and the guest always sees 31. */
static void child_shell_report(void*context,const char*verb,const char*file,const char*parameters,const char*directory,int show){
 (void)context;fprintf(stderr,"original_ShellExecuteA_request verb=%s file=%s parameters=%s directory=%s show=%d refused=31\n",verb,file,parameters,directory,show);
}
static int child_shell_execute(SeCpu*c){
 if(child_routes_gate(c,UINT64_C(0x7001000bb0)))return c->error;
 uint64_t pc=c->rip;int rc=se_shell_execute_a_import(c,child_shell_report,0);
 fprintf(stderr,"original_ShellExecuteA callsite=0x%llx result=%llu status=%d never_executes_profile=1\n",(unsigned long long)pc,(unsigned long long)c->r[0],rc);
 if(rc==SE_TARGET)c->rip=UINT64_C(0x7001000bb0);return rc;
}
/* round21:se64-glm-routes2 KERNEL32 ReadFileEx/WriteFileEx over the handle
 * registries (file_async64.h): the transfer runs synchronously at the guest
 * OVERLAPPED offset; the completion routine is queued in a bounded host-side
 * table and never invoked - this runtime has no alertable-wait APC delivery
 * (SleepEx permits only an empty table throughout an alertable timeout).
 * Writes stay exclusive to the writer registry. */
static SeFileAsync64 child_file_async; /* static zero init: empty queue */
static int child_file_async_call(SeCpu*c,uint64_t thunk,int write){
 if(child_routes_gate(c,thunk))return c->error;
 uint64_t token=se_winarg(c,0);if(c->error)return c->error;
 if(write&&child_writer_setup())return c->error=SE_TRAP;
 SeFile64*registry=write?&child_writer_files:(child_writer_token(token)?&child_writer_files:&native_files);
 uint64_t pc=c->rip;uint32_t count=(uint32_t)se_winarg(c,2);int rc=write?se_write_file_ex_import(c,registry,&child_file_async):se_read_file_ex_import(c,registry,&child_file_async);
 static unsigned logs[2];if(logs[write]++<16||rc)fprintf(stderr,"original_%s handle=0x%llx requested=%u result=%llu status=%d LastError=%u queued_completions=%u apc_delivery=declared_gap\n",write?"WriteFileEx":"ReadFileEx",(unsigned long long)token,count,(unsigned long long)c->r[0],rc,c->last_error,child_file_async.count);
 if(rc==SE_TARGET)c->rip=thunk;return rc;
}
/* input_state64.h: GetCursorPos from the native/headless cursor provider. */
static int child_get_cursor_pos(SeCpu*c){
 if(child_routes_gate(c,UINT64_C(0x7001000b00)))return c->error;
 SeInputState64 input;memset(&input,0,sizeof(input));
 if(child_xinput_open()){SeXInputSnapshot64 state;if(!se_xinput_shm_read(child_xinput_shared,&state)){c->rip=UINT64_C(0x7001000b00);return c->error=SE_TARGET;}input.cursor_x=state.cursor_x;input.cursor_y=state.cursor_y;}
 else if(child_headless_profile()){input.cursor_x=0;input.cursor_y=0;}
 else if(!se_native_sdl_cursor_position(&input.cursor_x,&input.cursor_y)){c->rip=UINT64_C(0x7001000b00);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,point=se_winarg(c,0);if(c->error)return c->error;int rc=se_get_cursor_pos_import(c,&input);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_GetCursorPos callsite=0x%llx point=0x%llx result=%llu x=%d y=%d status=%d\n",(unsigned long long)pc,(unsigned long long)point,(unsigned long long)c->r[0],input.cursor_x,input.cursor_y,rc);
 if(rc==SE_TARGET)c->rip=UINT64_C(0x7001000b00);return rc;
}
/* ws2_32_64.h: offline Winsock profile; scratch (inet_ntoa + hostent/addrinfo
 * static storage) is one lazily mapped page in the shared process space. */
static SeWs2 child_ws2;static int child_ws2_ready;
static int child_ws2_state(SeCpu*c){
 if(child_ws2_ready)return 0;
 SeExecutionTurn*turn=c->execution_context;if(!turn||!turn->held||!turn->space||turn->space!=main_guest_turn.space)return c->error=SE_TARGET;
 static uint8_t child_ws2_scratch[4096];
 if(se_heap_map(c,turn->space,UINT64_C(0x7e40000000),sizeof(child_ws2_scratch),child_ws2_scratch,0))return c->error;
 if(se_ws2_setup(&child_ws2,UINT64_C(0x7e40000000),64))return c->error=SE_TRAP;
 if(se_ws2_set_names(&child_ws2,UINT64_C(0x7e40000100),SE_WS2_NAMES_SIZE))return c->error=SE_TRAP;
 se_execution_refresh(c,turn);child_ws2_ready=1;return 0;
}
static int child_ws2_call(SeCpu*c,uint64_t thunk){
 if(child_routes_gate(c,thunk))return c->error;
 if(child_ws2_state(c))return c->error;
 uint64_t pc=c->rip,a0=se_winarg(c,0),a1=se_winarg(c,1);if(c->error)return c->error;int rc;const char*name;SeWs2*s=&child_ws2;
 switch (thunk){
 case UINT64_C(0x7001000cf0):name="WSAStartup";rc=se_wsa_startup_import(c,s);break;
 case UINT64_C(0x7001000e20):name="WSACleanup";rc=se_wsa_cleanup_import(c,s);break;
 case UINT64_C(0x7001000dc0):name="socket";rc=se_wsa_socket_import(c,s);break;
 case UINT64_C(0x7001000d30):name="closesocket";rc=se_closesocket_import(c,s);break;
 case UINT64_C(0x7001000d20):name="connect";rc=se_connect_import(c,s);break;
 case UINT64_C(0x7001000d50):name="bind";rc=se_bind_import(c,s);break;
 case UINT64_C(0x7001000cc0):name="listen";rc=se_listen_import(c,s);break;
 case UINT64_C(0x7001000d60):name="accept";rc=se_accept_import(c,s);break;
 case UINT64_C(0x7001000da0):name="send";rc=se_send_import(c,s);break;
 case UINT64_C(0x7001000d10):name="recv";rc=se_recv_import(c,s);break;
 case UINT64_C(0x7001000e60):name="shutdown";rc=se_shutdown_import(c,s);break;
 case UINT64_C(0x7001000e90):name="gethostname";rc=se_gethostname_import(c,s);break;
 case UINT64_C(0x7001000e30):name="gethostbyname";rc=se_gethostbyname_import(c,s);break;
 case UINT64_C(0x7001000df0):name="GetAddrInfoW";rc=se_get_addr_info_w_import(c,s);break;
 case UINT64_C(0x7001000de0):name="FreeAddrInfoW";rc=se_free_addr_info_w_import(c,s);break;
 case UINT64_C(0x7001000cd0):name="inet_ntoa";rc=se_inet_ntoa_import(c,s);break;
 case UINT64_C(0x7001000db0):name="setsockopt";rc=se_setsockopt_import(c,s);break;
 case UINT64_C(0x7001000dd0):name="ioctlsocket";rc=se_ioctlsocket_import(c,s);break;
 case UINT64_C(0x7001000d70):name="__WSAFDIsSet";rc=se_wsafd_is_set_import(c,s);break;
 case UINT64_C(0x7001000d90):name="select";rc=se_select_import(c,s);break;
 case UINT64_C(0x7001000e80):name="WSACreateEvent";rc=se_wsa_create_event_import(c,s);break;
 case UINT64_C(0x7001000e70):name="WSACloseEvent";rc=se_wsa_close_event_import(c,s);break;
 case UINT64_C(0x7001000e10):name="WSAEventSelect";rc=se_wsa_event_select_import(c,s);break;
 case UINT64_C(0x7001000ea0):name="WSAEnumNetworkEvents";rc=se_wsa_enum_network_events_import(c,s);break;
 default:{name="WSAWaitForMultipleEvents";uint64_t count=a0,array=a1,timeout=se_winarg(c,3),hs[64]={0};unsigned nh=(unsigned)(count>64?64:count);for(unsigned i=0;i<nh;++i){hs[i]=se_load(c,array+8*i,8);if(c->error)return c->error;}se64_sync_record_at(c,pc,SE64_SYNC_WAIT_IN,hs,nh,timeout,0,(uint32_t)se_winarg(c,2),0);rc=se_wsa_wait_for_multiple_events_import(c,s);se64_sync_record_at(c,pc,SE64_SYNC_WAIT_OUT,hs,nh,timeout,c->r[0],0,0);break;}
 }
 static unsigned logs;if(logs++<64||rc)fprintf(stderr,"original_ws2 function=%s callsite=0x%llx arg0=0x%llx arg1=0x%llx result=0x%llx status=%d LastError=%u offline_profile=1\n",name,(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)a1,(unsigned long long)c->r[0],rc,c->last_error);
 if(rc==SE_TARGET)c->rip=thunk;return rc;
}
'''
    source = replace_once(source, 'static int child_file_close(SeCpu*c){', routes21_wrap+'static int child_file_close(SeCpu*c){')
    # se64-glm-k32sema: armed CreateSemaphoreA goes through the named path; the
    # unarmed strict prefix keeps the byte-identical base dispatch line.
    source = replace_once(source, 'case UINT64_C(0x7001000280):return se_sem_import(c,&semaphores,SE_SEM_CREATE);', 'case UINT64_C(0x7001000280):if(child_dispatch_armed)return child_named_semaphore(c,UINT64_C(0x7001000280),0);return se_sem_import(c,&semaphores,SE_SEM_CREATE);')
    # round21:se64-glm-sjlj MSVCP140 ?uncaught_exception@std@@YA_NXZ (thunk 0x70010014b0):
    # routed before the typed-MSVCP140 slice dispatcher so the stateless exact
    # answer (no guest throw can be in flight) never depends on locale setup.
    source = replace_once(source, 'if((target>=UINT64_C(0x7001001000)&&target<UINT64_C(0x7001001640))||',
                          'if(target==UINT64_C(0x70010014b0))return child_uncaught_exception(c);\nif((target>=UINT64_C(0x7001001000)&&target<UINT64_C(0x7001001640))||')
    source = replace_once(source, 'switch(target){', 'if(child_after_strict_prefix){unsigned redist_k;uint64_t redist_impl;if(child_redist_thunk(target,&redist_k,&redist_impl))return child_redist_jump(c,target);}\nswitch(target){')
    source = replace_once(source, 'switch(target){', 'if(child_after_strict_prefix&&(target==UINT64_C(0x70010003b0)||target==UINT64_C(0x7001000110)||target==UINT64_C(0x7001001540)||target==UINT64_C(0x7001001550)))return child_perf(c,target);\nswitch(target){')
    source = replace_once(source, '#include "guid64.h"\n', '#include "guid64.h"\n#include "winhttp64.h"\n#include "ini_write64.h"\n#include "geo64.h"\n#include "perf_counter64.h"\n#include "qsort64.h"\n#include "module_redist64.h"\n#include "folders_local64.h"\n#include "desktop_metrics64.h"\n')
    winhttp_cases='case UINT64_C(0x7012000000):return child_winhttp_deliver(c);\ncase UINT64_C(0x7001000610):return child_ini_write(c);\ncase UINT64_C(0x7001001060):return child_galaxy_process_data(c);\ncase UINT64_C(0x70010006b0):return child_geo(c,0);\ncase UINT64_C(0x70010006a0):return child_geo(c,1);\n'+''.join('case UINT64_C(0x%x):return child_winhttp_call(c,UINT64_C(0x%x));\n'%(t,t) for t in range(0x7001000f40,0x7001001020,16))
    source = replace_once(source, 'case UINT64_C(0x7001000c40):return child_dispatch_armed?se_cocreateguid_import64(c):(c->error=SE_TARGET);', 'case UINT64_C(0x7001000c40):return child_dispatch_armed?se_cocreateguid_import64(c):(c->error=SE_TARGET);\n'+winhttp_cases.rstrip('\n'))
    # se64-glm-iniprefs: post-prefix profile READS (GetPrivateProfileIntA/StringA) leave the
    # prefix fixtures (unarmed = byte-identical strict prefix) but stop sharing their 8192-row
    # recording budget once the child is armed; same per-run roots, same verified headers.
    source = replace_once(source, 'case UINT64_C(0x70010005f0):return fixture_ini_integer(c);', 'case UINT64_C(0x70010005f0):if(child_dispatch_armed)return child_ini_read_int(c);return fixture_ini_integer(c);')
    source = replace_once(source, 'case UINT64_C(0x7001000600):return fixture_ini_string(c);', 'case UINT64_C(0x7001000600):if(child_dispatch_armed)return child_ini_read_string(c);return fixture_ini_string(c);')
    # se64-glm-k32file: post-prefix KERNEL32 ReadFile/GetFileSizeEx leave the recording fixtures
    # (unarmed dispatch stays byte-identical: the strict-prefix fixture rows and their 128-call
    # budget are prefix-only) and serve armed calls through the verified file layers: reader
    # handles keep their syscall-layer full64 token and are lazily attached to the mmap serving
    # layer (file_fast64.h, byte-equal to file_handles64.h per check_file_fast64.c/check_k32file64.c)
    # on first use -- reads become memcpy from the page cache with no per-read syscall, fixture
    # row or stderr trace (bounded logs like every armed route). The fast entry owns a dup of the
    # registry fd and its cursor starts at the live offset, so seeks/reads that ran through the
    # syscall layer before the first fast-routed call continue at the same byte; SetFilePointerEx
    # on an attached token uses the fast cursor (which lseeks its fd, keeping fstat-based imports
    # coherent) and CloseHandle evicts the entry before the syscall-layer close, so a stale token
    # is never served from the map. Writer tokens and unknown handles keep the syscall layer /
    # registry selection of the existing routes. Registry re-inits destroy the fast layer too.
    source = replace_once(source, '#include "file_handles64.h"\nstatic SeFile64 native_files;static int native_files_ready,native_ccc_ready;',
                          '#include "file_handles64.h"\n#include "file_fast64.h"\nstatic SeFile64 native_files;static int native_files_ready,native_ccc_ready;\nstatic SeFileFast64 child_file_fast;static int child_file_fast_ready;')
    source = replace_once(source, ' int rc=se_set_file_pointer_ex_import(c,&native_files);',
                          ' int fast=child_file_fast_ready&&se_file_fast_index(&child_file_fast,token)>=0;\n'
                          ' int rc=fast?se_file_fast_seek_import(c,&child_file_fast):se_set_file_pointer_ex_import(c,&native_files);')
    source = replace_once(source, ' uint64_t token=se_winarg(c,0);if(!child_writer_token(token))return fixture_file_call(c,3);',
                          ' uint64_t token=se_winarg(c,0);if(!child_writer_token(token)){'
                          'if(child_dispatch_armed&&child_file_fast_ready&&se_file_fast_index(&child_file_fast,token)>=0){if(se_file_fast_evict_token(&child_file_fast,token)<0)return c->error=SE_TRAP;}'
                          'return fixture_file_call(c,3);}')
    source = replace_once(source, 'if(native_files_ready)se_file64_destroy(&native_files);if(se_file64_setup(&native_files,&platform_folders))abort();native_files_ready=1;original_file_call_count=0;',
                          'if(native_files_ready)se_file64_destroy(&native_files);if(se_file64_setup(&native_files,&platform_folders))abort();native_files_ready=1;original_file_call_count=0;'
                          'if(child_file_fast_ready){se_file_fast_destroy(&child_file_fast);child_file_fast_ready=0;}')
    source = replace_once(source, 'if(native_files_ready)se_file64_destroy(&native_files);native_files_ready=0;',
                          'if(native_files_ready)se_file64_destroy(&native_files);native_files_ready=0;'
                          'if(child_file_fast_ready){se_file_fast_destroy(&child_file_fast);child_file_fast_ready=0;}')
    source = replace_once(source, 'static uint64_t module_a_borrow_count,', r'''static int child_file_fast_setup(void){
 if(child_file_fast_ready)return 0;
 if(se_file_fast_setup(&child_file_fast))return-1;child_file_fast_ready=1;return 0;
}
/* Lazily attach a syscall-layer reader token to the fast serving layer (dup of
 * the registry fd: independent close lifetime, shared open-file description),
 * cursor = the live offset, so pre-attach syscall reads/seeks continue in place.
 * Writer/unknown tokens and a full/mmap-failed table stay on the syscall layer. */
/* Opt-in (SE64_FAST_FILE_READS=1): the armed ReadFile/GetFileSizeEx routes bypass the per-read
 * original_file_call capture that check_read_trace.py uses to prove source-byte equality. */
static int child_fast_reads(void){static int v=-1;if(v<0)v=getenv("SE64_FAST_FILE_READS")!=NULL;return v;}
static int child_file_fast_ensure(SeCpu*c,uint64_t token){
 if(child_file_fast_ready&&se_file_fast_index(&child_file_fast,token)>=0)return 0;
 if(child_file_fast_setup())return c->error=SE_TRAP;
 if(pthread_mutex_lock(&native_files.gate))return c->error=SE_TRAP;
 int index=se_file64_index(&native_files,token),fd=-1;uint64_t cursor=0;
 if(index>=0&&!native_files.files[index].writer){
  fd=dup(native_files.files[index].fd);
  if(fd>=0){off_t current=lseek(fd,0,SEEK_CUR);if(current<0){close(fd);fd=-1;}else cursor=(uint64_t)current;}
 }
 pthread_mutex_unlock(&native_files.gate);
 if(fd<0)return 0; /* not a native reader token: the syscall layer answers below */
 int attached=se_file_fast_attach_token(&child_file_fast,fd,token,cursor);
 if(attached){close(fd);return attached==-3||attached==-1?0:(c->error=SE_TRAP);} /* table full / mmap failed: syscall fallback */
 return 0;
}
static int child_file_read(SeCpu*c){
 if(!child_dispatch_armed){c->rip=UINT64_C(0x70010003d0);return c->error=SE_TARGET;}
 uint64_t token=se_winarg(c,0);if(c->error)return c->error;
 if(child_file_fast_ensure(c,token))return c->error;
 uint64_t pc=c->rip;uint32_t count=(uint32_t)se_winarg(c,2);
 int fast=child_file_fast_ready&&se_file_fast_index(&child_file_fast,token)>=0;
 int rc=fast?se_file_fast_read_import(c,&child_file_fast):se_read_file_import(c,child_writer_token(token)?&child_writer_files:&native_files);
 static unsigned logs;if(logs++<16||rc)fprintf(stderr,"original_ReadFile callsite=0x%llx handle=0x%llx requested=%u result=%llu LastError=%u status=%d layer=%s\n",(unsigned long long)pc,(unsigned long long)token,count,(unsigned long long)c->r[0],c->last_error,rc,fast?"mmap":"syscall");
 if(rc&&c->rip==pc)c->rip=UINT64_C(0x70010003d0);return rc;
}
static int child_file_size(SeCpu*c){
 if(!child_dispatch_armed){c->rip=UINT64_C(0x70010004c0);return c->error=SE_TARGET;}
 uint64_t token=se_winarg(c,0);if(c->error)return c->error;
 if(child_file_fast_ensure(c,token))return c->error;
 uint64_t pc=c->rip,out=se_winarg(c,1);
 int fast=child_file_fast_ready&&se_file_fast_index(&child_file_fast,token)>=0;
 int rc=fast?se_file_fast_size_import(c,&child_file_fast):se_get_file_size_ex_import(c,child_writer_token(token)?&child_writer_files:&native_files);
 static unsigned logs;if(logs++<16||rc)fprintf(stderr,"original_GetFileSizeEx callsite=0x%llx handle=0x%llx result=%llu size=%llu LastError=%u status=%d layer=%s\n",(unsigned long long)pc,(unsigned long long)token,(unsigned long long)c->r[0],(!rc&&c->r[0]&&out)?se_load(c,out,8):UINT64_C(0),c->last_error,rc,fast?"mmap":"syscall");
 if(rc&&c->rip==pc)c->rip=UINT64_C(0x70010004c0);return rc;
}
'''+'''static uint64_t module_a_borrow_count,''')
    source = replace_once(source, 'case UINT64_C(0x70010003d0):return fixture_file_call(c,2);', 'case UINT64_C(0x70010003d0):return child_dispatch_armed&&child_fast_reads()?child_file_read(c):fixture_file_call(c,2);')
    source = replace_once(source, 'case UINT64_C(0x70010004c0):return fixture_file_call(c,1);', 'case UINT64_C(0x70010004c0):return child_dispatch_armed&&child_fast_reads()?child_file_size(c):fixture_file_call(c,1);')

    # se64-glm-k32mod: post-prefix module/system queries (GetModuleHandleA, GetModuleFileNameA,
    # LoadLibraryW, SHGetFolderPathA, GetSystemMetrics). In-place replacement of the five existing
    # prefix-fixture routes: unarmed keeps the byte-identical strict prefix (fixture_* routes ARE
    # the prefix); armed calls get module_redist64.h / folders_local64.h / desktop_metrics64.h
    # (HOST ASan/UBSan + ARM64 NDK contracts in check_*64.c) over the pinned redist guest images
    # of redist64.py (the lifted-guest thunk path owns their mapping/execution).
    from redist64 import REDIST as K32MOD_REDIST
    k32mod_redist_rows=','.join('{UINT64_C(%#x),"%s"}'%(r['image_base'],r['name'].lower()) for r in K32MOD_REDIST)
    k32mod_wrap=r'''static const SeModuleRedistImage64 child_redist_modules64[]={K32MOD_REDIST_ROWS};
static const uint64_t child_module_thunks64[3]={UINT64_C(0x70010001a0),UINT64_C(0x7001000440),UINT64_C(0x7001000450)};
static const char*const child_module_names64[3]={"LoadLibraryW","GetModuleFileNameA","GetModuleHandleA"};
static int child_module_local(SeCpu*c,unsigned which){
 /* se64-glm-k32mod armed module queries: pinned redist guest images, the resident native
  * provider, and ERROR_MOD_NOT_FOUND(126)+NULL for absent names; no PE loading happens
  * here. Unarmed calls never reach this wrapper (their route keeps the prefix fixture). */
 if(which>2)return c->error=SE_TARGET;
 if(!child_dispatch_armed){c->rip=child_module_thunks64[which];return c->error=SE_TARGET;}
 SeModuleRedistQuery64 state={module_state.image_base,module_state.filename,current_directory.path,child_redist_modules64,sizeof child_redist_modules64/sizeof child_redist_modules64[0],&platform_kernel};
 uint64_t pc=c->rip,a0=c->r[1];int rc=which==0?se_module_redist_load_library_w64(c,&state):which==1?se_module_redist_file_name_a64(c,&state):se_module_redist_handle_a64(c,&state);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_%s callsite=0x%llx arg0=0x%llx result=0x%llx LastError=%u status=%d redist_profile=1\n",child_module_names64[which],(unsigned long long)pc,(unsigned long long)a0,(unsigned long long)c->r[0],c->last_error,rc);
 if(rc&&c->rip==pc)c->rip=child_module_thunks64[which];return rc;
}
static int child_desktop_metric(SeCpu*c){
 /* Armed GetSystemMetrics: only the values fixed by the declared single full-screen desktop
  * (1920x1080 headless profile; live native client size when a real surface is bound; remote
  * session from the prefix desktop_state). Unarmed calls keep desktop64.h. */
 if(!child_dispatch_armed){c->rip=UINT64_C(0x70010008f0);return c->error=SE_TARGET;}
 int width=1920,height=1080;
 if(!child_headless_profile()&&child_native_window.native_window)(void)se_native_sdl_client_size(child_native_window.native_window,&width,&height);
 SeDesktopMetrics64 desktop={width,height,desktop_state.remote_session};uint64_t pc=c->rip;int32_t index=(int32_t)se_winarg(c,0);if(c->error)return c->error;
 int rc=se_desktop_metrics_import64(c,&desktop);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_GetSystemMetrics index=%d result=%llu status=%d desktop=%dx%d\n",index,(unsigned long long)c->r[0],rc,width,height);
 if(rc&&c->rip==pc)c->rip=UINT64_C(0x70010008f0);return rc;
}
static int child_folder_local(SeCpu*c){
 /* Armed SHGetFolderPathA: the same per-run known-folder roots as the prefix fixture
  * (folders64.h) plus CSIDL_FLAG_CREATE (the native root already exists; nothing is
  * created). Unarmed calls keep se_folder_path_a_import. */
 if(!child_dispatch_armed){c->rip=UINT64_C(0x7001000bc0);return c->error=SE_TARGET;}
 uint64_t pc=c->rip,a1=c->r[2];int rc=se_folder_path_local_a_import64(c,&folder_state);static unsigned logs;
 if(logs++<16||rc)fprintf(stderr,"original_SHGetFolderPathA callsite=0x%llx csidl=0x%llx result=0x%llx status=%d\n",(unsigned long long)pc,(unsigned long long)a1,(unsigned long long)c->r[0],rc);
 if(rc&&c->rip==pc)c->rip=UINT64_C(0x7001000bc0);return rc;
}
'''.replace('K32MOD_REDIST_ROWS',k32mod_redist_rows)
    source = replace_once(source, 'static int fixture_file_call(SeCpu*c,unsigned operation){', k32mod_wrap+'static int fixture_file_call(SeCpu*c,unsigned operation){')
    source = replace_once(source, 'case UINT64_C(0x70010001a0):return fixture_platform_module(c,0);', 'case UINT64_C(0x70010001a0):if(child_dispatch_armed)return child_module_local(c,0);return fixture_platform_module(c,0);')
    source = replace_once(source, 'case UINT64_C(0x7001000440):return fixture_module_file(c);', 'case UINT64_C(0x7001000440):if(child_dispatch_armed)return child_module_local(c,1);return fixture_module_file(c);')
    source = replace_once(source, 'case UINT64_C(0x7001000450):return fixture_borrow_module_a(c);', 'case UINT64_C(0x7001000450):if(child_dispatch_armed)return child_module_local(c,2);return fixture_borrow_module_a(c);')
    source = replace_once(source, 'case UINT64_C(0x70010008f0):return child_display_metric(c);', 'case UINT64_C(0x70010008f0):if(child_dispatch_armed)return child_desktop_metric(c);return child_display_metric(c);')
    source = replace_once(source, 'case UINT64_C(0x7001000bc0):return se_folder_path_a_import(c,&folder_state);', 'case UINT64_C(0x7001000bc0):if(child_dispatch_armed)return child_folder_local(c);return se_folder_path_a_import(c,&folder_state);')

    source = replace_once(source, 'case UINT64_C(0x7012000000):return child_winhttp_deliver(c);', 'case UINT64_C(0x7012000000):return child_winhttp_deliver(c);\ncase UINT64_C(0x7001000010):return child_kernel_misc_call(c,target,0);case UINT64_C(0x7001000070):return child_get_local_time(c);case UINT64_C(0x7001000090):return child_mutate_call(c,target,0);case UINT64_C(0x70010000d0):return child_muldiv(c);case UINT64_C(0x7001000140):return child_mutate_call(c,target,2);case UINT64_C(0x7001000160):return child_kernel_misc_call(c,target,1);case UINT64_C(0x7001000410):return child_kernel_misc_call(c,target,2);case UINT64_C(0x7001000430):return child_kernel_misc_call(c,target,3);case UINT64_C(0x70010001d0):return child_thread_misc(c,target,0);case UINT64_C(0x7001000400):return child_thread_misc(c,target,7);case UINT64_C(0x7001000460):return child_thread_misc(c,target,1);case UINT64_C(0x7001000470):return child_thread_misc(c,target,4);case UINT64_C(0x7001000480):return child_thread_misc(c,target,2);case UINT64_C(0x7001000530):return child_thread_misc(c,target,3);case UINT64_C(0x7001000640):return child_thread_misc(c,target,5);case UINT64_C(0x70010004f0):return child_mutate_call(c,target,4);case UINT64_C(0x7001000540):return child_mutate_call(c,target,1);case UINT64_C(0x7001000550):return child_wait_multi(c);case UINT64_C(0x7001000580):return child_named_object(c,target,1);case UINT64_C(0x7001000590):return child_named_object(c,target,2);case UINT64_C(0x7001000620):return child_mutate_call(c,target,3);case UINT64_C(0x7001000690):return child_named_object(c,target,0);case UINT64_C(0x70010007c0):return child_kernel_misc_call(c,target,4);case UINT64_C(0x70010008c0):return child_window_state_call(c,target,0);case UINT64_C(0x7001000b00):return child_get_cursor_pos(c);case UINT64_C(0x7001000b40):return child_window_state_call(c,target,1);case UINT64_C(0x7001000b50):return child_registry_call(c,target,1);case UINT64_C(0x7001000b60):return child_registry_call(c,target,2);case UINT64_C(0x7001000b80):return child_registry_call(c,target,0);case UINT64_C(0x7001000b90):return child_registry_call(c,target,3);case UINT64_C(0x70010017d0):return child_thread_misc(c,target,6);case UINT64_C(0x70010018b0):return child_endthreadex(c);case UINT64_C(0x7001001bf0):return child_getcwd(c);case UINT64_C(0x7001001750):return child_setjmp(c,0);case UINT64_C(0x70010000b0):return child_routes2_call(c,target,0);case UINT64_C(0x70010000e0):return child_routes2_call(c,target,1);case UINT64_C(0x70010005a0):return child_routes2_call(c,target,2);case UINT64_C(0x7001000510):return child_routes2_call(c,target,3);case UINT64_C(0x7001000630):return child_routes2_call(c,target,4);case UINT64_C(0x70010021e0):return child_routes2_call(c,target,5);case UINT64_C(0x7001000570):return child_routes2_call(c,target,6);case UINT64_C(0x7001000990):return child_routes2_call(c,target,7);case UINT64_C(0x70010009c0):return child_routes2_call(c,target,8);case UINT64_C(0x7001000a50):return child_routes2_call(c,target,9);case UINT64_C(0x7001000a70):return child_routes2_call(c,target,10);case UINT64_C(0x7001000ab0):return child_routes2_call(c,target,11);case UINT64_C(0x7001000910):return child_routes2_call(c,target,12);case UINT64_C(0x7001001c90):return child_routes2_call(c,target,13);case UINT64_C(0x7001001d20):return child_routes2_call(c,target,14);case UINT64_C(0x7001001d30):return child_routes2_call(c,target,15);case UINT64_C(0x7001001d40):return child_routes2_call(c,target,16);case UINT64_C(0x7001000180):return child_routes2_call(c,target,17);case UINT64_C(0x70010016c0):return child_setjmp(c,1);case UINT64_C(0x7001002220):return child_mutate_call(c,target,5);case UINT64_C(0x7001002290):return child_gmtime_local(c,target,1);case UINT64_C(0x70010022a0):return child_ftime64(c);case UINT64_C(0x70010022e0):return child_gmtime_local(c,target,0);case UINT64_C(0x70010024e0):return child_winmm(c,target,1);case UINT64_C(0x70010024f0):return child_winmm(c,target,0);case UINT64_C(0x7001002510):return child_winmm(c,target,2);case UINT64_C(0x7001000cc0):return child_ws2_call(c,target);case UINT64_C(0x7001000cd0):return child_ws2_call(c,target);case UINT64_C(0x7001000cf0):return child_ws2_call(c,target);case UINT64_C(0x7001000d10):return child_ws2_call(c,target);case UINT64_C(0x7001000d20):return child_ws2_call(c,target);case UINT64_C(0x7001000d30):return child_ws2_call(c,target);case UINT64_C(0x7001000d50):return child_ws2_call(c,target);case UINT64_C(0x7001000d60):return child_ws2_call(c,target);case UINT64_C(0x7001000d70):return child_ws2_call(c,target);case UINT64_C(0x7001000d90):return child_ws2_call(c,target);case UINT64_C(0x7001000da0):return child_ws2_call(c,target);case UINT64_C(0x7001000db0):return child_ws2_call(c,target);case UINT64_C(0x7001000dc0):return child_ws2_call(c,target);case UINT64_C(0x7001000dd0):return child_ws2_call(c,target);case UINT64_C(0x7001000de0):return child_ws2_call(c,target);case UINT64_C(0x7001000df0):return child_ws2_call(c,target);case UINT64_C(0x7001000e00):return child_ws2_call(c,target);case UINT64_C(0x7001000e10):return child_ws2_call(c,target);case UINT64_C(0x7001000e20):return child_ws2_call(c,target);case UINT64_C(0x7001000e30):return child_ws2_call(c,target);case UINT64_C(0x7001000e60):return child_ws2_call(c,target);case UINT64_C(0x7001000e70):return child_ws2_call(c,target);case UINT64_C(0x7001000e80):return child_ws2_call(c,target);case UINT64_C(0x7001000e90):return child_ws2_call(c,target);case UINT64_C(0x7001000ea0):return child_ws2_call(c,target);\ncase UINT64_C(0x7001001940):return child_crt_exit_call(c,target,0);\ncase UINT64_C(0x7001001920):return child_crt_exit_call(c,target,1);\ncase UINT64_C(0x7001001870):return child_crt_exit_call(c,target,2);\ncase UINT64_C(0x7001001930):return child_crt_exit_call(c,target,3);\ncase UINT64_C(0x7001001860):return child_crt_exit_call(c,target,4);\ncase UINT64_C(0x7001001880):return child_crt_exit_call(c,target,5);\ncase UINT64_C(0x7001001970):return child_crt_exit_call(c,target,6);\ncase UINT64_C(0x7001001980):return child_crt_exit_call(c,target,7);\ncase UINT64_C(0x7001001850):return child_crt_exit_call(c,target,8);\ncase UINT64_C(0x70010007b0):return child_crt_exit_call(c,target,9);\ncase UINT64_C(0x70010009e0):return child_window_routes(c,target,0);\ncase UINT64_C(0x7001000a00):return child_window_routes(c,target,1);\ncase UINT64_C(0x7001000a40):return child_window_routes(c,target,2);\ncase UINT64_C(0x7001000a30):return child_window_routes(c,target,3);\ncase UINT64_C(0x7001000a20):return child_window_routes(c,target,4);\ncase UINT64_C(0x7001000a60):return child_window_routes(c,target,5);\ncase UINT64_C(0x7001000a80):return child_window_routes(c,target,6);\ncase UINT64_C(0x7001000bb0):return child_shell_execute(c);\ncase UINT64_C(0x70010004e0):return child_file_async_call(c,target,0);\ncase UINT64_C(0x7001000520):return child_file_async_call(c,target,1);\ncase UINT64_C(0x7001000c10):return child_istream_create(c);\n')
    # Typed guest IStream vtable band (istream_hglobal64.h): dispatch-only 0x7f43000000..+16*14
    # entries, reachable only through the armed CreateStreamOnHGlobal object cell (guest
    # "mov rax,[rcx]; call [rax+N]" sites). Unarmed band targets keep the previous
    # switch-default stop (rip=target, SE_TARGET). The band is outside every mapped range
    # and every other gate (msvcp vthunks end at 0x7f42000000).
    source = replace_once(source, 'switch(target){', 'if(se_istream_is_thunk64(target))return child_istream_call(c,target);\nswitch(target){')
    # Tail trampoline: the first dispatch level of each nesting loops on SE_TAIL_PENDING (rip already set);
    # the thread-local flag is consumed by the immediate inner call, so nested se_call levels loop again.
    # A host call's sentinel (SE_HOST_RETURN_MARKER64, runtime.h) is never dispatched: after a
    # return-prediction miss the pending status goes back up to the host frame that owns it.
    # perfstats64.h: one racy counter add per real dispatch() entry (the tail
    # wrapper loop re-enters here, so each SE_TAIL_PENDING retry counts once).
    source = replace_once(source, 'static int dispatch(SeCpu *c,uint64_t target){\n    SePlatform p={c,', 'static int dispatch_impl(SeCpu *c,uint64_t target){\n    if(se_process_exit_pending64(&child_crt_exit))return c->error=SE_PROCESS_EXIT; /* all guest threads stop at their next dispatch */\n    {static __thread int tail_inner;if(!tail_inner){int tail_rc;do{tail_inner=1;tail_rc=dispatch(c,target);tail_inner=0;target=c->rip;}while(tail_rc==SE_TAIL_PENDING&&!SE_HOST_RETURN_MARKER64(target));return tail_rc;}tail_inner=0;}\n    se64_perf_dispatch64(target);\n    SePlatform p={c,')
    # Parallel mode only: synthetic BIL import thunks take the process gate around their full provider dispatch.
    # perfstats64.h SE64_PERF_TIMING=1: the outermost dispatch() of each host
    # thread is one timing frame (guest threads are host threads here), so the
    # ns an import spends before the guest steps again lands in exactly one
    # bucket; nested dispatch levels (tail retries, imports that re-enter the
    # driver) only unwind the frame. Token 0 = timing off: one flag test.
    source += r'''
static int dispatch(SeCpu *c,uint64_t target){
 SeExecutionTurn*turn=c?(SeExecutionTurn*)c->execution_context:NULL;
 int bracket=(turn&&turn->parallel&&target>=UINT64_C(0x7000000000)&&target<UINT64_C(0x8000000000));
 if(bracket&&se_execution_import_begin(turn))return c->error=SE_TARGET;
 static __thread Se64PerfFrame perf_frame;
 uint64_t perf_tok=se64_perf_dispatch_time_enter64(&perf_frame);
 int rc=dispatch_impl(c,target);
 se64_perf_dispatch_time_end64(target,&perf_frame,perf_tok);
 if(bracket&&se_execution_import_end(turn))return c->error=SE_TARGET;
 return rc;
}
'''
    # Guest time dilation wiring (time_scale64.h): every clock/timeout route takes the
    # shared opt-in scale; unset SE64_TIME_SCALE keeps the identity wrappers.
    source = replace_once(source, '#include "guest_threads.h"', '#include "guest_threads.h"\n#include "time_scale64.h"')
    source = replace_once(source, 'case UINT64_C(0x7001000880):if(child_dispatch_armed)return se_execution_sleep_import(c,c->execution_context);c->rip=target;return c->error=SE_TARGET;', 'case UINT64_C(0x7001000880):if(child_dispatch_armed)return se_execution_sleep_import_scaled(c,c->execution_context,child_time_scale());c->rip=target;return c->error=SE_TARGET;')
    source = replace_once(source, ' int rc=se_execution_wait_import(c,turn,&events,&semaphores,&guest_threads.native);\n se64_sync_record_at(c,pc,SE64_SYNC_WAIT_OUT', ' int rc=se_execution_wait_import_scaled(c,turn,&events,&semaphores,&guest_threads.native,child_time_scale());\n se64_sync_record_at(c,pc,SE64_SYNC_WAIT_OUT')
    source = replace_once(source, 'uint64_t pc=c->rip;int rc=se_tickcount32_import(c,se_posix_tickcount32,NULL);', 'child_guest_ticks.scale=&child_time_scale_state;uint64_t pc=c->rip;int rc=se_tickcount32_import(c,se_scaled_tickcount64,&child_guest_ticks);')
    source = replace_once(source, 'child_queue.tick=se_posix_tickcount32;', 'child_queue.tick=se_scaled_tickcount64;child_queue.tick_context=&child_guest_ticks;')
    source = replace_once(source, 'if(se_advancing_filetime64(&child_xtime_clock,((UINT64_C(1793113200)+UINT64_C(11644473600))*UINT64_C(10000000)),&ft))return c->error=SE_TARGET;', 'if(se_advancing_filetime64_scaled(&child_xtime_clock,child_time_scale(),((UINT64_C(1793113200)+UINT64_C(11644473600))*UINT64_C(10000000)),&ft))return c->error=SE_TARGET;')
    source = replace_once(source, 'static int child_utc_clock(void*p,uint64_t*out){(void)p;return se_advancing_filetime64(&child_xtime_clock,CHILD_DECLARED_UTC_FILETIME,out);}', 'static int child_utc_clock(void*p,uint64_t*out){(void)p;return se_advancing_filetime64_scaled(&child_xtime_clock,child_time_scale(),CHILD_DECLARED_UTC_FILETIME,out);}')
    source = replace_once(source, 'int rc=se_thrd_sleep_import64(c,c->execution_context,child_utc_clock,NULL);static unsigned logs;', 'int rc=se_thrd_sleep_import64_scaled(c,c->execution_context,child_utc_clock,NULL,child_time_scale());static unsigned logs;')
    source = replace_once(source, 'if(counter&&se_advancing_counter64(&child_perf_counter,se_perf_post_prefix_anchor64(fixture_counter(NULL)),&value)){', 'if(counter&&se_advancing_counter64_scaled(&child_perf_counter,child_time_scale(),se_perf_post_prefix_anchor64(fixture_counter(NULL)),&value)){')
    source = replace_once(source, 'case 0:rc=se_winmm_time_get_time_import(c,se_posix_tickcount32,NULL);break;', 'case 0:rc=se_winmm_time_get_time_import(c,se_scaled_tickcount64,&child_guest_ticks);break;')
    source = replace_once(source, 'case 3:rc=se_sleep_ex_import64(c,turn);break;', 'case 3:rc=se_sleep_ex_import64_scaled(c,turn,child_time_scale());break;')
    source = replace_once(source, 'int rc=se_execution_wait_multi_import64(c,turn,&events,&semaphores,&guest_threads.native,&child_mutexes);\n se64_sync_record_at(c,pc,SE64_SYNC_WAIT_OUT', 'int rc=se_execution_wait_multi_import64_scaled(c,turn,&events,&semaphores,&guest_threads.native,&child_mutexes,child_time_scale());\n se64_sync_record_at(c,pc,SE64_SYNC_WAIT_OUT')
        # round21:se64-glm-k32sysinfo: post-prefix system-info family. Four already-routed
    # prefix-fixture labels are replaced IN PLACE (no new cases; ROOT RULE 01:40). The
    # unarmed strict prefix AND the armed prefix replay keep the exact original fixture
    # expressions (child_sysinfo_live is false until child_after_strict_prefix, which is
    # only set inside the armed child-dispatch block); post-prefix the routes go live with
    # values CONSISTENT with the accepted prefix fixture profile: GetSystemInfo returns
    # the same 8-CPU/4096/65536 SYSTEM_INFO const without the 8-call fixture budget (the
    # 9th original call previously stopped SE_TARGET); GetTickCount64 latches the prefix
    # fixture uptime 0x123456789 once and then advances with native monotonic ms (scaled
    # by the shared SE64_TIME_SCALE divisor like every other guest clock; the frozen
    # constant made every GetTickCount64 delta post-prefix read zero); InitializeSListHead
    # writes the real all-zero 16-byte x64 header (the +8=1 payload is a prefix fixture
    # artifact both sides injected); GetSystemTimeAsFileTime returns the same advancing
    # declared-UTC clock as _Xtime_get_ticks/time() instead of the frozen per-case
    # fixture[5] value (~year 29800, overflows MS STL tick math). GlobalMemoryStatusEx
    # (thread-seeded fixture profile), GetUserNameA ("se64-user") and GetStartupInfoW
    # (104-byte declared launch) are unbounded and constant post-prefix: kept unchanged.
    sysinfo_wrap = r'''/* round21:se64-glm-k32sysinfo: post-prefix system-info live routes. */
static SeSysinfoTick64 child_sysinfo_ticks={.gate=PTHREAD_MUTEX_INITIALIZER};
static int child_sysinfo_live(SeCpu*c){
 SeExecutionTurn*turn=c->execution_context;
 return child_dispatch_armed&&child_after_strict_prefix&&turn&&turn->held;
}
static int child_sysinfo_tick64(void*context,uint64_t*out){
 (void)context;uint64_t anchor;if(!guest_fixture_uptime(NULL,&anchor))return 0;
 se_sysinfo_tick64_anchor(&child_sysinfo_ticks,anchor,child_time_scale());
 return se_sysinfo_tick64_provider(&child_sysinfo_ticks,out);
}
static int child_sysinfo_filetime(SeCpu*c){
 uint64_t ft;if(child_utc_clock(NULL,&ft)){c->rip=UINT64_C(0x7001000870);return c->error=SE_TARGET;}
 return se_system_time_as_filetime_import64(c,ft);
}
/* _time64: declared-UTC seconds from the same clock; unarmed prefix keeps fixture_platform_time. */
static int child_time64(SeCpu*c){
 uint64_t pc=c->rip;int rc=se_wall_time64_import(c,se_wall_live_seconds64,(void*)&child_wall_live);static unsigned logs;
 if(logs++<8||rc)fprintf(stderr,"original__time64 callsite=0x%llx result=0x%llx status=%d advancing_anchored_profile=1\n",(unsigned long long)pc,(unsigned long long)c->r[0],rc);
 if(rc==SE_TARGET)c->rip=UINT64_C(0x70010022c0);return rc;
}
'''
    source = replace_once(source, 'case UINT64_C(0x70010022c0):return fixture_platform_time(c);', 'case UINT64_C(0x70010022c0):return child_sysinfo_live(c)?child_time64(c):fixture_platform_time(c);')
    source = replace_once(source, 'static int dispatch_impl(SeCpu *c,uint64_t target){', sysinfo_wrap+'static int dispatch_impl(SeCpu *c,uint64_t target){')
    source = replace_once(source, 'case UINT64_C(0x70010001e0):return fixture_platform_system(c);', 'case UINT64_C(0x70010001e0):return child_sysinfo_live(c)?se_get_system_info_import(c,&platform_system):fixture_platform_system(c);')
    source = replace_once(source, 'case UINT64_C(0x7001000670):return se_tickcount64_import(c,guest_fixture_uptime,NULL);', 'case UINT64_C(0x7001000670):return se_tickcount64_import(c,child_sysinfo_live(c)?child_sysinfo_tick64:guest_fixture_uptime,NULL);')
    source = replace_once(source, 'case UINT64_C(0x7001000760):return se_crt_import(c,&crt,10);', 'case UINT64_C(0x7001000760):return child_sysinfo_live(c)?se_slist_init_import64(c):se_crt_import(c,&crt,10);')
    source = replace_once(source, 'case UINT64_C(0x7001000870):return se_startup_import(c,&p,0);', 'case UINT64_C(0x7001000870):return child_sysinfo_live(c)?child_sysinfo_filetime(c):se_startup_import(c,&p,0);')
    source = replace_once(source, '#include "seh_runtime64.h"', '#include "seh_runtime64.h"\n#include "slist64.h"\n#include "sysinfo_live64.h"')
    # Sleep is legal in every phase; the main-first scheduler parks workers
    # before guest entry until the checkpoint, including across native waits.
    # The process completion table has no per-thread APC identity/delivery, so
    # alertable SleepEx supports only an empty table throughout its wait.
    sleep_wrap = r'''static int child_sleep_pending(void*context){
 (void)context;return child_file_async.count!=0;
}
static int child_sleep_gate(SeCpu*c,uint64_t thunk,unsigned api){
 (void)thunk;
 return se_sleep_gate_import64(c,api,child_time_scale(),child_sleep_pending,NULL);
}
'''
    source = replace_once(source, '#include "thread_misc64.h"', '#include "thread_misc64.h"\n#include "sleep_gate64.h"')
    source = replace_once(source, 'static int dispatch_impl(SeCpu *c,uint64_t target){', sleep_wrap+'static int dispatch_impl(SeCpu *c,uint64_t target){')
    source = replace_once(source, 'case UINT64_C(0x7001000880):if(child_dispatch_armed)return se_execution_sleep_import_scaled(c,c->execution_context,child_time_scale());c->rip=target;return c->error=SE_TARGET;', 'case UINT64_C(0x7001000880):return child_sleep_gate(c,target,SE_SLEEP64_SLEEP);')
    source = replace_once(source, 'case UINT64_C(0x7001000480):return child_thread_misc(c,target,2);', 'case UINT64_C(0x7001000480):return child_sleep_gate(c,target,SE_SLEEP64_SWITCH);')
    source = replace_once(source, 'case UINT64_C(0x7001000530):return child_thread_misc(c,target,3);', 'case UINT64_C(0x7001000530):return child_sleep_gate(c,target,SE_SLEEP64_SLEEP_EX);')
    # Clock polling may consume an entire serialized turn. Preempt before
    # sampling, after the tail trampoline, once per actual provider entry.
    source = replace_once(source, '#include "sleep_gate64.h"', '#include "sleep_gate64.h"\n#include "time_query_yield64.h"')
    source = replace_once(source, '    se64_perf_dispatch64(target);', '    if(se_time_query_point64(c,child_after_strict_prefix,target))return c->error;\n    se64_perf_dispatch64(target);')
    # Save/load profile: keep the strict prefix on its original registry; all
    # per-run save opens (including readers) share the writable registry so the
    # symmetric Win32 share check sees every save handle. Seek/time follow it.
    source = replace_once(source, 'static int child_file_time(SeCpu*c){',
                          'static SeFile64*child_save_registry(uint64_t token);\nstatic int child_file_time(SeCpu*c){')
    source = replace_once(source, ' int rc=se_get_file_time_import(c,&native_files);',
                          ' int rc=se_get_file_time_import(c,child_save_registry(token));')
    source = replace_once(source, ' int fast=child_file_fast_ready&&se_file_fast_index(&child_file_fast,token)>=0;\n int rc=fast?se_file_fast_seek_import(c,&child_file_fast):se_set_file_pointer_ex_import(c,&native_files);',
                          ' SeFile64*registry=child_save_registry(token);\n int fast=registry==&native_files&&child_file_fast_ready&&se_file_fast_index(&child_file_fast,token)>=0;\n int rc=fast?se_file_fast_seek_import(c,&child_file_fast):se_set_file_pointer_ex_import(c,registry);')
    source = replace_once(source, 'if(pthread_mutex_lock(&native_files.gate))_exit(13);int index=se_file64_index(&native_files,token);off_t position=index<0?-1:lseek(native_files.files[index].fd,0,SEEK_CUR);pthread_mutex_unlock(&native_files.gate);',
                          'if(pthread_mutex_lock(&registry->gate))_exit(13);int index=se_file64_index(registry,token);off_t position=index<0?-1:lseek(registry->files[index].fd,0,SEEK_CUR);pthread_mutex_unlock(&registry->gate);')
    source = replace_once(source, 'child_writer_mappings[1]=folder_mappings[1];\n child_writer_folders=',
                          'child_writer_mappings[1]=folder_mappings[1];\n child_writer_mappings[0].writable=child_writer_mappings[1].writable=1;\n child_writer_folders=')
    source = replace_once(source, 'child_writer_files.writable=1;child_writer_files.guest_cwd=',
                          'child_writer_files.writable=1;child_writer_files.save_opens=1;child_writer_files.guest_cwd=')
    source = replace_once(source, 'static int child_create_file_any(SeCpu*c){',
                          'static SeFile64*child_save_registry(uint64_t token){return child_writer_token(token)?&child_writer_files:&native_files;}\nstatic int child_create_file_any(SeCpu*c){')
    source = replace_once(source, ' if(!child_dispatch_armed||(uint32_t)se_winarg(c,1)!=UINT32_C(0x40000000))return fixture_file_call(c,0);',
                          ' if(!child_dispatch_armed)return fixture_file_call(c,0);\n'
                          ' SeCpu probe=*c;char joined[260];int save=se_save_path_read64(&probe,se_winarg(&probe,0),platform_attributes.guest_cwd,joined)&&se_file64_save_name(joined);\n'
                          ' if(!save&&!((uint32_t)se_winarg(c,1)&UINT32_C(0x40000000)))return fixture_file_call(c,0);')
    # The generic attribute fixture only maps Game. Per-run Documents queries
    # must resolve Documents before either the main fixture or child backend.
    source = replace_once(source, 'static int child_file_attributes(SeCpu*c){',
                          'static int child_file_attributes(SeCpu*c){\n'
                          ' if(child_dispatch_armed){SeCpu probe=*c;char path[260];\n'
                          '  if(se_save_path_read64(&probe,se_winarg(&probe,0),platform_attributes.guest_cwd,path)&&se_save_path_profile64(path)){\n'
                          '   SeFolders64 folders={folder_mappings,2,SE_FOLDER_ASCII_CASEFOLD};SeFileAttributes64 state={&folders,platform_attributes.guest_cwd};return se_file_attributes_ex_a_import(c,&state);}}')
    # Save tokens must use their registry even when the optional mmap fast-read
    # profile is disabled. The ordinary Game-reader capture path is unchanged.
    source = replace_once(source, 'child_dispatch_armed&&child_fast_reads()?child_file_read(c):fixture_file_call(c,2)',
                          'child_dispatch_armed&&(child_writer_token(se_winarg(c,0))||child_fast_reads())?child_file_read(c):fixture_file_call(c,2)')
    source = replace_once(source, 'child_dispatch_armed&&child_fast_reads()?child_file_size(c):fixture_file_call(c,1)',
                          'child_dispatch_armed&&(child_writer_token(se_winarg(c,0))||child_fast_reads())?child_file_size(c):fixture_file_call(c,1)')
    fast_ensure = 'if(child_file_fast_ensure(c,token))return c->error;'
    if source.count(fast_ensure) != 2:
        raise ValueError('save routing expected exactly two fast-ensure anchors')
    source = source.replace(fast_ensure, 'if(!child_writer_token(token)&&child_file_fast_ensure(c,token))return c->error;')
    from script_events_driver64 import patch_script_events64
    source = patch_script_events64(source)
    from player_input_driver64 import patch_player_input64
    source = patch_player_input64(source)
    from apc_driver64 import patch_apc_driver64
    source = patch_apc_driver64(source)
    from wic_driver64 import patch_wic_driver64
    source = patch_wic_driver64(source)
    from xaudio_mixer_driver64 import patch_xaudio_mixer_driver64
    source = patch_xaudio_mixer_driver64(source)
    from cartpose_driver64 import patch_cartpose_driver64
    source = patch_cartpose_driver64(source)
    from prefs_profile_driver64 import patch_prefs_profile64
    source = patch_prefs_profile64(source)
    from process_shutdown_driver64 import patch_process_shutdown64
    source = patch_process_shutdown64(source)
    from logical_output_driver64 import patch_logical_output64
    source = patch_logical_output64(source)
    return source
