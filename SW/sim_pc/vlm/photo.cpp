// BMP input for the VLM console. Image conversion belongs to the application.
// The shared vision encoder consumes a ready-to-use tensor on both platforms.
#include "photo.h"
#include "base/tensor.h"
#include <algorithm>
#include <fstream>
#include <stdint.h>

// Decode photo.bmp directly into the encoder's planar INT8 RGB tensor.
// Match the (64,-16,512,512) crop used by vision_ai.cpp. Each 640-pixel
// BGR row occupies 1920 bytes, already aligned to the BMP row boundary.
bool ReadImage(const char *fileName,TENSOR& image) {
   constexpr int width=640, height=480;
   static_assert(height<=VLM_IMAGE_SIZE && VLM_IMAGE_SIZE<=width,
                 "This crop pads vertically and trims horizontally");
   constexpr int left=(width-VLM_IMAGE_SIZE)/2;
   constexpr int top=(VLM_IMAGE_SIZE-height)/2;
   constexpr int plane=VLM_IMAGE_SIZE*VLM_IMAGE_SIZE;
   // The caller allocates and verifies this tensor before the first command.
   // Reject incompatible storage before writing any pixels.
   if(!image.GetBuf() || image.GetBufLen()!=3*plane ||
      image.GetDataType()!=TensorDataTypeInt8 || image.GetFormat()!=TensorFormatSplit ||
      image.GetObjType()!=TensorObjTypeRGB)
      return false;

   std::ifstream file(fileName,std::ios::binary);
   uint8_t header[54];
   if(!file.read(reinterpret_cast<char *>(header),sizeof(header)))
      return false;

   // The BMP header contains unaligned little-endian fields. Require a
   // BITMAPINFOHEADER or larger, one plane, 24 bits and no compression.
   auto u32=[&](int i) {
      return uint32_t(header[i]) | (uint32_t(header[i+1])<<8) |
             (uint32_t(header[i+2])<<16) | (uint32_t(header[i+3])<<24);
   };
   const uint32_t offset=u32(10);
   const bool bottomUp=u32(22)==height;
   if(header[0]!='B' || header[1]!='M' || u32(14)<40 || offset<54 ||
      u32(14)>offset-14 || u32(18)!=width || (!bottomUp && u32(22)!=uint32_t(-height)) ||
      u32(26)!=(24u<<16 | 1u) || u32(30)!=0)
      return false;

   // Fill the 16 rows above and below the image with black. Like
   // SpuInt8Callback, subtract 128 and clamp the minimum value to -127.
   int8_t *dst=static_cast<int8_t *>(image.GetBuf());
   for(int c=0;c<3;c++) {
      int8_t *channel=dst+c*plane;
      std::fill_n(channel,top*VLM_IMAGE_SIZE,int8_t(-127));
      std::fill(channel+(top+height)*VLM_IMAGE_SIZE,channel+plane,int8_t(-127));
   }
   file.seekg(offset);
   uint8_t row[3*width];
   for(int i=0;i<height;i++) {
      if(!file.read(reinterpret_cast<char *>(row),sizeof(row)))
         return false;
      int y=top+(bottomUp ? height-1-i : i);
      for(int c=0;c<3;c++) {
         int8_t *out=dst+c*plane+y*VLM_IMAGE_SIZE;
         for(int x=0;x<VLM_IMAGE_SIZE;x++) {
            int pixel=row[3*(left+x)+(2-c)];
            out[x]=int8_t(std::max(-127,pixel-128));
         }
      }
   }
   return true;
}
