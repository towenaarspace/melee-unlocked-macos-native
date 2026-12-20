// arm64 layout probe: owned window at 1<<40, code execution, MEM1 low bits. See M2-arm64-probe.md.
// Build: clang++ -arch arm64 -fobjc-arc -w port/mac/arm64_layout_probe.mm -framework AppKit -framework OpenGL -o /tmp/probe
// SPDX-License-Identifier: GPL-2.0-or-later
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>
#import <AppKit/AppKit.h>
#include <OpenGL/gl3.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
static const uintptr_t HI=1ull<<40, lo=HI|0x7f000000ul, hi=HI|0x84000000ul;
static void* reservation=MAP_FAILED;
__attribute__((constructor(101))) static void early(){
  mach_vm_address_t a=lo; if(mach_vm_allocate(mach_task_self(),&a,hi-lo,VM_FLAGS_FIXED)==KERN_SUCCESS){ mprotect((void*)lo,hi-lo,PROT_NONE); reservation=(void*)lo; }
}
int main(){
  setvbuf(stdout,0,_IONBF,0);
  printf("page=%ld reserve=%s (%p)\n",sysconf(_SC_PAGESIZE),reservation==(void*)lo?"OK":"MISS",reservation);
  if(reservation!=(void*)lo) return 2;
  [NSApplication sharedApplication];
  NSOpenGLPixelFormatAttribute a[]={NSOpenGLPFAOpenGLProfile,NSOpenGLProfileVersion4_1Core,0};
  NSOpenGLPixelFormat* pf=[[NSOpenGLPixelFormat alloc] initWithAttributes:a];
  NSOpenGLContext* ctx=[[NSOpenGLContext alloc] initWithFormat:pf shareContext:nil]; [ctx makeCurrentContext];
  printf("gl=%s\n",(const char*)glGetString(GL_VERSION));
  // Map the image's first page inside the owned reservation, write code, flip to R-X, run it.
  uintptr_t img=HI|0x82800000ul;
  void* p=mmap((void*)img,16384,PROT_READ|PROT_WRITE,MAP_FIXED|MAP_PRIVATE|MAP_ANON,-1,0);
  if(p!=(void*)img){printf("fixed map in reservation failed errno=%d\n",errno);return 3;}
  uint32_t code[]={0x52800540 /*mov w0,#42*/,0xd65f03c0 /*ret*/};
  memcpy(p,code,sizeof code);
  if(mprotect(p,16384,PROT_READ|PROT_EXEC)){printf("mprotect RX errno=%d %s\n",errno,strerror(errno));return 4;}
  sys_icache_invalidate(p,sizeof code);
  int r=((int(*)(void))p)();
  printf("exec ret=%d\n",r);
  // MEM1 at its console low bits, then the low 32 bits check
  void* m1=mmap((void*)(HI|0x80000000ul),0x01800000,PROT_READ|PROT_WRITE,MAP_FIXED|MAP_PRIVATE|MAP_ANON,-1,0);
  printf("mem1=%p low32=0x%08x\n",m1,(unsigned)(uintptr_t)m1);
  return r==42?0:5;
}
