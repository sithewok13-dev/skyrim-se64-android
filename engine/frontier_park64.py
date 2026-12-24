"""Pure source transformer candidate; DOES NOT write any existing source.

Apply last to a generated driver, after child_pool_probe.patch_driver and
pool_main_probe.patch_main. Root must copy frontier_park64.h into fixture.
Unknown instruction/provider failures retain the existing _exit(90) path.
"""
def once(source, old, new):
    if source.count(old) != 1:
        raise ValueError('parking candidate expected unique anchor: '+old[:90])
    return source.replace(old, new, 1)

HELPERS = r'''
static SeFrontierParks64 child_frontier_parks;
static void child_park_actual_unknown(SeCpu*c,uint64_t target,uint64_t callsite){
 if(!child_dispatch_armed||!child_frontier_parks.enabled||
    c->execution_context==&main_guest_turn)return;
 SeCpu peek=*c;peek.error=0;
 uint64_t id=se_load(&peek,c->gs_base+0x48,8),ret=se_load(&peek,c->r[4],8);
 if(peek.error||id<guest_threads.config.first_id||
    (id-guest_threads.config.first_id)%4)return;
 uint64_t slot=(id-guest_threads.config.first_id)/4;
 if(slot>=SE_THREAD_MAX||slot>=guest_threads.native.count||
    &guest_threads.slots[slot].cpu!=c||
    c->execution_context!=&guest_threads.slots[slot].turn)return;
 fprintf(stderr,"child_frontier target=0x%llx rip=0x%llx error=%d tid=%llu steps=%llu rcx=0x%llx rdx=0x%llx r8=0x%llx r9=0x%llx\n",(unsigned long long)target,(unsigned long long)c->rip,c->error,(unsigned long long)id,(unsigned long long)c->steps,(unsigned long long)c->r[1],(unsigned long long)c->r[2],(unsigned long long)c->r[8],(unsigned long long)c->r[9]);
 for(unsigned i=0;i<16;++i)fprintf(stderr,"child_gpr[%u]=0x%llx%s",i,(unsigned long long)c->r[i],i==15?"\n":" ");
 fprintf(stderr,"parked_child_frontier tid=%llu slot=%llu target=0x%llx callsite=0x%llx return=0x%llx origin=unresolved_dispatch native_completion=0\n",(unsigned long long)id,(unsigned long long)slot,(unsigned long long)target,(unsigned long long)callsite,(unsigned long long)ret);
 fflush(stderr);
 se_frontier_park_unknown64(&child_frontier_parks,c,
  SE_FRONTIER_UNKNOWN_DISPATCH64,(unsigned)slot,target,callsite,ret,id);
}
static void child_frontier_drain(SeCpu*c){
 if(!child_frontier_parks.enabled)return;
 if(!main_guest_turn.held)_exit(92);
 /* Fixed, bounded diagnostic drain. No main guest instruction is resumed. */
 if(se_execution_leave(&main_guest_turn))_exit(92);
 struct timespec delay={0,200000000};
 while(nanosleep(&delay,&delay)&&errno==EINTR){}
 struct timespec limit;if(clock_gettime(CLOCK_REALTIME,&limit))_exit(92);
 limit.tv_sec+=10;
 if(SE64_OS_MUTEX_TIMEDLOCK(&guest_execution.gate,&limit))_exit(7);
 main_guest_turn.held=1;se_execution_refresh(c,&main_guest_turn);
 pthread_mutex_lock(&child_frontier_parks.gate);
 fprintf(stderr,"diagnostic_frontier_parking enabled=1 parked=%u original_concurrent_oracle=0 boot_proof=0\n",child_frontier_parks.count);
 for(unsigned i=0;i<SE_FRONTIER_PARK_MAX64;++i){
  const SeFrontierStop64*s=&child_frontier_parks.slots[i];
  if(s->parked)fprintf(stderr,"parked_child_state tid=%llu slot=%u target=0x%llx rip=0x%llx error=%d steps=%llu finished=0\n",(unsigned long long)s->thread_id,i,(unsigned long long)s->target,(unsigned long long)s->cpu.rip,s->cpu.error,(unsigned long long)s->cpu.steps);
 }
 pthread_mutex_unlock(&child_frontier_parks.gate);
}
'''

def patch_frontier_parking(driver):
    driver = once(driver, '#include "guest_threads.h"',
                  '#include "guest_threads.h"\n#include "frontier_park64.h"')
    driver = once(driver, 'static int dispatch(SeCpu*,uint64_t);',
                  HELPERS+'\nstatic int dispatch(SeCpu*,uint64_t);')
    driver = once(driver, 'main_guest_turn=(SeExecutionTurn){&guest_execution,0,96000001,&heap};', r'''main_guest_turn=(SeExecutionTurn){&guest_execution,0,96000001,&heap};
         const char*park_env=getenv("SE64_PARK_CHILD_FRONTIERS");
         if(park_env&&strcmp(park_env,"1"))_exit(12);
         if(park_env&&(!child_dispatch_armed||!getenv("SE64_MAIN_CONTINUE")))_exit(12);
         if(park_env&&se_frontier_parks_setup64(&child_frontier_parks,&guest_execution,&main_guest_turn,1))_exit(92);
''')
    driver = once(driver,
        'child_observe_dispatch_object(c,target);c->rip=target;return c->error=SE_TARGET;',
        'child_observe_dispatch_object(c,target);{uint64_t unknown_callsite=c->rip;'
        'c->rip=target;c->error=SE_TARGET;'
        'child_park_actual_unknown(c,target,unknown_callsite);return c->error;}')
    report_call = '(void)se64_write_main_continuation_report64("main-continuation.json",target,c.rip,status,fragments,c.r[1],c.r[2],c.r[8],c.r[9],c.r[4],(unsigned)state[18]);'
    if driver.count(report_call + '\n        }') == 1:
        driver = once(driver, report_call + '\n        }',
                      report_call + '\n         child_frontier_drain(&c);\n        }')
    else:
        driver = once(driver, 'if(fclose(report))_exit(11);\n        }',
                      'if(fclose(report))_exit(11);\n         child_frontier_drain(&c);\n        }')
    return driver

def parse_parked_frontiers(log):
    """Every admitted frontier retains its own thread and actual callsite."""
    import re
    pattern = (r'^parked_child_frontier tid=(\d+) slot=(\d+) '
               r'target=(0x[0-9a-f]+) callsite=(0x[0-9a-f]+) '
               r'return=(0x[0-9a-f]+) origin=unresolved_dispatch native_completion=0$')
    return [dict(thread_id=int(tid),slot=int(slot),target=target,
                 callsite=pc,return_pc=ret)
            for tid,slot,target,pc,ret in re.findall(pattern,log,re.M)]
