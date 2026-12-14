//----------------------------------------------------------------------------
// Copyright [2014] [Ztachip Technologies Inc]
//
// Author: Vuong Nguyen
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except IN compliance with the License.
// You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to IN writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//------------------------------------------------------------------------------

/**
 * @file test_cnn.cpp
 * @brief Compare the eight accelerator entry points with their CPU references.
 *
 * Call test_cnn() after ztaInit() with queue 0 idle. Link the original NN
 * layers and kernels plus apps/nn/reference/nn_ref.c. No model file is read
 * by these tests. The reference alone can also be built on the PC.
 *
 * The operator numbers below are zero-based indices from the supplied
 * mobilenet_v2_1_0_224_quant.tflite and detect.tflite graphs. Quantization
 * parameters are the values at the input to Prepare(). The input ranges
 * were measured with classifier_input.bmp and ssd_input.bmp. Some cases
 * use smaller tensors to keep the scalar run short on RISC-V.
 *
 * Every case calls the production layer's Prepare() where applicable.
 * This creates the same packed weights, bias words, shifts, scheduling
 * parameters and piecewise-linear SPU tables used by Evaluate(). Each
 * kernel pair shares those inputs and writes to separate output buffers.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include "soc.h"
#include "../apps/nn/nn_conv2d.h"
#include "../apps/nn/nn_add.h"
#include "../apps/nn/nn_concat.h"
#include "../apps/nn/nn_poolavg.h"
#include "../apps/nn/nn_logistic.h"
#include "../apps/nn/kernels/nn.h"
#include "../apps/nn/kernels/conv.h"
#include "../apps/nn/kernels/fcn.h"
// objdet.h shares the include guard of fcn.h. Read both original APIs.
#undef _APPS_NN_KERNELS_FCN_H_
#include "../apps/nn/kernels/objdet.h"
#include "../apps/nn/reference/nn_ref.h"

namespace {

// Unsigned arithmetic gives the same sequence on both architectures.
// Each test uses a local seed so it can be repeated in isolation.
struct Random {
   uint32_t state;

   int range(int lo,int hi) {
      state^=state<<13;
      state^=state>>17;
      state^=state<<5;
      return lo+(int)(state%(uint32_t)(hi-lo+1));
   }

   void fill(uint8_t *p,int count,int lo,int hi) {
      for(int i=0;i < count;i++)
         p[i]=(uint8_t)range(lo,hi);
   }
};

// NeuralNet owns its shared allocations and frees them at test exit.
// Leave one extra vector for rounded reads in the final transfer.
static uint8_t *buffer(NeuralNet &nn,int size) {
   return (uint8_t *)ZTA_SHARED_MEM_VIRTUAL(nn.BufferAllocate((size_t)size+VECTOR_WIDTH));
}

static unsigned int addr(const void *p) {
   return (unsigned int)(uintptr_t)p;
}

static void prepare(NeuralNetLayer &layer) {
   if(layer.Prepare()!=ZtaStatusOk) {
      printf("CNN layer %d failed to prepare\r\n",layer.m_def.index);
      exit(EXIT_FAILURE);
   }
}

static unsigned int begin_job() {
   FLUSH_DATA_CACHE();
   return ztaGetNextJobId(0);
}

static void end_job() {
   while(!ztaIsJobQueueDone(0)) {}
   FLUSH_DATA_CACHE();
}

// Different initial bytes also expose an unwritten output. Report the
// first mismatch and stop while both tensors are still available to debug.
struct Result {
   uint8_t *ref;
   uint8_t *actual;
   int size;

   Result(NeuralNet &nn,int count) : ref(0),actual(0),size(count) {
      if(count) {
         ref=buffer(nn,count);
         actual=buffer(nn,count);
         memset(ref,0xa5,count);
         memset(actual,0x5a,count);
      }
   }

   void check(const char *name,const char *output="output") const {
      for(int i=0;i < size;i++) {
         if(ref[i]!=actual[i]) {
            printf("CNN %s %s[%d] expected %d got %d\r\n",name,output,i,ref[i],actual[i]);
            exit(EXIT_FAILURE);
         }
      }
   }
};

// The graph uses one Conv2D layer class to prepare regular, depthwise and
// fully connected weights. Enter the raw filter in TFLite order. Prepare()
// then chooses GenFcWeight for a 1x1 input or GenConvolutionWeight otherwise.
struct ConvCase {
   const char *name;
   int index,dim,inChannels,outChannels,kernel,stride,pad;
   bool depthwise;
   int format;
   int inputOffset,weightOffset,outputOffset,multiplier,shift,actMin,actMax;
   int inputMin,inputMax,weightMin,weightMax,biasMin,biasMax;
};

static void run_conv(const ConvCase &c) {
   NeuralNet nn;
   Random random={0x5a17c001u+(uint32_t)c.index};
   const int side=(c.dim+c.stride-1)/c.stride; // SAME padding
   const int inSize=c.dim*c.dim*c.inChannels;
   const int outSize=side*side*c.outChannels;
   std::vector<int> inShape={1,c.dim,c.dim,c.inChannels};
   std::vector<int> outShape={1,side,side,c.outChannels};
   std::vector<int> filterShape={c.depthwise ? 1 : c.outChannels,c.kernel,c.kernel,c.inChannels};
   std::vector<uint8_t> weights(TENSOR::GetTensorSize(filterShape));
   std::vector<int32_t> bias(c.outChannels);
   uint8_t *input=buffer(nn,inSize);
   random.fill(input,inSize,c.inputMin,c.inputMax);
   random.fill(weights.data(),(int)weights.size(),c.weightMin,c.weightMax);
   for(int i=0;i < c.outChannels;i++)
      bias[i]=random.range(c.biasMin,c.biasMax);

   NeuralNetOperatorDef def={};
   def.op=c.depthwise ? NeuralNetOperatorConvDepthWise : NeuralNetOperatorConv2D;
   def.index=c.index;
   def.input_shape.push_back(&inShape);
   def.output_shape.push_back(&outShape);
   auto &op=def.u.conv;
   op.filter_shape=&filterShape;
   op.filter=weights.data();
   op.bias=(uint8_t *)bias.data();
   op.pad_w=op.pad_h=c.pad;
   op.stride_w=op.stride_h=c.stride;
   op.dilation_w_factor=op.dilation_h_factor=1;
   op.input_offset=c.inputOffset;
   op.weights_offset=c.weightOffset;
   op.output_offset=c.outputOffset;
   op.output_multiplier=c.multiplier;
   op.output_shift=c.shift;
   op.output_activation_min=c.actMin;
   op.output_activation_max=c.actMax;

   NeuralNetLayerConv2D layer(&nn,&def,c.depthwise ? ConvolutionTypeDepthWise : ConvolutionType2D);
   prepare(layer);
   // Prepare() updates the layer's copy of the definition.
   int scale=layer.m_def.u.conv.output_scale;
   unsigned int filter=addr(layer.m_shmFilter),spu=addr(layer.m_shmSpu);
   unsigned int hi=addr(layer.m_shmBiasHi),lo=addr(layer.m_shmBiasLo);
   Result flat(nn,c.format==kTensorFormatInterleaved ? 0 : outSize);
   Result interleaved(nn,c.format==kTensorFormatFlat ? 0 : outSize);

   if(c.dim==1) {
      const auto &fc=layer.m_strategy.fcn;
      auto run=[&](decltype(&kernel_innerProduct_exe) fn,unsigned int job,uint8_t *dst) {
         fn(job,filter,hi,lo,addr(input),addr(dst),c.outChannels,c.inChannels,
            fc.coef_dim[0],fc.coef_dim[1],spu,scale,fc.npcore,fc.nthread);
      };
      run(kernel_ref_innerProduct_exe,0,flat.ref);
      run(kernel_innerProduct_exe,begin_job(),flat.actual);
   } else {
      const auto &conv=layer.m_strategy.conv;
      int inFmt=c.depthwise ? kTensorFormatInterleaved : kTensorFormatFlat;
      auto run=[&](decltype(&kernel_convolution_exe) fn,unsigned int job,uint8_t *dst,uint8_t *dstI) {
         fn(job,filter,hi,lo,addr(input),addr(dst),addr(dstI),c.kernel,c.outChannels,
            side,c.inChannels,c.dim+2*c.pad,c.inputOffset,scale,spu,1,c.stride,c.pad,
            conv.dx,conv.dycnt,conv.groupsz,inFmt,c.format);
      };
      if(c.depthwise) {
         run(kernel_ref_convolution_depthwise_exe,0,flat.ref,0);
         run(kernel_convolution_depthwise_exe,begin_job(),flat.actual,0);
      } else {
         run(kernel_ref_convolution_exe,0,flat.ref,interleaved.ref);
         run(kernel_convolution_exe,begin_job(),flat.actual,interleaved.actual);
      }
   }
   end_job();
   flat.check(c.name,"flat");
   interleaved.check(c.name,"interleaved");
}

// Each row specifies geometry, quantization, then the random input,
// weight and bias intervals. Weight intervals surround the measured
// zero points. Keeping them narrow avoids saturating entire feature maps.
static void test_convolution() {
   // MobileNet 0. Stride 2 with an implicit right/bottom padding byte.
   run_conv({"MobileNet 0 conv3x3",0,32,3,32,3,2,0,false,kTensorFormatInterleaved,
             -128,-122,0,1550200454,-6,0,255, 0,255,86,158,-26393,17557});
   // SSD 30. Explicit padding and a nonzero activation floor.
   run_conv({"SSD 30 conv3x3",30,5,96,192,3,2,1,false,kTensorFormatFlat,
             -112,-92,104,1512856413,-8,104,175, 112,147,75,109,-4255,15766});
   // SSD 22 fans out to consumers of both channel layouts.
   run_conv({"SSD 22 conv1x1",22,19,64,64,1,1,0,false,kTensorFormatFlatAndInterleaved,
             0,-139,0,1620476995,-7,0,255, 0,64,123,155,-15000,24000});
   // SSD 37. The last group has only one active output lane.
   run_conv({"SSD 37 conv1x1",37,5,64,273,1,1,0,false,kTensorFormatInterleaved,
             0,-101,230,1319056206,-9,0,255, 0,55,73,129,-82206,-32261});
}

static void test_depthwise() {
   // SSD 13 and 23. Interleaved inputs, one 3x3 filter per channel.
   run_conv({"SSD 13 depthwise",13,19,384,384,3,1,1,true,kTensorFormatFlat,
             0,-120,0,1784890866,-5,0,255, 0,85,82,158,-3021,4688});
   run_conv({"SSD 23 depthwise",23,19,384,384,3,2,1,true,kTensorFormatFlat,
             0,-120,0,1628807156,-5,0,255, 0,55,81,159,-2482,3672});
}

static void test_inner_product() {
   // MobileNet 63. Keep the full classifier shape to exercise both the
   // input chunk transpose and the padded tail following output 1000.
   run_conv({"MobileNet 63 innerProduct",63,1,1280,1001,1,1,0,false,kTensorFormatFlat,
             0,-113,58,1769517341,-11,0,255, 0,40,70,156,-21369,31021});
}

static void test_add() {
   // MobileNet 53. These are the two Q31 input multipliers and the
   // output multiplier from tf.cpp before Prepare() adjusts the shifts.
   NeuralNet nn;
   NeuralNetOperatorDef def={};
   def.op=NeuralNetOperatorAdd;
   def.index=53;
   auto &a=def.u.add;
   a.size=7*7*160;
   a.input_shift=20;
   a.input[0].offset=-129;
   a.input[0].multiplier=1629649814;
   a.input[0].shift=-1;
   a.input[1].offset=-132;
   a.input[1].multiplier=1073741824;
   a.input[1].shift=0;
   a.output.offset=134;
   a.output.multiplier=1886271458;
   a.output.shift=-19;
   a.activation_min=0;
   a.activation_max=255;
   NeuralNetLayerAdd layer(&nn,&def);
   prepare(layer);
   Random random={0x152ba901u};
   uint8_t *x=buffer(nn,a.size),*y=buffer(nn,a.size);
   random.fill(x,a.size,27,230);
   random.fill(y,a.size,33,248);
   Result out(nn,a.size);
   kernel_ref_add_exe(0,a.size,addr(x),addr(y),addr(out.ref),addr(layer.m_shmSpu));
   kernel_add_exe(begin_job(),a.size,addr(x),addr(y),addr(out.actual),addr(layer.m_shmSpu));
   end_job();
   out.check("MobileNet 53 add");
}

static void test_pooling() {
   // MobileNet 62. Pool one 7x7 plane per channel. Most post-ReLU
   // samples are zero. Include a completely dark and a saturated plane.
   NeuralNet nn;
   const int dim=7,channels=1280,area=dim*dim;
   NeuralNetOperatorDef def={};
   def.op=NeuralNetOperatorAvgPool2D;
   def.index=62;
   auto &pool=def.u.pool_avg;
   pool.filter_w=pool.filter_h=dim;
   pool.stride_w=pool.stride_h=1;
   pool.activation_min=0;
   pool.activation_max=255;
   NeuralNetLayerPoolAvg layer(&nn,&def);
   prepare(layer);
   Random random={0x10a5c037u};
   uint8_t *input=buffer(nn,channels*area);
   for(int i=0;i < channels*area;i++)
      input[i]=(uint8_t)(random.range(0,5)==0 ? random.range(0,255) : 0);
   memset(input,0,area);
   memset(input+area,255,area);
   Result out(nn,channels);
   auto run=[&](decltype(&kernel_Pooling_exe) fn,unsigned int job,uint8_t *dst) {
      fn(job,addr(input),addr(dst),dim,1,channels,1,channels,dim,
         addr(layer.m_shmSpu),layer.m_outputShift);
   };
   run(kernel_ref_Pooling_exe,0,out.ref);
   run(kernel_Pooling_exe,begin_job(),out.actual);
   end_job();
   out.check("MobileNet 62 average pool");
}

// SSD 57 and 61 concatenate six prediction maps along the box axis.
// Each map uses a different quantizer. axis 1 has a single outer slice,
// so Evaluate() submits one segment per map in prediction order.
static void test_concatenate(bool classes) {
   struct Map {
      int boxes;
      float scale;
      int zero,lo,hi;
   };
   static const Map boxMaps[]={
      {1083,0.0790278763f,191,46,234}, {600,0.0314568244f,138,33,255},
      {150,0.0292821601f,126,19,255},  {54,0.0274314154f,126,27,239},
      {24,0.0206555668f,138,30,254},   {6,0.0200520344f,152,20,255}
   };
   static const Map classMaps[]={
      {1083,0.0482364707f,230,45,208}, {600,0.0412183963f,216,29,235},
      {150,0.0362418294f,213,23,238},  {54,0.0356398411f,215,21,243},
      {24,0.0272089876f,226,21,255},   {6,0.0277296901f,214,29,231}
   };
   const int count=6,features=classes ? 91 : 4;
   const Map *maps=classes ? classMaps : boxMaps;
   NeuralNet nn;
   NeuralNetOperatorDef def={};
   def.op=NeuralNetOperatorConcatenation;
   def.index=classes ? 61 : 57;
   auto &cat=def.u.concat;
   cat.axis=1;
   cat.num_input=count;
   cat.output.scale=classes ? 0.049736768f : 0.0790278763f;
   cat.output.zero_point=classes ? 223 : 191;
   std::vector<int> shapes[count],outputShape={1,1917,features};
   if(!classes)
      outputShape={1,1917,1,features};
   def.output_shape.push_back(&outputShape);
   for(int i=0;i < count;i++) {
      shapes[i]=outputShape;
      shapes[i][1]=maps[i].boxes;
      def.input_shape.push_back(&shapes[i]);
      cat.input[i].scale=maps[i].scale;
      cat.input[i].zero_point=maps[i].zero;
   }
   NeuralNetLayerConcat layer(&nn,&def);
   prepare(layer);
   Random random={0x35be0700u+(uint32_t)def.index};
   Result out(nn,1917*features);
   unsigned int src[count],spu[count],ref[count],dst[count];
   int sizes[count],offset=0;
   for(int i=0;i < count;i++) {
      sizes[i]=(int)layer.m_copySize[i];
      uint8_t *input=buffer(nn,sizes[i]);
      random.fill(input,sizes[i],maps[i].lo,maps[i].hi);
      src[i]=addr(input);
      spu[i]=addr(layer.m_shmSpu[i]);
      ref[i]=addr(out.ref+offset);
      dst[i]=addr(out.actual+offset);
      offset+=sizes[i];
   }
   kernel_ref_concatenate_exe(0,count,src,sizes,spu,ref);
   kernel_concatenate_exe(begin_job(),count,src,sizes,spu,dst);
   end_job();
   out.check(classes ? "SSD 61 concatenate classes" : "SSD 57 concatenate boxes");
}

static void test_logistic() {
   // SSD 62. Quantized class logits span 43..243 on the sample image.
   // Include the zero point and the two ends of the observed range.
   NeuralNet nn;
   NeuralNetOperatorDef def={};
   def.op=NeuralNetOperatorLogistic;
   def.index=62;
   def.u.logistic.input.scale=0.049736768f;
   def.u.logistic.input.zero_point=223;
   def.u.logistic.output.scale=1.0f/256;
   def.u.logistic.output.zero_point=0;
   NeuralNetLayerLogistic layer(&nn,&def);
   prepare(layer);
   Random random={0x07bb30d5u};
   const int count=1917*91;
   uint8_t *input=buffer(nn,count);
   random.fill(input,count,43,243);
   input[0]=43;
   input[1]=223;
   input[count-1]=243;
   Result out(nn,count);
   kernel_ref_logistic_exe(0,count,addr(input),addr(out.ref),addr(layer.m_shmSpu));
   kernel_logistic_exe(begin_job(),count,addr(input),addr(out.actual),addr(layer.m_shmSpu));
   end_job();
   out.check("SSD 62 logistic");
}

static void test_objdet() {
   // SSD 63 scans quantized class bytes directly, before host-side
   // box decoding. Use mostly low scores with one random peak per box.
   NeuralNet nn;
   const int boxes=1917,classes=91;
   Random random={0xb19f6113u};
   uint8_t *input=buffer(nn,boxes*classes);
   random.fill(input,boxes*classes,0,3);
   for(int i=0;i < boxes;i++)
      input[i*classes+random.range(0,classes-1)]=(uint8_t)random.range(4,187);
   // Exercise class zero, a tie spanning two class batches and the last
   // class in the last partial box batch. Ties retain the lowest index.
   memset(input,0,2*classes);
   input[classes+CLASS_PER_THREAD-1]=input[classes+CLASS_PER_THREAD]=187;
   memset(input+(boxes-1)*classes,0,classes);
   input[boxes*classes-1]=187;
   Result score(nn,boxes),index(nn,boxes);
   kernel_ref_objdet_exe(0,addr(input),addr(score.ref),addr(index.ref),boxes,classes);
   kernel_objdet_exe(begin_job(),addr(input),addr(score.actual),addr(index.actual),boxes,classes);
   end_job();
   score.check("SSD 63 objdet","score");
   index.check("SSD 63 objdet","class");
}

} // namespace

// Run independently of the full-model tests in test.cpp.
void test_cnn() {
   test_convolution();
   test_depthwise();
   test_inner_product();
   test_add();
   test_pooling();
   test_concatenate(false);
   test_concatenate(true);
   test_logistic();
   test_objdet();
   printf("CNN kernel tests passed\r\n");
}
