#include "common.h"

/* Uncomment these macros to enable corresponding functionality. */
#define HAS_ASYE
#define HAS_PTE

void init_mm(void);
void init_ramdisk(void);
void init_device(void);
void init_irq(void);
void init_fs(void);
void load_prog(const char *filename);

#define DEFAULT_APP "/bin/pal"
#define HELLO_APP "/bin/hello"

int main() {
  #ifdef HAS_PTE
    init_mm();
  #endif
  
    Log("'Hello World!' from Nanos-lite");
    Log("Build time: %s, %s", __TIME__, __DATE__);
  
    init_ramdisk();
    init_device();
  
  #ifdef HAS_ASYE
    Log("Initializing interrupt/exception handler...");
    init_irq();
  #endif
  
    init_fs();
  
    Log("loading PAL...");
    load_prog(DEFAULT_APP);
  
    Log("loading HELLO...");
    load_prog(HELLO_APP);

    Log("loading Videotest...");
    load_prog("/bin/videotest");
  
    Log("all processes loaded");
  
    // 第一次进入调度
    _trap();
  
    panic("Should not reach here");
  }