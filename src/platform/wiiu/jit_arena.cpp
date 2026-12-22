// SPDX-License-Identifier: GPL-2.0-only
#include "core/integration/jit_arena.h"
#include "core/integration/cpu_cost.h"
#include <coreinit/codegen.h>
#include <coreinit/cache.h>
#include <coreinit/core.h>
#include <coreinit/thread.h>
#include <coreinit/exception.h>
#include <coreinit/context.h>
#include <cstdlib>
#include <cstring>
#include <cstdint>

namespace {
void *arena=nullptr,*backup=nullptr;
uint32_t length=0;
bool writable=false,published=false;
void barrier() {
#ifdef __powerpc__
    asm volatile("sync; isync" ::: "memory");
#endif
}
}
extern "C" void *mgx_jit_arena_open(size_t bytes,unsigned *core) {
    if(arena || !core || !bytes || bytes>16*1024*1024)return nullptr;
    const auto allowed=OSGetCodegenCore();
    *core=allowed;
    if(allowed!=OSGetCoreId())return nullptr;
    void *base=nullptr;uint32_t capacity=0;
    OSGetCodegenVirtAddrRange(&base,&capacity);
    const size_t aligned=(bytes+31)&~size_t(31);
    if(!base || aligned>capacity || (reinterpret_cast<uintptr_t>(base)&31))return nullptr;
    backup=std::malloc(aligned);
    if(!backup)return nullptr;
    std::memcpy(backup,base,aligned);
    if(!OSSwitchSecCodeGenMode(CODEGEN_RW_)) {
        std::free(backup);backup=nullptr;return nullptr;
    }
    arena=base;length=aligned;writable=true;published=false;
    return arena;
}
extern "C" int mgx_jit_arena_publish() {
    if(!arena || !writable || published)return 0;
    DCStoreRange(arena,length);
    if(!OSSwitchSecCodeGenMode(CODEGEN_R_X))return 0;
    writable=false;
    ICInvalidateRange(arena,length);barrier();published=true;
    return 1;
}
extern "C" int mgx_jit_arena_write(size_t offset,const void *source,size_t bytes) {
    if(!arena || !published || writable || !source || !bytes || (offset&31) || (bytes&31) ||
       offset>length || bytes>length-offset || OSGetCoreId()!=OSGetCodegenCore())return 0;
    { MGX_COST_SCOPE(MGX_COST_RW);if(!OSSwitchSecCodeGenMode(CODEGEN_RW_))return 0; }
    writable=true;published=false;
    auto *destination=static_cast<unsigned char *>(arena)+offset;
    { MGX_COST_SCOPE(MGX_COST_COPY_DC);std::memcpy(destination,source,bytes);DCStoreRange(destination,bytes); }
    { MGX_COST_SCOPE(MGX_COST_RX);if(!OSSwitchSecCodeGenMode(CODEGEN_R_X))return 0; }
    writable=false;{ MGX_COST_SCOPE(MGX_COST_IC);ICInvalidateRange(destination,bytes);barrier(); }published=true;
    return 1;
}
extern "C" void mgx_jit_arena_exec_sync(size_t offset,size_t bytes) {
    if(!arena || !bytes || offset>=length)return;
    if(bytes>length-offset)bytes=length-offset;
    ICInvalidateRange(static_cast<unsigned char *>(arena)+offset,bytes);barrier();
}
extern "C" int mgx_jit_arena_close() {
    if(!arena)return 1;
    published=false;
    if(!writable && !OSSwitchSecCodeGenMode(CODEGEN_RW_))return 0;
    writable=true;
    std::memcpy(arena,backup,length);DCStoreRange(arena,length);
    if(!OSSwitchSecCodeGenMode(CODEGEN_R_X))return 0;
    ICInvalidateRange(arena,length);barrier();
    std::free(backup);backup=nullptr;arena=nullptr;length=0;writable=false;
    return 1;
}

namespace {
OSThread xthread __attribute__((aligned(8)));
unsigned char xstack[16*1024] __attribute__((aligned(16)));
volatile uint32_t xresult;
void xcore_fault_exit() {xresult=2;OSExitThread(0);}
BOOL xcore_handler(OSContext *context) {
    context->srr0=static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&xcore_fault_exit));
    return TRUE;
}
int xcore_entry(int,const char **) {
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_THREAD,OS_EXCEPTION_TYPE_ISI,xcore_handler);
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_THREAD,OS_EXCEPTION_TYPE_DSI,xcore_handler);
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_THREAD,OS_EXCEPTION_TYPE_PROGRAM,xcore_handler);
    auto fn=reinterpret_cast<uint32_t(*)()>(arena);
    const uint32_t v=fn();
    xresult=v==0x4D475832u?1u:3u;
    return 0;
}
}
extern "C" int mgx_jit_arena_xcore_probe(unsigned core) {
    if(!arena || !published || core>2)return 0;
    alignas(32) static const uint32_t stub[8]={0x3C604D47u,0x60635832u,0x4E800020u, /* lis r3; ori r3; blr */
        0x60000000u,0x60000000u,0x60000000u,0x60000000u,0x60000000u};
    if(!mgx_jit_arena_write(0,stub,sizeof(stub)))return 0;
    xresult=0;
    OSThread *self=OSGetCurrentThread();
    if(!OSCreateThread(&xthread,xcore_entry,0,nullptr,xstack+sizeof(xstack),sizeof(xstack),
                       OSGetThreadPriority(self),static_cast<OSThreadAttributes>(1u<<core)))return 0;
    OSResumeThread(&xthread);
    int code=0;OSJoinThread(&xthread,&code);
    return xresult==1;
}
