#include <stdlib.h>
#include <stdio.h>
#include "../base/ztalib.h"
#include "../base/config.h"
#include "../apps/gdi/gdi.h"
#include "../hal/hal.h"
#include "../base/net.h"

extern "C"
{
extern int main(void);
extern void irqCallback(void);
}

// __dso_handle is function pointer to do any cleanup of global object when 
// program exit.
// But this is a baremetal embedded system so we never have a program exit
// except when doing a reboot
// Set __dso_handle to zero

void *__dso_handle=0;

extern void ztachip_demo(void);
extern int chat();

int main() {
   if(HalInit()!=ZtaStatusOk)
      return 1;
   GdiInit();
   NetInit(0x0a0a0a63); // My local IP=10.10.10.99

#ifdef ZTACHIP_LLM_TEST
   // This standalone chat loop bypasses HalVideoInit. Allow model errors
   // to reach the display without requiring a camera.
   if(HalHas(HAL_DISPLAY)) DisplayInit(DISPLAY_WIDTH,DISPLAY_HEIGHT);
   for(;;) {
      chat();
   }
#endif

   // Run various vision tests
   //   - object detection
   //   - image classfication
   //   - optical flow
   //   - Harris-Corner point-of-interests
   //   - Edge detection
   if(HalVideoInit(NULL)!=ZtaStatusOk)
      return 1;
   for(;;) {
      ztachip_demo();
   }
   return 0;
}

void irqCallback() {
}
