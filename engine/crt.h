/* Stateful, bounded Win64 CRT startup services. Independent implementation.
 * No host pointers are exposed. Inputs are explicit argv/env vectors from the
 * embedding platform, not a fabricated successful command-line/environment API.
 * This does not implement UCRT file I/O, locale conversion, malloc or Win32.
 */
#ifndef SE64_CRT_H
#define SE64_CRT_H
#include "abi.h"
#include <stdio.h>
#include <pthread.h>
#include <locale.h>
#include <stdlib.h>
#include <errno.h>
#include <fenv.h>
/* Provider bookkeeping/budget exhaustion is not a guest Windows allocation
 * failure. Diagnose without reading guest memory or consuming its return.
 * Only the CPU stop code changes; callers must preflight before mutation. */
static inline uint64_t se_capacity_stop64(SeCpu*c,const char*resource,uint64_t used,uint64_t limit,uint64_t request){
 fprintf(stderr,"se64_capacity_stop resource=%s used=%llu limit=%llu request=%llu rip=0x%llx\n",resource,(unsigned long long)used,(unsigned long long)limit,(unsigned long long)request,(unsigned long long)c->rip);
 c->error=SE_TARGET;return 0;
}
enum {SE_CRT_INITTERM,SE_CRT_INITTERM_E,SE_CRT_APP,SE_CRT_FMODE,SE_CRT_PCOMMODE,
      SE_CRT_ATEXIT,SE_CRT_ARGV,SE_CRT_ENV,SE_CRT_LOCALE,SE_CRT_MATHERR,SE_CRT_SLIST,
      SE_CRT_ONEXIT_INIT,SE_CRT_ONEXIT_REGISTER,SE_CRT_NEW_MODE,SE_CRT_MEMSET,SE_CRT_MEMCPY,SE_CRT_TOLOWER,SE_CRT_STRICMP,SE_CRT_VSPRINTF_S,SE_CRT_STRNCPY_S,SE_CRT_STRNICMP,SE_CRT_MEMMOVE,SE_CRT_VSPRINTF,SE_CRT_STRCPY_S};
enum {CRT_APP=0,CRT_FMODE=4,CRT_COMMODE=8,CRT_ERRNO=12,CRT_LOCALE=16,CRT_ARGC=20,
      CRT_ARGV=24,CRT_ENV=32,CRT_NEW_MODE=40,CRT_MATHERR=48,CRT_EXITS=56,CRT_EXITV=64,CRT_EXIT_MAX=16384,
      CRT_ARGC_INPUT=0x20040,CRT_ARGV_INPUT=0x20048,CRT_ENV_INPUT=0x20050,CRT_POOL=0x20100};
#define SE_CRT_RESUME UINT64_C(0x7002000000)
_Static_assert(SE_HOST_RETURN_MARKER_EXACT64(SE_CRT_RESUME),"a host call sentinel must be listed in runtime.h");
/* round21:se64-vb-threads: the UCRT atexit/onexit table (CRT_EXITS counter +
 * CRT_EXITV vector in the process CRT pool) is process state; registration
 * and the LIFO exit walk both take this gate so parallel guest threads cannot
 * lose or duplicate entries. Held only across the table update, never across
 * a guest callback (an atexit handler may itself register atexit). */
static pthread_mutex_t se_crt_atexit_gate=PTHREAD_MUTEX_INITIALIZER;
typedef struct {
    uint64_t base,size,cursor;
    /* Optional native invalid-parameter provider. NULL is fail-fast. A custom
     * provider must explicitly allow return; guest handler marshalling is open. */
    int (*invalid_parameter)(SeCpu *);
} SeCrt;
static inline uint64_t se_crt_alloc(SeCpu *c,SeCrt *p,size_t n){
    if(p->cursor>p->size||n>p->size-p->cursor){c->error=SE_MEMORY;return 0;}
    uint64_t address=p->base+p->cursor;p->cursor+=n;return address;
}
static inline uint64_t se_crt_vector(SeCpu *c,SeCrt *p,const char *const *strings,unsigned *count){
    unsigned n=0;if(strings)while(strings[n]){if(++n>128){c->error=SE_STEPS;return 0;}}
    if(p->cursor>UINT64_MAX-7){c->error=SE_MEMORY;return 0;}p->cursor=(p->cursor+7)&~UINT64_C(7);
    uint64_t vector=se_crt_alloc(c,p,((size_t)n+1)*8);if(c->error)return 0;
    for(unsigned i=0;i<n;++i){
        size_t length=strlen(strings[i]);if(length==SIZE_MAX){c->error=SE_MEMORY;return 0;}
        uint64_t address=se_crt_alloc(c,p,length+1);if(c->error)return 0;
        uint8_t *out=se_ptr(c,address,length+1,1);if(!out)return 0;memcpy(out,strings[i],length+1);
        se_store(c,vector+(uint64_t)i*8,address,8);
    }
    se_store(c,vector+(uint64_t)n*8,0,8);*count=n;return vector;
}
static inline int se_crt_setup(SeCpu *c,SeCrt *p,uint64_t base,size_t size,
                                const char *const *argv,const char *const *env){
    if(base&15)return c->error=SE_ALIGNMENT;
    if(base>UINT64_MAX-size||size<CRT_POOL){return c->error=SE_MEMORY;}
    uint8_t *data=se_ptr(c,base,size,1);if(!data)return c->error;memset(data,0,size);
    *p=(SeCrt){base,size,CRT_POOL,NULL};se_store(c,base+CRT_FMODE,0x4000,4);se_store(c,base+CRT_LOCALE,2,4);
    unsigned argc=0,envc=0;uint64_t av=se_crt_vector(c,p,argv,&argc);
    uint64_t ev=se_crt_vector(c,p,env,&envc);(void)envc;if(c->error)return c->error;
    se_store(c,base+CRT_ARGC_INPUT,argc,4);se_store(c,base+CRT_ARGV_INPUT,av,8);se_store(c,base+CRT_ENV_INPUT,ev,8);
    return c->error;
}
#include "se_crt_win64.h"
static inline int se_crt_return(SeCpu *c,uint64_t value){
    uint64_t resume=se_crt_load8_fast64(c,c->r[4]);if(c->error)return c->error;
    c->r[0]=value;c->rip=resume;c->r[4]+=8;return SE_OK;
}
static inline int se_crt_callback(SeCpu *c,uint64_t target){
    /* Enter a Win64 callback with 32-byte home space and RSP % 16 == 8.
     * The saved import return slot stays ABOVE the reserved callback frame. */
    uint64_t saved=c->r[4];if(saved<40||((saved&15)!=8))return c->error=SE_ALIGNMENT;
    if(!se_ptr(c,saved-48,48,1))return c->error;
    c->r[4]-=40;
    if(se_host_call64(c,target,SE_CRT_RESUME))return c->error;
    if(c->r[4]!=saved-40)return c->error=SE_TARGET;
    c->r[4]=saved;return SE_OK;
}
static inline int se_crt_init_table(SeCpu *c,uint64_t first,uint64_t last,int errors){
    if(first>last||((first|last)&7))return c->error=SE_MEMORY;
    uint64_t result=0;
    for(uint64_t it=first;it<last;it+=8){
        if(++c->steps>c->step_limit)return c->error=SE_STEPS;
        uint64_t target=se_load(c,it,8);if(c->error)return c->error;if(!target)continue;
        if(se_crt_callback(c,target))return c->error;
        if(errors&&(result=(uint32_t)c->r[0]))break;
    }
    return se_crt_return(c,result);
}
static inline int se_crt_exit_callbacks(SeCpu *c,SeCrt *p){
    for(;;){
        pthread_mutex_lock(&se_crt_atexit_gate);
        uint64_t n=se_load(c,p->base+CRT_EXITS,8);if(c->error){pthread_mutex_unlock(&se_crt_atexit_gate);return c->error;}
        if(!n){pthread_mutex_unlock(&se_crt_atexit_gate);return SE_OK;}
        if(n>CRT_EXIT_MAX){pthread_mutex_unlock(&se_crt_atexit_gate);return c->error=SE_MEMORY;}
        if(++c->steps>c->step_limit){pthread_mutex_unlock(&se_crt_atexit_gate);return c->error=SE_STEPS;}
        uint64_t target=se_load(c,p->base+CRT_EXITV+(n-1)*8,8);
        if(c->error){pthread_mutex_unlock(&se_crt_atexit_gate);return c->error;}
        se_store(c,p->base+CRT_EXITS,n-1,8);
        pthread_mutex_unlock(&se_crt_atexit_gate);
        if(se_crt_callback(c,target))return c->error;
    }
}
/* Narrow Win64 formatting. Win64 va_list slots are eight bytes; Windows long
 * is 32-bit. Width/precision use the UCRT int domain, and output is staged in
 * growable native storage before any guest write. Standard snprintf clips
 * storage to count-1 while measuring the full result (including NULL/0 length
 * queries). Host allocation failure and an unrepresentable int return count
 * are named provider stops, not fabricated guest CRT errors.
 * C-locale finite f/F/e/E/g/G uses clean RN native snprintf; inf/NaN spelling,
 * nondefault locales, unsupported conversions/flags and invalid-handler cases
 * remain explicit stops. Native errno/fenv are preserved. */
typedef struct{uint8_t*bytes;size_t used,allocated,limit;int bounded;}SeFmtBuffer64;
/* UTF-16 staging for wide/positional formatters. Count even a clipped output
 * without allocating its padding. Limits come from the caller or int returns;
 * host allocation failure is a provider stop, never a fabricated CRT result. */
typedef struct{uint16_t*units;size_t used,allocated,limit;int bounded;}SeFmtUnits64;
static inline int se_fmt_units_append64(SeCpu*c,SeFmtUnits64*out,const void*src,size_t n,unsigned width,unsigned repeat){
    if(n>(size_t)INT32_MAX-out->used){se_capacity_stop64(c,"formatter_int_return",out->used,INT32_MAX,n);return -1;}
    if(out->bounded&&n>out->limit-out->used)return 0;
    size_t retained=out->used<out->limit?out->limit-out->used:0;if(retained>n)retained=n;
    if(retained){size_t need=out->used+retained;
        if(need>out->allocated){size_t capacity=out->allocated?out->allocated:128;
            while(capacity<need){if(capacity>(size_t)INT32_MAX/2){capacity=need;break;}capacity*=2;}
            int saved_errno=errno;uint16_t*grown=realloc(out->units,capacity*sizeof*grown);errno=saved_errno;
            if(!grown){se_capacity_stop64(c,"formatter_unit_storage",out->allocated,SIZE_MAX,capacity);return -1;}
            out->units=grown;out->allocated=capacity;
        }
        uint16_t*dst=out->units+out->used;
        if(width==2)memcpy(dst,src,retained*2);
        else if(width==1){const uint8_t*bytes=src;for(size_t i=0;i<retained;++i)dst[i]=bytes[i];}
        else for(size_t i=0;i<retained;++i)dst[i]=(uint16_t)repeat;
    }
    out->used+=n;return 1;
}
/* 1 appended, 0 destination too small, -1 explicit provider stop. src is
 * needed only for the retained prefix; byte>=0 selects repeated padding. */
static inline int se_fmt_append64(SeCpu*c,SeFmtBuffer64*out,const uint8_t*src,size_t n,int byte){
    if(n>(size_t)INT32_MAX-out->used){se_capacity_stop64(c,"formatter_int_return",out->used,INT32_MAX,n);return -1;}
    if(out->bounded&&n>out->limit-out->used)return 0;
    size_t retained=out->used<out->limit?out->limit-out->used:0;if(retained>n)retained=n;
    if(retained){
        size_t need=out->used+retained;
        if(need>out->allocated){size_t capacity=out->allocated?out->allocated:128;
            while(capacity<need){if(capacity>(size_t)INT32_MAX/2){capacity=need;break;}capacity*=2;}
            int saved_errno=errno;uint8_t*grown=realloc(out->bytes,capacity);errno=saved_errno;
            if(!grown){se_capacity_stop64(c,"formatter_host_storage",out->allocated,SIZE_MAX,capacity);return -1;}
            out->bytes=grown;out->allocated=capacity;
        }
        if(byte>=0)memset(out->bytes+out->used,byte,retained);else memcpy(out->bytes+out->used,src,retained);
    }
    out->used+=n;return 1;
}
static inline int se_fmt_float64(SeCpu*c,SeFmtBuffer64*out,uint64_t raw,int width,int precision,char conversion,
                                int left,int zero,int plus,int space,int alt){
    if((c->mxcsr&UINT32_C(0x6000))||((raw>>52)&2047)==2047)return c->error=SE_TARGET,-1;
    const struct lconv*state=localeconv();if(!state||!state->decimal_point||strcmp(state->decimal_point,"."))return c->error=SE_TARGET,-1;
    char spec[16];size_t k=0;spec[k++]='%';if(left)spec[k++]='-';if(zero)spec[k++]='0';if(plus)spec[k++]='+';if(space)spec[k++]=' ';if(alt)spec[k++]='#';
    spec[k++]='*';spec[k++]='.';spec[k++]='*';spec[k++]=conversion;spec[k]=0;
    double number;memcpy(&number,&raw,8);int saved_errno=errno;fenv_t saved;
    if(feholdexcept(&saved)){errno=saved_errno;return c->error=SE_TARGET,-1;}
    int failed=fesetenv(FE_DFL_ENV),n=-1;char*decimal=NULL;size_t retained=0;
    if(!failed){errno=0;n=snprintf(NULL,0,spec,width,precision,number);if(n<0)failed=1;}
    int too_small=!failed&&out->bounded&&(size_t)n>out->limit-out->used;
    if(!failed&&!too_small){retained=out->used<out->limit?out->limit-out->used:0;if(retained>(size_t)n)retained=(size_t)n;
        if(retained){decimal=malloc(retained+1);if(!decimal)failed=1;
            else if(snprintf(decimal,retained+1,spec,width,precision,number)!=n)failed=1;}}
    int restore=fesetenv(&saved);errno=saved_errno;
    if(failed||restore){free(decimal);errno=saved_errno;return c->error=SE_TARGET,-1;}
    if(too_small)return 0;
    int rc=se_fmt_append64(c,out,(const uint8_t*)decimal,(size_t)n,-1);free(decimal);errno=saved_errno;return rc;
}
static inline int se_crt_constraint(SeCpu *c,SeCrt *p,uint64_t buffer,uint64_t count,int error,uint32_t result){
    if(buffer&&count)se_store(c,buffer,0,1);
    se_store(c,p->base+CRT_ERRNO,(uint32_t)error,4);if(c->error)return c->error;
    if(!p->invalid_parameter)return c->error=SE_TRAP;
    if(!p->invalid_parameter(c)||c->error)return c->error?c->error:(c->error=SE_TRAP);
    return se_crt_return(c,result);
}
static inline int se_crt_vsprintf(SeCpu *c,SeCrt *p,int secure){
    uint64_t options=se_winarg(c,0),buffer=se_winarg(c,1),count=se_winarg(c,2),format=se_winarg(c,3),locale=se_winarg(c,4),arguments=se_winarg(c,5);
    if(c->error)return c->error;
    if(!se_ptr(c,c->r[4],8,0))return c->error;
    int standard=!secure&&(options&2);
    if(options&~(secure?UINT64_C(4):UINT64_C(7))||locale)return c->error=SE_TARGET;
    if(standard){if(!format||(!buffer&&count))return c->error=SE_TARGET;}
    else if(!buffer||!format||!count){if(!secure)return c->error=SE_TARGET;return se_crt_constraint(c,p,buffer,count,22,UINT32_MAX);}
    uint8_t*destination=secure?se_ptr(c,buffer,(size_t)count,1):NULL;if(c->error)return c->error;
    int caller_errno=errno;SeFmtBuffer64 out={.limit=count?(size_t)(count-1):0,.bounded=!standard};if(out.limit>(size_t)INT32_MAX)out.limit=INT32_MAX;
#define SE_FMT_RETURN(value) do{int se_fmt_rc64=(value);free(out.bytes);errno=caller_errno;return se_fmt_rc64;}while(0)
#define SE_FMT_APPEND(src,n,byte) do{int se_fmt_rc64=se_fmt_append64(c,&out,(src),(n),(byte));if(se_fmt_rc64<0)SE_FMT_RETURN(c->error);if(!se_fmt_rc64)goto too_small;}while(0)
    for(;;){
        if(++c->steps>c->step_limit)SE_FMT_RETURN(c->error=SE_STEPS);
        unsigned ch=(unsigned)se_load(c,format,1);if(c->error)SE_FMT_RETURN(c->error);if(format==UINT64_MAX)SE_FMT_RETURN(c->error=SE_MEMORY);++format;
        if(!ch){
            size_t copied=out.used<out.limit?out.used:out.limit;
            if(standard){if(count){destination=se_ptr(c,buffer,copied+1,1);if(!destination)SE_FMT_RETURN(c->error);if(copied)memcpy(destination,out.bytes,copied);destination[copied]=0;}}
            else{if(!secure){destination=se_ptr(c,buffer,out.used+1,1);if(!destination)SE_FMT_RETURN(c->error);}if(out.used)memcpy(destination,out.bytes,out.used);destination[out.used]=0;}
            SE_FMT_RETURN(se_crt_return(c,(uint32_t)out.used));
        }
        if(ch!='%'){uint8_t literal=(uint8_t)ch;SE_FMT_APPEND(&literal,1,-1);continue;}
#define SE_FMT_NEXT() do{ch=(unsigned)se_load(c,format,1);if(c->error)SE_FMT_RETURN(c->error);if(format==UINT64_MAX)SE_FMT_RETURN(c->error=SE_MEMORY);++format;}while(0)
#define SE_FMT_SLOT(value) do{value=se_load(c,arguments,8);if(c->error)SE_FMT_RETURN(c->error);if(arguments>UINT64_MAX-8)SE_FMT_RETURN(c->error=SE_MEMORY);arguments+=8;}while(0)
        SE_FMT_NEXT();if(ch=='%'){SE_FMT_APPEND(NULL,1,'%');continue;}
        unsigned left=0,zero=0,plus=0,space=0,alt=0;
        for(;;){if(ch=='-')left=1;else if(ch=='0')zero=1;else if(ch=='+')plus=1;else if(ch==' ')space=1;else if(ch=='#')alt=1;else break;SE_FMT_NEXT();}
        int64_t width=-1,precision=-1;uint64_t slot;
        if(ch=='*'){SE_FMT_SLOT(slot);int64_t w=(int32_t)(uint32_t)slot;if(w<0){left=1;w=-w;}width=w;SE_FMT_NEXT();}
        else if(ch>='1'&&ch<='9'){width=0;do{unsigned digit=ch-'0';if(width>(INT32_MAX-digit)/10)SE_FMT_RETURN(c->error=SE_TARGET);width=width*10+digit;SE_FMT_NEXT();}while(ch>='0'&&ch<='9');}
        if(width>INT32_MAX)SE_FMT_RETURN(c->error=SE_TARGET);
        if(ch=='.'){SE_FMT_NEXT();if(ch=='*'){SE_FMT_SLOT(slot);int64_t q=(int32_t)(uint32_t)slot;precision=q<0?-1:q;SE_FMT_NEXT();}
            else{precision=0;while(ch>='0'&&ch<='9'){unsigned digit=ch-'0';if(precision>(INT32_MAX-digit)/10)SE_FMT_RETURN(c->error=SE_TARGET);precision=precision*10+digit;SE_FMT_NEXT();}}}
        unsigned bits=32,length=0,long_only=0;
        if(ch=='h'){bits=16;length=1;SE_FMT_NEXT();if(ch=='h'){bits=8;SE_FMT_NEXT();}}
        else if(ch=='l'){length=1;SE_FMT_NEXT();if(ch=='l'){bits=64;SE_FMT_NEXT();}else long_only=1;}
        else if(ch=='z'||ch=='j'||ch=='t'){bits=64;length=1;SE_FMT_NEXT();}
        else if(ch=='I'){length=1;SE_FMT_NEXT();if(ch=='6'){SE_FMT_NEXT();if(ch!='4')SE_FMT_RETURN(c->error=SE_TARGET);bits=64;SE_FMT_NEXT();}
            else if(ch=='3'){SE_FMT_NEXT();if(ch!='2')SE_FMT_RETURN(c->error=SE_TARGET);bits=32;SE_FMT_NEXT();}else bits=64;}
        int integer=ch=='d'||ch=='i'||ch=='u'||ch=='x'||ch=='X'||ch=='o',is_signed=ch=='d'||ch=='i',floating=ch=='f'||ch=='F'||ch=='e'||ch=='E'||ch=='g'||ch=='G';
        if(!integer&&!floating&&ch!='s'&&ch!='c'&&ch!='p')SE_FMT_RETURN(c->error=SE_TARGET);
        int wide=long_only&&(ch=='s'||ch=='c');
        if(length&&!integer&&!wide&&!(floating&&long_only))SE_FMT_RETURN(c->error=SE_TARGET);
        if((plus||space)&&!is_signed&&!floating)SE_FMT_RETURN(c->error=SE_TARGET);
        if(alt&&ch!='x'&&ch!='X'&&ch!='o'&&!floating)SE_FMT_RETURN(c->error=SE_TARGET);
        if(zero&&!integer&&!floating)SE_FMT_RETURN(c->error=SE_TARGET);
        if((ch=='c'||ch=='p')&&precision>=0)SE_FMT_RETURN(c->error=SE_TARGET);
        uint64_t value;SE_FMT_SLOT(value);
        if(floating){int rc=se_fmt_float64(c,&out,value,(int)(width<0?0:width),(int)(precision<0?6:precision),(char)ch,left,zero,plus,space,alt);if(rc<0)SE_FMT_RETURN(c->error);if(!rc)goto too_small;continue;}
        uint8_t body[32],prefix[2];size_t body_length=0,prefix_length=0,zeros=0;uint64_t string=0;
        if(ch=='s'){
            if(!value){static const uint8_t null_text[]="(null)";body_length=precision>=0&&precision<6?(size_t)precision:6;memcpy(body,null_text,body_length);}
            else{string=value;for(;precision<0||(int64_t)body_length<precision;){if(++c->steps>c->step_limit)SE_FMT_RETURN(c->error=SE_STEPS);
                unsigned unit=(unsigned)se_load(c,value,wide?2:1);if(c->error)SE_FMT_RETURN(c->error);if(!unit)break;if(unit>0xff)SE_FMT_RETURN(c->error=SE_TARGET);
                if(value>UINT64_MAX-(wide?2u:1u))SE_FMT_RETURN(c->error=SE_MEMORY);value+=wide?2:1;if(body_length==INT32_MAX)SE_FMT_RETURN(c->error=SE_TARGET);++body_length;}}
        }else if(ch=='c'){if(wide&&(uint16_t)value>0xff)SE_FMT_RETURN(c->error=SE_TARGET);body[body_length++]=(uint8_t)value;}
        else if(ch=='p'){for(int shift=60;shift>=0;shift-=4){unsigned digit=(unsigned)((value>>shift)&15);body[body_length++]=(uint8_t)(digit<10?'0'+digit:'A'+digit-10);}}
        else{
            uint64_t magnitude;int negative=0;
            if(is_signed){int64_t v=bits==64?(int64_t)value:bits==32?(int64_t)(int32_t)value:bits==16?(int64_t)(int16_t)value:(int64_t)(int8_t)value;negative=v<0;magnitude=negative?UINT64_C(0)-(uint64_t)v:(uint64_t)v;}
            else magnitude=bits==64?value:bits==32?(uint32_t)value:bits==16?(uint16_t)value:(uint8_t)value;
            unsigned radix=(ch=='x'||ch=='X')?16:ch=='o'?8:10;uint8_t digits[24];size_t n=0;
            if(magnitude||precision!=0)do{unsigned digit=(unsigned)(magnitude%radix);digits[n++]=(uint8_t)(digit<10?'0'+digit:(ch=='X'?'A':'a')+digit-10);magnitude/=radix;}while(magnitude);
            if(precision>=0&&(size_t)precision>n)zeros=(size_t)precision-n;
            if(alt&&ch=='o'&&!zeros&&(!n||digits[n-1]!='0'))zeros=1;
            if(negative)prefix[prefix_length++]='-';else if(plus)prefix[prefix_length++]='+';else if(space)prefix[prefix_length++]=' ';
            if(alt&&radix==16&&n&&!(n==1&&digits[0]=='0')){prefix[0]='0';prefix[1]=(uint8_t)ch;prefix_length=2;}
            if(zero&&!left&&precision<0&&width>=0&&(size_t)width>prefix_length+zeros+n)zeros=(size_t)width-prefix_length-n;
            while(n)body[body_length++]=digits[--n];
        }
        size_t occupied=prefix_length+zeros+body_length,pad=width>=0&&(size_t)width>occupied?(size_t)width-occupied:0;
        if(!left)SE_FMT_APPEND(NULL,pad,' ');SE_FMT_APPEND(prefix,prefix_length,-1);SE_FMT_APPEND(NULL,zeros,'0');
        if(string){for(size_t k=0;k<body_length;++k){uint8_t unit=(uint8_t)se_load(c,string+k*(wide?2u:1u),wide?2:1);if(c->error)SE_FMT_RETURN(c->error);SE_FMT_APPEND(&unit,1,-1);}}
        else SE_FMT_APPEND(body,body_length,-1);
        if(left)SE_FMT_APPEND(NULL,pad,' ');
    }
 too_small:
    if(!secure)SE_FMT_RETURN(c->error=SE_TARGET);
    SE_FMT_RETURN(se_crt_constraint(c,p,buffer,count,34,UINT32_MAX));
#undef SE_FMT_NEXT
#undef SE_FMT_SLOT
#undef SE_FMT_APPEND
#undef SE_FMT_RETURN
}
/* Narrow release-mode strncpy_s: no padding,64-bit size_t/_TRUNCATE.
 * Overlap is undefined by the API and rejected. Ambiguous zero-count NULL
 * combinations remain unsupported; default invalid handlers stop explicitly. */
static inline int se_crt_copy_s(SeCpu *c,SeCrt *p,int complete){
    uint64_t destination=se_winarg(c,0),capacity=se_winarg(c,1),source=se_winarg(c,2),count=complete?UINT64_MAX:se_winarg(c,3);
    if(c->error)return c->error;
    if(complete&&!capacity)return c->error=SE_TARGET; /* zero-capacity strcpy_s not modeled */
    if(!count&&(!source||(!destination&&!capacity)))return c->error=SE_TARGET;
    if(!destination||!capacity||!source)return se_crt_constraint(c,p,destination,capacity,22,22);
    uint8_t *out=se_ptr(c,destination,(size_t)capacity,1);if(!out)return c->error;
    size_t used=0;uint32_t result=0;int truncate=!complete&&count==UINT64_MAX;
    for(;;){
        if(++c->steps>c->step_limit)return c->error=SE_STEPS;
        if(!truncate&&used==count){break;}
        uint64_t address=source+used;if(address<source)return c->error=SE_MEMORY;
        if(address>=destination&&address-destination<capacity)return c->error=SE_TARGET;
        unsigned byte=(unsigned)se_load(c,address,1);if(c->error)return c->error;
        if(!byte){break;}
        if(used==capacity-1){
            if(!truncate)return se_crt_constraint(c,p,destination,capacity,34,34);
            result=80;break;
        }
        ++used;
    }
    /* Preflight completed without writes; process turn keeps these validated
     * source bytes stable. No fixed scratch or host-allocation ceiling. */
    for(size_t i=0;i<used;++i)out[i]=(uint8_t)se_load(c,source+i,1);
    out[used]=0;return se_crt_return(c,result);
}
static inline int se_crt_import(SeCpu *c,SeCrt *p,unsigned service){
    uint64_t arg=se_winarg(c,0),result=0,base=p->base;
    if(c->error)return c->error;
    switch(service){
    case SE_CRT_INITTERM:case SE_CRT_INITTERM_E:
        return se_crt_init_table(c,arg,se_winarg(c,1),service==SE_CRT_INITTERM_E);
    case SE_CRT_APP:
        arg=(uint32_t)arg;
        if(arg>2)return c->error=SE_TARGET;se_store(c,base+CRT_APP,arg,4);break;
    case SE_CRT_FMODE:
        arg=(uint32_t)arg;
        if(arg!=0x4000&&arg!=0x8000&&arg!=0x10000){
            if(!p->invalid_parameter)return c->error=SE_TRAP;
            if(!p->invalid_parameter(c)||c->error)return c->error?c->error:(c->error=SE_TRAP);
            se_store(c,base+CRT_ERRNO,22,4);result=22;
        }
        else se_store(c,base+CRT_FMODE,arg,4);break;
    case SE_CRT_PCOMMODE:result=base+CRT_COMMODE;break;
    case SE_CRT_ATEXIT:{
        if(!arg)return c->error=SE_TARGET;
        pthread_mutex_lock(&se_crt_atexit_gate);
        uint64_t n=se_load(c,base+CRT_EXITS,8);
        if(!c->error&&n<CRT_EXIT_MAX){
            se_store(c,base+CRT_EXITV+n*8,arg,8);se_store(c,base+CRT_EXITS,n+1,8);
        }
        pthread_mutex_unlock(&se_crt_atexit_gate);
        if(c->error)return c->error;
        if(n>=CRT_EXIT_MAX){se_store(c,base+CRT_ERRNO,12,4);result=UINT32_MAX;break;}
        break;
    }
    case SE_CRT_ARGV:
        arg=(uint32_t)arg;
        if(arg>1)return c->error=SE_TARGET; /* wildcard expansion is not implemented */
        se_store(c,base+CRT_ARGC,arg?se_load(c,base+CRT_ARGC_INPUT,4):0,4);
        se_store(c,base+CRT_ARGV,arg?se_load(c,base+CRT_ARGV_INPUT,8):0,8);break;
    case SE_CRT_ENV:se_store(c,base+CRT_ENV,se_load(c,base+CRT_ENV_INPUT,8),8);break;
    case SE_CRT_LOCALE:
        arg=(uint32_t)arg;
        if(arg>2)return c->error=SE_TARGET;
        result=se_load(c,base+CRT_LOCALE,4);if(arg)se_store(c,base+CRT_LOCALE,arg,4);break;
    case SE_CRT_MATHERR:se_store(c,base+CRT_MATHERR,arg,8);break;
    case SE_CRT_NEW_MODE:
        arg=(uint32_t)arg;
        if(arg>1){
            if(!p->invalid_parameter)return c->error=SE_TRAP;
            if(!p->invalid_parameter(c)||c->error)return c->error?c->error:(c->error=SE_TRAP);
            se_store(c,base+CRT_ERRNO,22,4);result=UINT32_MAX;
        }else{result=se_load(c,base+CRT_NEW_MODE,4);se_store(c,base+CRT_NEW_MODE,arg,4);}
        break;
    case SE_CRT_STRNCPY_S:return se_crt_copy_s(c,p,0);
    case SE_CRT_STRCPY_S:return se_crt_copy_s(c,p,1);
    case SE_CRT_VSPRINTF_S:return se_crt_vsprintf(c,p,1);
    case SE_CRT_VSPRINTF:return se_crt_vsprintf(c,p,0);
    case SE_CRT_STRICMP:
    case SE_CRT_STRNICMP:{
        /* Default C-locale byte comparison. Other locale states/imports are
           deliberately not implemented by this startup bridge. */
        uint64_t left=arg,right=se_winarg(c,1),remaining=service==SE_CRT_STRNICMP?se_winarg(c,2):UINT64_MAX;
        if(!left||!right)return c->error=SE_TRAP; /* default invalid-parameter stop; returning handler path open */
        while(remaining){
            if(++c->steps>c->step_limit)return c->error=SE_STEPS;
            unsigned x=(unsigned)se_load(c,left,1),y=(unsigned)se_load(c,right,1);
            if(c->error)return c->error;
            if(x>='A'&&x<='Z')x+='a'-'A';if(y>='A'&&y<='Z')y+='a'-'A';
            if(x!=y||!x)return se_crt_return(c,(uint32_t)((int)x-(int)y));
            if(!--remaining)break;
            if(left==UINT64_MAX||right==UINT64_MAX)return c->error=SE_MEMORY;
            ++left;++right;
        }
        return se_crt_return(c,0);
    }
    case SE_CRT_TOLOWER:{
        /* The implemented startup state uses the CRT default C locale.
           Locale changes/_tolower_l remain separate unsupported imports. */
        int32_t ch=(int32_t)arg;
        if(ch < -1 || ch > 255)return c->error=SE_TRAP;
        result=(uint32_t)(ch>='A'&&ch<='Z'?ch+('a'-'A'):ch);break;
    }
    case SE_CRT_MEMCPY:{
        uint64_t source=se_winarg(c,1),length=se_winarg(c,2);result=arg;
        if(length>SIZE_MAX)return c->error=SE_MEMORY;
#ifdef SE64_REGION_GATES64_H
        {
            SeCrtWin64 *w = NULL;
            const uint64_t rsp = c->r[4];
            if (__builtin_expect(se_crt_fast_ready64(c, &w) && se_crt_win_covers64(w, rsp, 8u, 0) &&
                (!length || (se_crt_win_covers64(w, source, length, 0) && se_crt_win_covers64(w, arg, length, 1))), 1)) {
                if (length) {
                    if (__builtin_expect(source < arg + length && arg < source + length, 0)) return c->error = SE_TRAP;
                    memcpy((void *)(uintptr_t)arg, (const void *)(uintptr_t)source, (size_t)length);
                }
                c->r[0] = result;
                c->rip = __atomic_load_n((const uint64_t *)(uintptr_t)rsp, __ATOMIC_RELAXED);
                c->r[4] = rsp + 8u;
                return SE_OK;
            }
        }
#endif
        if(length){
            const uint8_t *in=se_ptr(c,source,(size_t)length,0);uint8_t *out=se_ptr(c,arg,(size_t)length,1);
            if(!in||!out)return c->error;
            if(source>UINT64_MAX-length||arg>UINT64_MAX-length)return c->error=SE_MEMORY;
            /* Overlap is undefined for memcpy. Stop instead of invoking C UB;
               memmove/implementation-specific overlap behavior remains open. */
            if(source<arg+length&&arg<source+length)return c->error=SE_TRAP;
            memcpy(out,in,(size_t)length);
        }
#ifdef SE64_REGION_GATES64_H
        se_crt_win_learn_one64(c, c->r[4], 8u, 0);
        if (length) { se_crt_win_learn_one64(c, source, length, 0); se_crt_win_learn_one64(c, arg, length, 1); }
#endif
        break;
    }
    case SE_CRT_MEMMOVE:{
        uint64_t source=se_winarg(c,1),length=se_winarg(c,2);result=arg;
        if(length>SIZE_MAX)return c->error=SE_MEMORY;
#ifdef SE64_REGION_GATES64_H
        {
            SeCrtWin64 *w = NULL;
            const uint64_t rsp = c->r[4];
            if (__builtin_expect(se_crt_fast_ready64(c, &w) && se_crt_win_covers64(w, rsp, 8u, 0) &&
                (!length || (se_crt_win_covers64(w, source, length, 0) && se_crt_win_covers64(w, arg, length, 1))), 1)) {
                if (length) memmove((void *)(uintptr_t)arg, (const void *)(uintptr_t)source, (size_t)length);
                c->r[0] = result;
                c->rip = __atomic_load_n((const uint64_t *)(uintptr_t)rsp, __ATOMIC_RELAXED);
                c->r[4] = rsp + 8u;
                return SE_OK;
            }
        }
#endif
        if(length){
            const uint8_t *in=se_ptr(c,source,(size_t)length,0);uint8_t *out=se_ptr(c,arg,(size_t)length,1);
            if(!in||!out)return c->error;
            memmove(out,in,(size_t)length);
        }
#ifdef SE64_REGION_GATES64_H
        se_crt_win_learn_one64(c, c->r[4], 8u, 0);
        if (length) { se_crt_win_learn_one64(c, source, length, 0); se_crt_win_learn_one64(c, arg, length, 1); }
#endif
        break;
    }
    case SE_CRT_MEMSET:{
        uint64_t length=se_winarg(c,2);result=arg;
        if(length>SIZE_MAX)return c->error=SE_MEMORY;
#ifdef SE64_REGION_GATES64_H
        {
            SeCrtWin64 *w = NULL;
            const uint64_t rsp = c->r[4];
            if (__builtin_expect(se_crt_fast_ready64(c, &w) && se_crt_win_covers64(w, rsp, 8u, 0) &&
                (!length || se_crt_win_covers64(w, arg, length, 1)), 1)) {
                if (length) memset((void *)(uintptr_t)arg, (unsigned char)se_winarg(c, 1), (size_t)length);
                c->r[0] = result;
                c->rip = __atomic_load_n((const uint64_t *)(uintptr_t)rsp, __ATOMIC_RELAXED);
                c->r[4] = rsp + 8u;
                return SE_OK;
            }
        }
#endif
        if(length){uint8_t *out=se_ptr(c,arg,(size_t)length,1);if(!out)return c->error;memset(out,(unsigned char)se_winarg(c,1),(size_t)length);}
#ifdef SE64_REGION_GATES64_H
        se_crt_win_learn_one64(c, c->r[4], 8u, 0);
        if (length) se_crt_win_learn_one64(c, arg, length, 1);
#endif
        break;
    }
    case SE_CRT_SLIST:
        if(arg&15)return c->error=SE_ALIGNMENT;
        if(!se_ptr(c,arg,16,1))return c->error;se_store(c,arg,0,8);se_store(c,arg+8,1,8);break;
    /* Private table representation: three raw 64-bit guest pointers, with a
     * bounded 32-entry allocation from our startup pool. Not UCRT private
     * pointer encoding or a general-purpose allocator. Execution is separate. */
    case SE_CRT_ONEXIT_INIT:
        if(!arg){result=UINT32_MAX;break;}
        if(arg&7)return c->error=SE_ALIGNMENT;
        if(!se_ptr(c,arg,24,1))return c->error;
        if(se_load(c,arg,8)==se_load(c,arg+16,8))
            for(unsigned i=0;i<24;i+=8)se_store(c,arg+i,0,8);
        break;
    case SE_CRT_ONEXIT_REGISTER:{
        if(!arg){result=UINT32_MAX;break;}
        if(arg&7)return c->error=SE_ALIGNMENT;
        if(!se_ptr(c,arg,24,1))return c->error;
        uint64_t first=se_load(c,arg,8),last=se_load(c,arg+8,8),end=se_load(c,arg+16,8);
        if(!first&&!last&&!end){
            uint64_t cursor=(p->cursor+7)&~UINT64_C(7);
            if(cursor>p->size||256>p->size-cursor){result=UINT32_MAX;break;}
            p->cursor=cursor;first=last=se_crt_alloc(c,p,256);end=first+256;
            se_store(c,arg,first,8);se_store(c,arg+16,end,8);
        }
        if(first<p->base+CRT_POOL||end<first||end>p->base+p->size||
           last<first||last>end||((first|last|end)&7))return c->error=SE_TARGET;
        if(last==end){result=UINT32_MAX;break;}
        se_store(c,last,se_winarg(c,1),8);se_store(c,arg+8,last+8,8);break;
    }
    default:return c->error=SE_TARGET;
    }
    if(c->error)return c->error;return se_crt_return(c,result);
}
#endif
