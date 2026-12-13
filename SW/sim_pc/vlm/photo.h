#ifndef ZTACHIP_SIM_PC_VLM_PHOTO_H
#define ZTACHIP_SIM_PC_VLM_PHOTO_H

class TENSOR;

// The example uses the full 32 x 32 patch grid of the vision checkpoint.
constexpr int VLM_IMAGE_SIZE=512;

// Read a 640 x 480 uncompressed 24-bit BMP into the caller's preallocated
// [3,512,512] signed RGB planes. On failure the input may be partially
// written. Run the encoder only after a successful read.
bool ReadImage(const char *fileName,TENSOR& image);

#endif
