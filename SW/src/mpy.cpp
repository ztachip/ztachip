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

// This file implements the API between micropython and ztachip

#include <stdlib.h>
#include <vector>
#include "../base/ztalib.h"
#include "soc.h"
#include "../base/zta.h"
#include "../base/util.h"
#include "../base/net.h"
#include "../apps/color/color.h"
#include "../apps/color/kernels/color.h"
#include "../apps/of/of.h"
#include "../apps/of/kernels/of.h"
#include "../apps/canny/canny.h"
#include "../apps/canny/kernels/canny.h"
#include "../apps/harris/harris.h"
#include "../apps/harris/kernels/harris.h"
#include "../apps/resize/resize.h"
#include "../apps/resize/kernels/resize.h"
#include "../apps/gaussian/gaussian.h"
#include "../apps/equalize/equalize.h"
#include "model_error.h"
#include "../apps/nn/tf.h"
#include "../apps/cnn/yolo.h"
#include "../apps/llm/llm.h"
#include "../apps/llm/vision_encoder.h"
#include "../../micropython/ztachip_port/mpy.h"
static std::vector<MPY_HANDLE> tensorLst;
static std::vector<MPY_HANDLE> tensorDisplayLst;
static std::vector<MPY_HANDLE> tensorCameraLst;
static std::vector<MPY_HANDLE> graphNodeLst;
static std::vector<MPY_HANDLE> graphLst;

static std::string llm_output;

static bool consoleCapture=false;

//
// Initialize ztachip from micropython
//
void MPY_Init() {
   if(HalInit()!=ZtaStatusOk) return;
   GdiInit();
   NetInit(0x0a0a0a63); // My local IP=10.10.10.99
   HalVideoInit(NULL);
}

// Remove all previously allocated objecys such as tensor,graphNode,graph
void MPY_DeleteAll() {
   int i;
   Graph *graph;
   // Make sure all the graph are completed
   for(i=0;i < (int)graphLst.size();i++) {
      graph=(Graph *)graphLst[i];
      while(graph->IsRunning())
         graph->Run(1000); // Keep running until done
   }   
   for(i=0;i < (int)graphLst.size();i++)
      delete (Graph *)graphLst[i];
   for(i=0;i < (int)graphNodeLst.size();i++)
      delete (GraphNode *)graphNodeLst[i];
   for(i=0;i < (int)tensorLst.size();i++)
      delete (TENSOR *)tensorLst[i];
   graphLst.clear();
   graphNodeLst.clear();
   tensorLst.clear();
   tensorDisplayLst.clear();
   tensorCameraLst.clear();
}

// API for set led state
void MPY_LedSet(uint32_t ledState) {
   LedSetState(ledState);
}

// API for pushbutton
uint32_t MPY_PushButtonState() {
   return PushButtonGetState();
}

// Get number of characters available in UART RX FIFO
int MPY_UartReadAvail() {
   if(consoleCapture)
      return 0;
   else
      return UartReadAvailable();
}

// Get UART character received
uint8_t MPY_UartRead() {
   if(consoleCapture)
      return 0;
   else
      return UartRead();
}

// Get FIFO room available for UART to accept new transmit characters

int MPY_UartWriteAvail() {
   return UartWriteAvailable();
}

// Transmit a character on UART
void MPY_UartWrite(const uint8_t ch) {
   UartWrite(ch); 
}

// Get time
uint32_t MPY_GetTimeMsec() {
   return TimeGet();
}

// Get elapsed time
uint32_t MPY_GetElapsedTimeMsec() {
   static uint32_t lastTime=0;
   uint32_t now;
   uint32_t elapsed;
   now=TimeGet();
   elapsed=(int32_t)now-(int32_t)lastTime;
   lastTime=now;
   return elapsed;
}

void MPY_Console_Capture(bool _capture) {
   consoleCapture = _capture;
}

int MPY_Console_Read() {
   if(!consoleCapture)
      return 0;
   if(UartReadAvailable() == 0)
      return 0;
   else
      return UartRead();
}

// API for camera

bool MPY_Camera_Capture() {
   return CameraCaptureReady();   
}

// API for Display

void MPY_Display_FlushScreenCanvas() {
   DisplayUpdateBuffer();
}

// Return the width of camera capture

int MPY_CameraWidth() {
   return WEBCAM_WIDTH;
}

// Return the height of camera capture

int MPY_CameraHeight() {
   return WEBCAM_HEIGHT;
}

// Return with width of display

int MPY_DisplayWidth() {
   return DISPLAY_WIDTH;
}

// Return the height of display

int MPY_DisplayHeight() {
   return DISPLAY_HEIGHT;
}

// Draw point

void MPY_Canvas_DrawPoint(int r,int c) {
   GdiDrawPoint(r,c);
}

// Draw text

void MPY_Canvas_DrawText(const char *str,int r,int c) {
   GdiDrawText(str,r,c);
}  

// Draw a rectangle

void MPY_Canvas_DrawRectangle(int r1,int c1,int r2,int c2) {
   GdiDrawRectangle(r1,c1,r2,c2);
}

// API for create tensor objects

MPY_HANDLE MPY_TENSOR_Create(eMPY_TensorType _type) {
   TENSOR *tensor;
   switch(_type) {
      case eMPY_TensorTypeCamera:
         {
         std::vector<int> dim={3,WEBCAM_HEIGHT,WEBCAM_WIDTH};
         tensor=new TENSOR();
         tensor->Create(TensorDataTypeUint8,TensorFormatInterleaved,TensorObjTypeRGB,dim);
         }
         break;
      case eMPY_TensorTypeDisplay:
         {
         std::vector<int> dim={3,DISPLAY_HEIGHT,DISPLAY_WIDTH};
         tensor=new TENSOR();
         tensor->Create(TensorDataTypeUint8,TensorFormatInterleaved,TensorObjTypeRGB,dim);
         }
         break;
      case eMPY_TensorTypeData:
         tensor=new TENSOR();
         break;
      default:
         return 0;
   }
   tensorLst.push_back((MPY_HANDLE)tensor);
   if(_type==eMPY_TensorTypeDisplay)
      tensorDisplayLst.push_back((MPY_HANDLE)tensor);
   else if(_type==eMPY_TensorTypeCamera)
      tensorCameraLst.push_back((MPY_HANDLE)tensor);
   return (MPY_HANDLE)tensor;
}

// Return number of dimentions for this tensor

int MPY_TENSOR_NumDim(MPY_HANDLE hwd) {
   TENSOR *tensor=(TENSOR *)hwd;
   return tensor->GetDimension()->size();
}

// Return size of a tensor dimension

int MPY_TENSOR_GetDim(MPY_HANDLE hwd,int dimIdx) {
   TENSOR *tensor=(TENSOR *)hwd;
   return tensor->GetDimension(dimIdx);
}

// Return buffer associated with the tensor

void *MPY_TENSOR_GetBuf(MPY_HANDLE hwd) {
   TENSOR *tensor=(TENSOR *)hwd;
   return tensor->GetBuf();
}

// Return buffer length associated with the tensor

int MPY_TENSOR_GetBufLen(MPY_HANDLE hwd) {
   TENSOR *tensor=(TENSOR *)hwd;
   return tensor->GetBufLen();
}

// Return data type of the tensor

eMPY_TensorDataType MPY_TENSOR_GetDataType(MPY_HANDLE hwd) {
   TENSOR *tensor=(TENSOR *)hwd;
   switch(tensor->GetDataType()) {
      case TensorDataTypeInt8:
         return eMPY_TensorDataTypeInt8;
      case TensorDataTypeUint8:
         return eMPY_TensorDataTypeUint8;
      case TensorDataTypeInt16:
         return eMPY_TensorDataTypeInt16;
      case TensorDataTypeUint16:
         return eMPY_TensorDataTypeUint16;
      case TensorDataTypeFloat32:
         return eMPY_TensorDataTypeFloat32;
      default:
         assert(0);      
   }
}

// Delete a tensor object

void MPY_TENSOR_Delete(MPY_HANDLE hwd) {
//   if(hwd != 0)
//      delete (TENSOR *)hwd;
}

// Bind last camera capture to the tensor

bool MPY_TENSOR_GetCameraCapture(MPY_HANDLE _tensor) {
   TENSOR *tensor;
   int i;
   if(_tensor != 0) {
      tensor=(TENSOR *)_tensor;
      if(tensor) 
         tensor->Alias((ZTA_SHARED_MEM)CameraGetCapture());
   }
   else {
      for(i=0;i < (int)tensorCameraLst.size();i++)
         MPY_TENSOR_GetCameraCapture(tensorCameraLst[i]);
   }
   return true;
}

// Any drawing to a display are first put on a canvas work space 
// before the whole canvas is being displayed.
// Bind display canvas workspace buffer to a tensor

bool MPY_TENSOR_GetScreenCanvas(MPY_HANDLE _tensor) {
   TENSOR *tensor;
   int i;
   if(_tensor != 0) {
      tensor=(TENSOR *)_tensor;
      if(tensor)
         tensor->Alias((ZTA_SHARED_MEM)DisplayGetBuffer()); 
   }
   else {
      for(i=0;i < (int)tensorDisplayLst.size();i++)
         MPY_TENSOR_GetScreenCanvas(tensorDisplayLst[i]);
   }
   return true;  
}

// API for GraphNode for transformation  

MPY_HANDLE MPY_GraphNodeCopyAndTransform_Create(
                  MPY_HANDLE input,MPY_HANDLE output,
                  eMPY_TensorColorSpace color,eMPY_TensorFormat format,eMPY_TensorDataType type,
                  int x,int y,int w,int h) {
   return MPY_GraphNodeCopyAndTransform_CreateRegion(input,output,color,format,type,
                                                     0,0,0,0,x,y,w,h);
}

MPY_HANDLE MPY_GraphNodeCopyAndTransform_CreateRegion(
                  MPY_HANDLE _tensorInput,
                  MPY_HANDLE _tensorOutput,
                  eMPY_TensorColorSpace _dstColorSpace,
                  eMPY_TensorFormat _dstFormat,
                  eMPY_TensorDataType _dstDataType,
                  int clip_x,int clip_y,int clip_w,int clip_h,
                  int _dst_x,int _dst_y,int _dst_w,int _dst_h
) {
   GraphNodeColorAndReshape *node;
   TensorObjType dstColorSpace;
   TensorFormat dstFormat;
   TensorDataType dstDataType;

   switch(_dstColorSpace) {
      case eMPY_TensorColorSpaceColor:
         dstColorSpace=TensorObjTypeRGB;
         break;
      case eMPY_TensorColorSpaceMonochromeMultiChannel:
         dstColorSpace=TensorObjTypeMonochrome;
         break;
      case eMPY_TensorColorSpaceMonoChromeSingleChannel:
         dstColorSpace=TensorObjTypeMonochromeSingleChannel;
         break;
      default:
         return 0;
   }
   switch(_dstFormat) {
      case eMPY_TensorFormatInterleaved:
         dstFormat=TensorFormatInterleaved;
         break;
      case eMPY_TensorFormatPlanar:
         dstFormat=TensorFormatSplit;
         break;
      default:
         return 0;
   }
   switch(_dstDataType) {
      case eMPY_TensorDataTypeInt8:
         dstDataType = TensorDataTypeInt8;
         break;
      case eMPY_TensorDataTypeUint8:
         dstDataType = TensorDataTypeUint8;
         break;
      case eMPY_TensorDataTypeInt16:
         dstDataType = TensorDataTypeInt16;
         break;
      case eMPY_TensorDataTypeUint16:
         dstDataType = TensorDataTypeUint16;
         break;
      case eMPY_TensorDataTypeFloat32:
         dstDataType = TensorDataTypeFloat32;
         break;
      default:
         assert(0);
   }
   node = new GraphNodeColorAndReshape();
   node->Create((TENSOR *)_tensorInput,
                (TENSOR *)_tensorOutput,
                dstColorSpace,
               dstFormat,
               dstDataType,
               clip_x,clip_y,clip_w,clip_h,
               _dst_x,_dst_y,_dst_w,_dst_h);
   graphNodeLst.push_back((MPY_HANDLE)node);
   return (MPY_HANDLE)node;
}

// Create graph node for canny edge detection

MPY_HANDLE MPY_GraphNodeCanny_Create(MPY_HANDLE _inputTensor,MPY_HANDLE _outputTensor) {
   GraphNodeCanny *node;
   TENSOR *inputTensor,*outputTensor;

   inputTensor=(TENSOR *)_inputTensor;
   outputTensor=(TENSOR *)_outputTensor;
   node = new GraphNodeCanny();
   node->Create(inputTensor,outputTensor);
   graphNodeLst.push_back((MPY_HANDLE)node);
   return (MPY_HANDLE)node;
}

// Set edge detection threshold for Canny algorithm

void MPY_GraphNodeCanny_SetThreshold(MPY_HANDLE _node,int _loThreshold,int _hiThreshold) {
   GraphNodeCanny *node=(GraphNodeCanny *)_node;
   node->SetThreshold(_loThreshold,_hiThreshold);
}

// Create graph node for gaussian blurring

MPY_HANDLE MPY_GraphNodeGaussian_Create(MPY_HANDLE _inputTensor,MPY_HANDLE _outputTensor) {
   GraphNodeGaussian *node;
   TENSOR *inputTensor,*outputTensor;

   inputTensor=(TENSOR *)_inputTensor;
   outputTensor=(TENSOR *)_outputTensor;
   node = new GraphNodeGaussian();
   node->Create(inputTensor,outputTensor);
   graphNodeLst.push_back((MPY_HANDLE)node);
   return (MPY_HANDLE)node;
}

// Set sigma of Gaussian algorithm

void MPY_GraphNodeGaussian_SetSigma(MPY_HANDLE _node,float sigma) {
   GraphNodeGaussian *node=(GraphNodeGaussian *)_node;
   node->SetSigma(sigma);
}

// Create graph node for Harris-Corner detection

MPY_HANDLE MPY_GraphNodeHarris_Create(MPY_HANDLE _inputTensor,MPY_HANDLE _outputTensor) {
   GraphNodeHarris *node;
   TENSOR *inputTensor,*outputTensor;

   inputTensor=(TENSOR *)_inputTensor;
   outputTensor=(TENSOR *)_outputTensor;
   node = new GraphNodeHarris();
   node->Create(inputTensor,outputTensor);
   graphNodeLst.push_back((MPY_HANDLE)node);
   return (MPY_HANDLE)node;
}

// Create graph node for optical flow

MPY_HANDLE MPY_GraphNodeOpticalFlow_Create(MPY_HANDLE _input,MPY_HANDLE _output) {
   GraphNodeOpticalFlow *node;
   TENSOR *x_gradient = new TENSOR();
   TENSOR *y_gradient = new TENSOR();
   TENSOR *t_gradient = new TENSOR();
   TENSOR *x_vect = new TENSOR();
   TENSOR *y_vect = new TENSOR();

   node = new GraphNodeOpticalFlow();

   node->Create((TENSOR *)_input,
               x_gradient,
               y_gradient,
               t_gradient,
               x_vect,
               y_vect,
               (TENSOR *)_output);
   tensorLst.push_back((MPY_HANDLE)x_gradient);
   tensorLst.push_back((MPY_HANDLE)y_gradient);
   tensorLst.push_back((MPY_HANDLE)t_gradient);
   tensorLst.push_back((MPY_HANDLE)x_vect);
   tensorLst.push_back((MPY_HANDLE)y_vect);
   graphNodeLst.push_back((MPY_HANDLE)node);
   return (MPY_HANDLE)node;
}

// Create graph node for image resize

MPY_HANDLE MPY_GraphNodeResize_Create(MPY_HANDLE _inputTensor,MPY_HANDLE _outputTensor,int w,int h) {
   GraphNodeResize *node;
   TENSOR *inputTensor,*outputTensor;

   inputTensor=(TENSOR *)_inputTensor;
   outputTensor=(TENSOR *)_outputTensor;
   node = new GraphNodeResize();
   node->Create(inputTensor,outputTensor,w,h);
   graphNodeLst.push_back((MPY_HANDLE)node);
   return (MPY_HANDLE)node;
}

// Share the same detector, model checks and packed kernels as vision_ai.cpp.
// Create loads the model before graph verification so Python can ask for
// its input size before constructing the resize node. DeleteAll owns it
// only after a successful load. No SSD output tensors are allocated.
MPY_HANDLE MPY_GraphNodeYolo_Create(MPY_HANDLE input,const char *id) {
   GraphNodeYolo *node=new GraphNodeYolo();
   if(node->Create((TENSOR *)input,id)!=ZtaStatusOk) {
      delete node;
      reportModelError(id);
      return 0;
   }
   graphNodeLst.push_back((MPY_HANDLE)node);
   return (MPY_HANDLE)node;
}

int MPY_GraphNodeYolo_Size(MPY_HANDLE hwd) {
   return ((GraphNodeYolo *)hwd)->Size();
}

// Convert only completed detections. The decoder keeps coordinates in
// [0,1], while the public Python API uses inclusive full-display pixels.
// A normalized right/bottom edge of 1 must stay inside the canvas.
const char *MPY_GraphNodeYolo_Result(MPY_HANDLE hwd,int i,int *values) {
   GraphNodeYolo *node=(GraphNodeYolo *)hwd;
   if(i<0 || i>=node->Count()) return nullptr;
   const auto &box=node->Result(i);
   auto pixel=[](float f,int length) {
      return f<=0 ? 0 : f>=1 ? length-1 : (int)(f*length);
   };
   values[0]=pixel(box.x1,MPY_DisplayWidth());
   values[1]=pixel(box.y1,MPY_DisplayHeight());
   values[2]=pixel(box.x2,MPY_DisplayWidth());
   values[3]=pixel(box.y2,MPY_DisplayHeight());
   values[4]=(int)(box.score*100+0.5f);
   return GraphNodeYolo::Label(box.id);
}

// Create graph node for TensorFlowLite 

MPY_HANDLE MPY_GraphNodeNeuralNet_Create(const char *modelFile,
                                       const char *labelFile,
                                       MPY_HANDLE _inputTensor,
                                       int numOutputTensor,
                                       MPY_HANDLE _outputTensor1,
                                       MPY_HANDLE _outputTensor2,
                                       MPY_HANDLE _outputTensor3,
                                       MPY_HANDLE _outputTensor4) {
   TfliteNn *node;

   node = new TfliteNn();
   node->Create(modelFile,
               (TENSOR *)_inputTensor,
               numOutputTensor,
               (TENSOR *)_outputTensor1,
               (TENSOR *)_outputTensor2,
               (TENSOR *)_outputTensor3,
               (TENSOR *)_outputTensor4);
   node->LabelLoad(labelFile);
   graphNodeLst.push_back((MPY_HANDLE)node);
   return (MPY_HANDLE)node;
}

// Get Label string associated with TensorFlowLite model

const char *MPY_GraphNodeNeuralNet_GetLabel(MPY_HANDLE hwd,int idx) {
   TfliteNn *node=(TfliteNn *)hwd;
   return node->LabelGet(idx);
}

// Create LLM graph node

MPY_HANDLE MPY_GraphNodeLLM_Create(const char *modelFile,
                                 const char *systemPrompt,
                                 float temperature,
                                 float p_threshold,
                                 float min_p,
                                 int k,
                                 int maxTokenResponse) {
   GraphNodeLLM *node;
   node = new GraphNodeLLM();
   node->Create();
   if(node->Open(modelFile)==ZtaStatusOk) {
      if(temperature==0.0)
         node->SetSamplingPolicyGreedy(maxTokenResponse);
      else
         node->SetSamplingPolicy(temperature,p_threshold,min_p,k,maxTokenResponse);
      node->SystemPrompt((char*)systemPrompt);
   } else {
      delete node;
      reportModelError(modelFile);
      return 0;
   }
   graphNodeLst.push_back((MPY_HANDLE)node);
   return (MPY_HANDLE)node;
}

void MPY_GraphNodeLLM_ClearContext(MPY_HANDLE hwd) {
   GraphNodeLLM *node=(GraphNodeLLM *)hwd;
   node->Clear();
}

void MPY_GraphNodeLLM_Reset(MPY_HANDLE hwd) {
   GraphNodeLLM *node=(GraphNodeLLM *)hwd;
   node->Reset();
}

void MPY_GraphNodeLLM_UserPrompt(MPY_HANDLE hwd,const char *userPrompt) {
   GraphNodeLLM *node=(GraphNodeLLM *)hwd;
   node->ClearStat();
   node->UserPrompt((char *)userPrompt);
}

// Reset releases system KV too; allow the demo to restore it before a new image.
void MPY_GraphNodeLLM_SystemPrompt(MPY_HANDLE hwd,const char *systemPrompt) {
   GraphNodeLLM *node=(GraphNodeLLM *)hwd;
   node->SystemPrompt(systemPrompt);
}

void MPY_GraphNodeLLM_VisionPrompt(MPY_HANDLE hwd,MPY_HANDLE _visionTensor) {
   GraphNodeLLM *node=(GraphNodeLLM *)hwd;
   node->VisionPrompt((TENSOR *)_visionTensor);
}

char *MPY_GraphNodeLLM_GetResponse(MPY_HANDLE hwd) {
   GraphNodeLLM *node=(GraphNodeLLM *)hwd;
   llm_output = node->m_output;
   node->m_output.clear();
   return (char *)llm_output.c_str();
}

// Create VisionEncoder graph node

MPY_HANDLE MPY_GraphNodeVisionEncoder_Create(const char *modelFile,
                                 MPY_HANDLE _inputTensor,
                                 MPY_HANDLE _outputTensor) {
   GraphNodeVisionEncoder *node;
   node = new GraphNodeVisionEncoder();
   node->Create((TENSOR *)_inputTensor,(TENSOR *)_outputTensor);
   if(node->Open(modelFile)!=ZtaStatusOk) {
      delete node;
      reportModelError(modelFile);
      return 0;
   }
   graphNodeLst.push_back((MPY_HANDLE)node);
   return (MPY_HANDLE)node;
}

void MPY_GraphNodeVisionEncoder_Clear(MPY_HANDLE hwd) {
   GraphNodeVisionEncoder *node=(GraphNodeVisionEncoder *)hwd;
   node->Clear();
}

void MPY_GraphNodeVisionEncoder_Reset(MPY_HANDLE hwd) {
   GraphNodeVisionEncoder *node=(GraphNodeVisionEncoder *)hwd;
   node->Reset();
}

// Delete a graph node

void MPY_GraphNode_Delete(MPY_HANDLE hwd) {
//   if(hwd != 0)
//      delete (GraphNode *)hwd;
}

// Delete a graph object

void MPY_Graph_Delete(MPY_HANDLE hwd) {
//   if(hwd != 0)
//      delete (Graph *)hwd;
}

// Create a graph

MPY_HANDLE MPY_Graph_Create(int numNodes,MPY_HANDLE *nodeLst) {
   Graph *graph;
   GraphNode *node;
   int i;

   graph = new Graph;
   for(i=0;i < numNodes;i++) {
      node=(GraphNode *)nodeLst[i];
      if(node)
         graph->Add(node);
   }
   // Reject mismatched resize dimensions before the first DMA transfer.
   if(graph->Verify()!=ZtaStatusOk) {
      delete graph;
      return 0;
   }
   // Verify can allocate temporary outputs for color/reshape nodes. Bind
   // the real canvas before the first frame, as well as after each flip.
   MPY_TENSOR_GetScreenCanvas(0);
   graphLst.push_back((MPY_HANDLE)graph);
   return (MPY_HANDLE)graph;
}

// Check if graph is currently busy processing

bool MPY_Graph_IsBusy(MPY_HANDLE _graph) {
   Graph *graph=(Graph *)_graph;
   if(graph)
      return graph->IsRunning();
   else
      return false;
}

// Abort currently running graph execution

void MPY_Graph_Abort(MPY_HANDLE _graph) {
   Graph *graph=(Graph *)_graph;
   if(graph)
      graph->Abort();
}

// Run the graph but on a timeout
// After timeout, this function needs to be called again to continue
// with the processing

bool MPY_Graph_RunWithTimeout(MPY_HANDLE _graph,uint32_t _timeout) {
   Graph *graph=(Graph *)_graph;
   if(!graph)
      return false;
   if(!graph->IsRunning() && graph->Prepare()!=ZtaStatusOk)
      return false;
   // Spend the window in native code. Returning to Python after every
   // CNN slice can cost a complete four-tile display pass per slice.
   ZtaStatus rc=graph->RunFor(_timeout);
   if(rc==ZtaStatusOk || rc==ZtaStatusPending)
      return true;
   graph->Abort();
   return false;
}

// Run the graph until completion

bool MPY_Graph_Run(MPY_HANDLE _graph) {
   Graph *graph=(Graph *)_graph;
   if(!graph)
      return false;
   graph->Prepare();
   graph->RunUntilCompletion();
   return true;
}

