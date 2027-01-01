#include <stdlib.h>
#include <string.h>
#include <vector>
#include "../../src/soc.h"
#include "../../base/zta.h"
#include "../../base/util.h"
#include "../../base/tensor.h"
#include "gdi.h"

static TENSOR GdiFontTensor;
uint8_t *GdiFont=0;

// Initialize GDI library. This library implements various drawing
// functions

bool GdiInit() {
   if(!HalHas(HAL_DISPLAY))
      return false;
   if(GdiFontTensor.CreateWithBitmap("alphabet2.bmp",TensorFormatInterleaved)!=ZtaStatusOk)
      return false;
   GdiFont=(uint8_t *)GdiFontTensor.GetBuf();
   return true;
}

#ifdef ZTA_FPGA
#include "../color/kernels/color.h"
#include "../../base/ztalib.h"

// GdiDrawText already clipped the string to the remaining row.
// Just submit glyph addresses. MCORE moves the pixels and GDI waits
// for this line before the display owner can present the back canvas.
void GdiTextStrip(const char *str,int len,uint8_t *dst,int queue) {
   static_assert(ALPHABET_DIM==16,"strip kernel expects 16x16 tiles");
   unsigned int tiles[WEBCAM_WIDTH/ALPHABET_DIM];
   for(int i=0;i<len;i++) tiles[i]=(uintptr_t)GdiGlyph((unsigned char)str[i]);
   kernel_rgb16_strip(ztaGetNextJobId(queue),tiles,len,16*ALPHABET_DIM*3,
                      (uintptr_t)dst,WEBCAM_WIDTH*3);
   while(!ztaIsJobQueueDone(queue)) {}
}
#endif
