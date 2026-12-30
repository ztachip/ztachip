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

// This header file defined the interface between micropython and ztachip

#ifndef _MPY_H_
#define _MPY_H_

#include <stdint.h>
#include <stdbool.h>

typedef uintptr_t MPY_HANDLE;

typedef enum {
   eMPY_TensorDataTypeInt8,
   eMPY_TensorDataTypeUint8,
   eMPY_TensorDataTypeInt16,
   eMPY_TensorDataTypeUint16,
   eMPY_TensorDataTypeFloat32
} eMPY_TensorDataType;

typedef enum {
    eMPY_TensorTypeCamera,
    eMPY_TensorTypeDisplay,
    eMPY_TensorTypeData
} eMPY_TensorType;

typedef enum {
   eMPY_TensorFormatInterleaved,
   eMPY_TensorFormatPlanar
} eMPY_TensorFormat;

typedef enum {
    eMPY_TensorColorSpaceColor,
    eMPY_TensorColorSpaceMonochromeMultiChannel,
    eMPY_TensorColorSpaceMonoChromeSingleChannel
} eMPY_TensorColorSpace;

#ifdef __cplusplus
extern "C" {
#endif
extern void MPY_Init();
extern void MPY_DeleteAll();
extern void MPY_LedSet(uint32_t ledState);
extern uint32_t MPY_PushButtonState();
extern int MPY_UartReadAvail(void);
extern uint8_t MPY_UartRead(void);
extern int MPY_UartWriteAvail(void);
extern void MPY_UartWrite(const uint8_t ch);
extern uint32_t MPY_GetTimeMsec();
extern uint32_t MPY_GetElapsedTimeMsec();
extern void MPY_Console_Capture(bool _capture);
extern int MPY_Console_Read();
extern bool MPY_Camera_Capture();
extern void MPY_Display_FlushScreenCanvas();
extern void MPY_Canvas_DrawText(const char *str,int r,int c);
extern void MPY_Canvas_DrawPoint(int r,int c);
extern void MPY_Canvas_DrawRectangle(int r1,int c1,int r2,int c2);
extern MPY_HANDLE MPY_GraphNodeCopyAndTransform_Create(
                    MPY_HANDLE _tensorInput,
                    MPY_HANDLE _tensorOutput,
                    eMPY_TensorColorSpace _dstColorSpace,
                    eMPY_TensorFormat _dstFormat,
                    eMPY_TensorDataType _dstDataType,
                    int _dst_x,int _dst_y,int _dst_dx,int _dst_dy);
extern MPY_HANDLE MPY_GraphNodeCopyAndTransform_CreateRegion(
                    MPY_HANDLE input,MPY_HANDLE output,eMPY_TensorColorSpace color,
                    eMPY_TensorFormat format,eMPY_TensorDataType type,
                    int clip_x,int clip_y,int clip_w,int clip_h,
                    int dst_x,int dst_y,int dst_w,int dst_h);
extern MPY_HANDLE MPY_GraphNodeGaussian_Create(MPY_HANDLE _inputTensor,MPY_HANDLE _outputTensor);
extern void MPY_GraphNodeGaussian_SetSigma(MPY_HANDLE _node,float sigma);
extern MPY_HANDLE MPY_GraphNodeHarris_Create(MPY_HANDLE _inputTensor,MPY_HANDLE _outputTensor);
extern MPY_HANDLE MPY_GraphNodeCanny_Create(MPY_HANDLE _inputTensor,MPY_HANDLE _outputTensor);
extern void MPY_GraphNodeCanny_SetThreshold(MPY_HANDLE _node,int _loThreshold,int _hiThreshold);
extern MPY_HANDLE MPY_GraphNodeOpticalFlow_Create(MPY_HANDLE _input,MPY_HANDLE _output);
extern MPY_HANDLE MPY_GraphNodeResize_Create(MPY_HANDLE _inputTensor,MPY_HANDLE _outputTensor,int w,int h);
extern MPY_HANDLE MPY_GraphNodeLLM_Create(const char *modelFile,
                                            const char *systemPrompt,
                                            float temperature,
                                            float p_threshold,
                                            float min_p,
                                            int k,
                                            int maxTokenResponse);
extern void MPY_GraphNodeLLM_ClearContext(MPY_HANDLE hwd);
extern void MPY_GraphNodeLLM_Reset(MPY_HANDLE hwd);
extern void MPY_GraphNodeLLM_UserPrompt(MPY_HANDLE hwd,const char *userPrompt);
extern void MPY_GraphNodeLLM_SystemPrompt(MPY_HANDLE hwd,const char *systemPrompt);
extern void MPY_GraphNodeLLM_VisionPrompt(MPY_HANDLE hwd,MPY_HANDLE _visionTensor);
char *MPY_GraphNodeLLM_GetResponse(MPY_HANDLE hwd);
MPY_HANDLE MPY_GraphNodeVisionEncoder_Create(const char *path,MPY_HANDLE input,MPY_HANDLE output);
void MPY_GraphNodeVisionEncoder_Reset(MPY_HANDLE node);
void MPY_GraphNodeVisionEncoder_Clear(MPY_HANDLE node);
extern MPY_HANDLE MPY_GraphNodeYolo_Create(MPY_HANDLE input,const char *id);
extern int MPY_GraphNodeYolo_Size(MPY_HANDLE hwd);
extern const char *MPY_GraphNodeYolo_Result(MPY_HANDLE hwd,int index,int *values);
extern MPY_HANDLE MPY_GraphNodeNeuralNet_Create(const char *modelFile,
                                                const char *labelFile,
                                                MPY_HANDLE _inputTensor,
                                                int numOutputTensor,
                                                MPY_HANDLE _outputTensor1,
                                                MPY_HANDLE _outputTensor2,
                                                MPY_HANDLE _outputTensor3,
                                                MPY_HANDLE _outputTensor4);
extern const char *MPY_GraphNodeNeuralNet_GetLabel(MPY_HANDLE hwd,int idx);
extern void MPY_GraphNode_Delete(MPY_HANDLE hwd);
extern void MPY_Graph_Delete(MPY_HANDLE hwd);
extern MPY_HANDLE MPY_Graph_Create(int numNodes,MPY_HANDLE *nodeLst);
extern bool MPY_Graph_IsBusy(MPY_HANDLE _graph);
extern void MPY_Graph_Abort(MPY_HANDLE _graph);
extern bool MPY_Graph_RunWithTimeout(MPY_HANDLE _graph,uint32_t _timeout);
extern bool MPY_Graph_Run(MPY_HANDLE _graph);
extern MPY_HANDLE MPY_TENSOR_Create(eMPY_TensorType _type);
extern int MPY_TENSOR_NumDim(MPY_HANDLE hwd);
extern int MPY_TENSOR_GetDim(MPY_HANDLE hwd,int dimIdx);
extern void *MPY_TENSOR_GetBuf(MPY_HANDLE hwd);
extern int MPY_TENSOR_GetBufLen(MPY_HANDLE hwd);
extern eMPY_TensorDataType MPY_TENSOR_GetDataType(MPY_HANDLE hwd);
extern void MPY_TENSOR_Delete(MPY_HANDLE hwd);
extern bool MPY_TENSOR_GetCameraCapture(MPY_HANDLE _tensor);
extern bool MPY_TENSOR_GetScreenCanvas(MPY_HANDLE _tensor);
extern int MPY_CameraWidth();
extern int MPY_CameraHeight();
extern int MPY_DisplayWidth();
extern int MPY_DisplayHeight();
#ifdef __cplusplus
}
#endif

#endif
