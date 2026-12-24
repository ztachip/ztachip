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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <memory>
#include "../hal/hal.h"
#include "../base/zta.h"
#include "../base/ztalib.h"
#include "../base/util.h"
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
#include "../apps/nn/tf.h"
#include "../apps/gdi/gdi.h"
#include "../apps/llm/llm.h"
#include "../apps/llm/vision_encoder.h"

//---------------------------------------------------------------------
// Example on how to use ztachip for vision AI applications
// Input from webcam are processed by ztachip
// Show the following vision applications
//    - Optional image classification using MobinetV2 (ENABLE_IMAGE_CLASSIFIER)
//    - Object detection using SSD-MobinetV2
//    - Edge detection
//    - Harris-Corner feature extraction
//    - Optical flow
//    - Camera VLM chatbot ($LOAD captures one frame; $CLEAR returns to text)
//    - Run objectDetection+edgeDetection+OpticalFlow+HarrisCorner
//      same time
//----------------------------------------------------------------------

#define MAX_SSD_RESULT      4

#define MAX_OUTPUT          4

#define ALPHABET_DIM        16

#define GRAPH_EXE_TIMEOUT 15 // 15msec

#define GRAPH_AI_EXE_TIMEOUT 15 // 15msec

#define GRAPH_VISION_EXE_TIMEOUT 1 // 1msec polling of the vision encoder

#define VLM_IMAGE_SIZE 512

static const char *visionModel="VISION_ZTA_Z.ZUF";

static const char *textModel="TEXT_ZTA.ZUF";

#define AI_OUTPUT_NUM_LINE 3 // Number of lines to show AI output

#define AI_OUTPUT_LINE_WIDTH (WEBCAM_WIDTH/ALPHABET_DIM)

#define SYSTEM_PROMPT "You are a helpful assistant"

typedef struct {
   int x1,y1;
   int x2,y2;
   int probability;
   const char *label;
} SSD_RESULT;

typedef enum
{
  TestCaseObjectDetection=0,
  TestCaseEdgeDetection,
  TestCaseHarrisCorner,
  TestCaseOpticalFlow,
  TestCaseChatbot,
  TestCaseAll,
  TestCaseMax
} TestCase;

static const char *testcase_label[TestCaseMax]= {
   "ObjectDetect",
   "EdgeDetect",
   "PointOfInterest",
   "MotionDectect",
   "Chatbot",
   "MultiTasking"
};

#define NUM_PROGRESS  8

static const char *progress_str[NUM_PROGRESS]={"|","/","-","\\","|","/","-","\\"};

class Chatbot_UI {
public:
   Chatbot_UI();
   ~Chatbot_UI();
   ZtaStatus Create(bool _active);
   char *GetInput();
   void BlinkCursor();
   void SwitchToUser();
   void ShowResponse(std::string &output);
   void ShowMessage(const char *message);
public:
   char m_aiOutputLine[AI_OUTPUT_NUM_LINE][AI_OUTPUT_LINE_WIDTH+1];
   int m_aiOutputLineLen[AI_OUTPUT_NUM_LINE];
   bool m_inputPending;
   bool m_active;
   bool m_ignoreLF;
   int m_inputLen;   
   char m_input[256];
};

Chatbot_UI::Chatbot_UI() {
   m_inputLen = 0;
   m_inputPending = true;
   m_active = false;
   m_ignoreLF = false;
   for(int i=0;i < AI_OUTPUT_NUM_LINE;i++)
      m_aiOutputLineLen[i] = 0; 
}

Chatbot_UI::~Chatbot_UI() {
}

ZtaStatus Chatbot_UI::Create(bool _active) {
   m_inputLen = 0;
   m_inputPending = true;
   m_active = _active;
   m_ignoreLF = false;
   for(int i=0;i < AI_OUTPUT_NUM_LINE;i++) {
      memset(m_aiOutputLine[i],' ',AI_OUTPUT_LINE_WIDTH);
      m_aiOutputLine[i][AI_OUTPUT_LINE_WIDTH] = 0;
      m_aiOutputLineLen[i] = 0; 
   }
   if(_active) {
      m_aiOutputLine[0][0]='_';
      m_aiOutputLineLen[0]=1;
      strcpy(m_aiOutputLine[1],"Enter $IMAGE to capture image.");
      m_aiOutputLineLen[1]=strlen(m_aiOutputLine[1]);
      m_aiOutputLine[1][m_aiOutputLineLen[1]]=' ';
   }
   else {
      strcpy(m_aiOutputLine[1],"VLM is not available.");
      m_aiOutputLineLen[1]=strlen(m_aiOutputLine[1]);
      m_aiOutputLine[1][m_aiOutputLineLen[1]]=' ';

      strcpy(m_aiOutputLine[0],"Error download model.");
      m_aiOutputLineLen[0]=strlen(m_aiOutputLine[0]);
      m_aiOutputLine[0][m_aiOutputLineLen[0]]=' ';
   }
   return ZtaStatusOk;
}

void Chatbot_UI::BlinkCursor() {
   if(!m_active)
      return;
   if(m_inputPending) {
      if(m_aiOutputLine[0][m_aiOutputLineLen[0]-1]=='_')
         m_aiOutputLine[0][m_aiOutputLineLen[0]-1]=' ';
      else
         m_aiOutputLine[0][m_aiOutputLineLen[0]-1]='_';
   }
}

void Chatbot_UI::ShowResponse(std::string &output) {
   if(!m_active)
      return;
   if(!m_inputPending) {
      const char *str = output.c_str();
      for(int i=0;i < (int)output.size();i++) {
         if(str[i]=='\r')
            continue;
         if(str[i]!='\n') {
            m_aiOutputLine[0][m_aiOutputLineLen[0]] = str[i];
            m_aiOutputLineLen[0]++;
         }
         if(str[i]=='\n' || m_aiOutputLineLen[0] >= AI_OUTPUT_LINE_WIDTH) {
            for(int i=AI_OUTPUT_NUM_LINE-1;i >= 1;i--) {
               memcpy(m_aiOutputLine[i],m_aiOutputLine[i-1],sizeof(m_aiOutputLine[1]));
               m_aiOutputLineLen[i] = m_aiOutputLineLen[i-1];
            }
            m_aiOutputLineLen[0] = 0;
            memset(m_aiOutputLine[0],' ',AI_OUTPUT_LINE_WIDTH);
         }
      }
   }
}

void Chatbot_UI::ShowMessage(const char *message) {
   printf("%s\r\n",message);
   fflush(stdout);
   std::string output(message);
   output += '\n';
   ShowResponse(output);
}
char *Chatbot_UI::GetInput()
{
   char ch;
   if(!m_active) {
      while(UartReadAvailable()) {
         UartRead();
      }
      return 0;
   }
   for(;;) {    
      if(UartReadAvailable()) {
         ch = UartRead();
         if(m_ignoreLF && ch=='\n') {
            m_ignoreLF = false;
            continue;
         }
         m_ignoreLF = false;
         if(!m_inputPending) {
            for(int i=AI_OUTPUT_NUM_LINE-1;i >= 1;i--) {
               memcpy(m_aiOutputLine[i],m_aiOutputLine[i-1],AI_OUTPUT_LINE_WIDTH);
               m_aiOutputLineLen[i] = m_aiOutputLineLen[i-1];
            }
            memset(m_aiOutputLine[0],' ',AI_OUTPUT_LINE_WIDTH);
            m_aiOutputLineLen[0] = 1;
            m_aiOutputLine[0][0] = '_';
            m_inputPending = true;
            m_input[0] = 3;
            m_input[1] = 0;
            return m_input;
         }
         if(ch!=3 && ch!='\r' && ch!='\n')
            printf("%c",ch);
         fflush(stdout);
         if(ch=='\n' || ch=='\r') {
            m_ignoreLF = (ch=='\r');
            printf("\r\n");
            fflush(stdout);
            m_input[m_inputLen]=0;
            m_inputLen = 0;
            m_inputPending = false;
            for(int i=AI_OUTPUT_NUM_LINE-1;i >= 1;i--) {
               memcpy(m_aiOutputLine[i],m_aiOutputLine[i-1],AI_OUTPUT_LINE_WIDTH);
               m_aiOutputLineLen[i] = m_aiOutputLineLen[i-1];
            }
            if(m_aiOutputLineLen[1]>0) {
               m_aiOutputLine[1][m_aiOutputLineLen[1]-1]=' ';
               m_aiOutputLineLen[1]--;
            }
            memset(m_aiOutputLine[0],' ',AI_OUTPUT_LINE_WIDTH);
            m_aiOutputLineLen[0] = 0;
            return m_input;
         } else if(ch=='\b') {
            if(m_inputLen > 0) {
               m_inputLen--;
               if(m_aiOutputLineLen[0] > 1) {
                  m_aiOutputLine[0][m_aiOutputLineLen[0]-1] = ' ';
                  m_aiOutputLine[0][m_aiOutputLineLen[0]-2] = '_';
                  m_aiOutputLineLen[0]--;
               }
            }
         } else if(ch==3) {
         } else {
            if(m_inputLen < (int)(sizeof(m_input)-1)) {
               m_input[m_inputLen++]=ch;
               m_aiOutputLine[0][m_aiOutputLineLen[0]-1]=ch;
               if(m_aiOutputLineLen[0] < AI_OUTPUT_LINE_WIDTH) {
                  m_aiOutputLine[0][m_aiOutputLineLen[0]]='_';
                  m_aiOutputLineLen[0]++;
               } 
               else {
                  for(int i=AI_OUTPUT_NUM_LINE-1;i >= 1;i--) {
                     memcpy(m_aiOutputLine[i],m_aiOutputLine[i-1],AI_OUTPUT_LINE_WIDTH);
                     m_aiOutputLineLen[i] = m_aiOutputLineLen[i-1];
                  }
                  memset(m_aiOutputLine[0],' ',AI_OUTPUT_LINE_WIDTH); 
                  m_aiOutputLine[0][0] = '_';
                  m_aiOutputLineLen[0] = 1;
               }
            }
         } 
      }
      else
         break;
   }
   return 0;
}

void Chatbot_UI::SwitchToUser() {
   if(!m_active)
      return;
   if(!m_inputPending) {
      for(int i=AI_OUTPUT_NUM_LINE-1;i >= 1;i--) {
         memcpy(m_aiOutputLine[i],m_aiOutputLine[i-1],AI_OUTPUT_LINE_WIDTH);
         m_aiOutputLineLen[i] = m_aiOutputLineLen[i-1];
      }
      memset(m_aiOutputLine[0],' ',AI_OUTPUT_LINE_WIDTH);
      m_aiOutputLineLen[0] = 1;
      m_aiOutputLine[0][0] = '_';
      m_inputPending = true;
      printf("\r\n>");
      fflush(stdout);
   }
}

static int chatbot() {
   ZtaStatus rc;
   int i,j;
   int r;
   Graph graph;
   Graph graphLLM;
   Graph graphVLM;
   GraphNodeColorAndReshape nodeInput;
   GraphNodeColorAndReshape nodeOutput;
   static GraphNodeColorAndReshape nodeConvert2Int8;
   static Chatbot_UI chatbotUI;
   GraphNodeVisionEncoder nodeVisionEncoder;
   GraphNodeLLM nodeLLM;
   TENSOR tensorInput;
   TENSOR tensorOutput;
   TENSOR tensorLLM[2];
   char buf[128];
   int progress_cnt=0;
   uint8_t *displayBuffer;
   bool llmBusy=false;
   bool vlmBusy=false;
   char *prompt=0;

   memset(DisplayGetBuffer(),0,3*WEBCAM_WIDTH*WEBCAM_HEIGHT);
   GdiDrawText("Download models. Please wait...",0,0);
   FLUSH_DATA_CACHE();
   DisplayUpdateBuffer();

   std::vector<int> dim={3,WEBCAM_HEIGHT,WEBCAM_WIDTH};
   rc=tensorInput.Create(TensorDataTypeUint8,TensorFormatInterleaved,TensorObjTypeRGB,dim);
   tensorInput.Alias((ZTA_SHARED_MEM)CameraGetCapture());

   rc=nodeOutput.Create(&tensorInput,&tensorOutput,TensorObjTypeRGB,TensorFormatInterleaved,TensorDataTypeUint8);
   assert(rc==ZtaStatusOk);
   graph.Add(&nodeOutput);
   graph.Verify();
   rc=nodeConvert2Int8.Create(&tensorInput,&tensorLLM[0],TensorObjTypeRGB,TensorFormatSplit,TensorDataTypeInt8,
                              64,-16,512,512,0,0,512,512);
   assert(rc==ZtaStatusOk);
   rc=nodeVisionEncoder.Create(&tensorLLM[0],&tensorLLM[1]);
   assert(rc==ZtaStatusOk);
   rc=nodeVisionEncoder.Open(visionModel);
   if(rc != ZtaStatusOk)
      return 0;
   graphVLM.Add(&nodeConvert2Int8);
   graphVLM.Add(&nodeVisionEncoder);
   graphVLM.Verify();
   rc=nodeLLM.Create();
   assert(rc==ZtaStatusOk);
   rc=nodeLLM.Open(textModel);
   if(rc!=ZtaStatusOk)
      return 0;
   nodeLLM.SystemPrompt(SYSTEM_PROMPT);
   nodeLLM.SetSamplingPolicyGreedy(40);
   nodeLLM.SetConsoleOutput(true);
   graphLLM.Add(&nodeLLM);
   graphLLM.Verify();
   chatbotUI.Create(true);
   
   displayBuffer=DisplayGetBuffer();
   tensorOutput.Alias((ZTA_SHARED_MEM)displayBuffer);

   while(1) {
      if( PushButtonGetState()) {
         graphLLM.Abort();
         graphVLM.Abort();
         return 0;
      }
      if(CameraCaptureReady()) {
         displayBuffer=DisplayGetBuffer();
         // New capture available...
         tensorInput.Alias((ZTA_SHARED_MEM)CameraGetCapture());
         tensorOutput.Alias((ZTA_SHARED_MEM)displayBuffer);
         graph.Prepare();
         graph.RunUntilCompletion();
         chatbotUI.BlinkCursor();
         for(int i=0;i < AI_OUTPUT_NUM_LINE;i++) {
            GdiDrawText((const char *)chatbotUI.m_aiOutputLine[i],
                        WEBCAM_HEIGHT-ALPHABET_DIM*(i+1)-1,
                        0);
         }
         sprintf(buf,"%s %s", (char *)"Chatbot",progress_str[progress_cnt]);
         GdiDrawText(buf,0,WEBCAM_WIDTH-strlen(buf)*ALPHABET_DIM-8);
         if(++progress_cnt>=NUM_PROGRESS)
            progress_cnt=0;
         DisplayUpdateBuffer();
      } 
      prompt=chatbotUI.GetInput();
      if(prompt && *prompt) {
         if(prompt[0]==3) {
            if(vlmBusy) {
               graphVLM.Abort();
               nodeVisionEncoder.Reset();
               vlmBusy = false;
               nodeLLM.SystemPrompt(SYSTEM_PROMPT); //Resume LLM
            } else {
               graphLLM.Abort();
               nodeLLM.Clear();
               llmBusy = false;
            }
         }
         else if(strcmp(prompt,"$IMAGE")==0) {
            chatbotUI.ShowMessage("PROCESSING IMAGE. PLEASE WAIT...");
            graphLLM.Abort();
            // We need to free up LLM since we dont have enough memory to keep both VLM and LLM
            // in memory at same time
            nodeLLM.Reset();
            llmBusy = false;
            graphVLM.Prepare();
            graphVLM.Run(1);
            vlmBusy = true;
         }
         else {
            nodeLLM.UserPrompt(prompt);
            llmBusy = true;
            graphLLM.Prepare();
            graphLLM.Run(10);
         }
      }
      if(vlmBusy) {
         if(graphVLM.IsRunning())
            graphVLM.Run(40);
         else {
            // VLM is done so free up VLM memory since we dont have enough
            // memory for both VLM and LLM at same time
            nodeVisionEncoder.Reset();
            vlmBusy = false;
            // Not restart LLM with the vision tokens as prompts
            nodeLLM.SystemPrompt(SYSTEM_PROMPT);
            nodeLLM.VisionPrompt(&tensorLLM[1]);
            chatbotUI.ShowMessage("Ask something about the image");
         }
      }
      if(llmBusy) {
         if(graphLLM.IsRunning())
            graphLLM.Run(40);
         if(!nodeLLM.m_output.empty()) {
            chatbotUI.ShowResponse(nodeLLM.m_output);
            nodeLLM.m_output.clear();
         }
         if(!graphLLM.IsRunning()) {
            nodeLLM.Clear();
            llmBusy = false;
         }
      }
      if(!llmBusy && !vlmBusy)
         chatbotUI.SwitchToUser();
   }
   return 0;
}

static int vision(TestCase testcase) {
   ZtaStatus rc;
   int i,j;
   unsigned int vv;
   int r;
   Graph graph;
   Graph graphNN;
   GraphNodeColorAndReshape nodeInput;
   GraphNodeColorAndReshape nodeOutput;
   GraphNodeColorAndReshape nodeOutputs[MAX_OUTPUT];
   GraphNodeColorAndReshape nodeConvert2Mono;
   GraphNodeResize nodeResize;
   GraphNodeResize nodeResizeNN;
   GraphNodeGaussian nodeGaussian;
   GraphNodeCanny nodeCanny;
   GraphNodeEqualize nodeEqualize;
   GraphNodeHarris nodeHarris;
   GraphNodeOpticalFlow nodeOpticalFlow;
   TfliteNn nodeNN;
   TENSOR tensorInput;
   TENSOR tensorInputNN;
   TENSOR tensorOutput;
   TENSOR tensorOutputs[MAX_OUTPUT];
   TENSOR tensorResize;
   TENSOR tensorSSDInput;
   TENSOR tensorNN[4];
   TENSOR tensorLLM[2];
   TENSOR tensorHarris;
   TENSOR tensorOpticalFlowInput;
   TENSOR tensorOpticalFlowGradientX;
   TENSOR tensorOpticalFlowGradientY;
   TENSOR tensorOpticalFlowGradientT;
   TENSOR tensorOpticalFlowVectX;
   TENSOR tensorOpticalFlowVectY;
   TENSOR tensorOpticalFlowDisplay;
   TENSOR tensor[16];
   bool ssd_valid=false;
   char buf[128];
   static SSD_RESULT ssd_result[MAX_SSD_RESULT];
   int ssd_result_cnt=0;
   int progress_cnt=0;
   uint8_t *displayBuffer;

   std::vector<int> dim={3,WEBCAM_HEIGHT,WEBCAM_WIDTH};
   rc=tensorInput.Create(TensorDataTypeUint8,TensorFormatInterleaved,TensorObjTypeRGB,dim);
   // Alias explicitly so the tensor never owns/frees the driver's buffer.
   // Release its temporary allocation now, before any model loading.
   tensorInput.Alias((ZTA_SHARED_MEM)CameraGetCapture());

   if(testcase==TestCaseEdgeDetection) {
      // Graph for edge detection
      rc=nodeInput.Create(&tensorInput,&tensor[1],TensorObjTypeRGB,TensorFormatSplit,TensorDataTypeUint8);
      assert(rc==ZtaStatusOk);
      rc=nodeConvert2Mono.Create(&tensor[1],&tensor[2],TensorObjTypeMonochromeSingleChannel,TensorFormatSplit,TensorDataTypeUint8);
      assert(rc==ZtaStatusOk);
      rc=nodeCanny.Create(&tensor[2],&tensor[3]);
      assert(rc==ZtaStatusOk);
      nodeCanny.SetThreshold(81,100);
      rc=nodeOutput.Create(&tensor[3],&tensorOutput,TensorObjTypeMonochrome,TensorFormatInterleaved,TensorDataTypeUint8,TensorDataTypeUint8);
      assert(rc==ZtaStatusOk);

      graph.Add(&nodeInput);
      graph.Add(&nodeConvert2Mono);
      graph.Add(&nodeCanny);
      graph.Add(&nodeOutput);
      graph.Verify();
   } else if(testcase==TestCaseOpticalFlow) {
      // Graph for optical flow
      rc=nodeInput.Create(&tensorInput,&tensor[1],TensorObjTypeRGB,TensorFormatSplit,TensorDataTypeUint8);
      assert(rc==ZtaStatusOk);
      rc=nodeConvert2Mono.Create(&tensor[1],
                                 &tensorOpticalFlowInput,
                                 TensorObjTypeMonochromeSingleChannel,
                                 TensorFormatSplit,
                                 TensorDataTypeUint8);
      assert(rc==ZtaStatusOk);
      rc=nodeOpticalFlow.Create(&tensorOpticalFlowInput,
                              &tensorOpticalFlowGradientX,
                              &tensorOpticalFlowGradientY,
                              &tensorOpticalFlowGradientT,
                              &tensorOpticalFlowVectX,
                              &tensorOpticalFlowVectY,
                              &tensorOpticalFlowDisplay);
      assert(rc==ZtaStatusOk);
      rc=nodeOutput.Create(&tensorOpticalFlowDisplay,&tensorOutput,TensorObjTypeRGB,TensorFormatInterleaved,TensorDataTypeUint8);
      assert(rc==ZtaStatusOk);

      graph.Add(&nodeInput);
      graph.Add(&nodeConvert2Mono);
      graph.Add(&nodeOpticalFlow);
      graph.Add(&nodeOutput);
      graph.Verify();
   } else if(testcase==TestCaseHarrisCorner) {
      // Graph for harris-corner feature detection
      rc=nodeInput.Create(&tensorInput,&tensor[1],TensorObjTypeRGB,TensorFormatSplit,TensorDataTypeUint8);
      assert(rc==ZtaStatusOk);
      rc=nodeConvert2Mono.Create(&tensor[1],&tensor[2],TensorObjTypeMonochromeSingleChannel,TensorFormatSplit,TensorDataTypeUint8);
      assert(rc==ZtaStatusOk);
      rc=nodeHarris.Create(&tensor[2],&tensorHarris);
      assert(rc==ZtaStatusOk);
      rc=nodeOutput.Create(&tensor[1],&tensorOutput,TensorObjTypeRGB,TensorFormatInterleaved,TensorDataTypeUint8);
      assert(rc==ZtaStatusOk);

      graph.Add(&nodeInput);
      graph.Add(&nodeConvert2Mono);
      graph.Add(&nodeHarris);
      graph.Add(&nodeOutput);
      graph.Verify();
   } else if(testcase==TestCaseObjectDetection) {
      // Graph for object detection using SSD-Mobinet model.
      rc=nodeInput.Create(&tensorInput,&tensor[1],TensorObjTypeRGB,TensorFormatSplit,TensorDataTypeUint8);
      assert(rc==ZtaStatusOk);
      rc=nodeResize.Create(&tensor[1],&tensor[2],300,300);
      assert(rc==ZtaStatusOk);
      rc=nodeNN.Create("detect.tflite",&tensor[2],4,&tensorNN[0],&tensorNN[1],&tensorNN[2],&tensorNN[3]);
      assert(rc==ZtaStatusOk);
      rc=nodeNN.LabelLoad("labelmap.txt");
      assert(rc==ZtaStatusOk);

      graphNN.Add(&nodeInput);
      graphNN.Add(&nodeResize);
      graphNN.Add(&nodeNN);
      graphNN.Verify();

      // Graph to show background camera capture when doing object detection
      rc=nodeOutput.Create(&tensorInput,&tensorOutput,TensorObjTypeRGB,TensorFormatInterleaved,TensorDataTypeUint8);
      assert(rc==ZtaStatusOk);
      graph.Add(&nodeOutput);
      graph.Verify();
   } else if(testcase==TestCaseAll) {
      int w=WEBCAM_WIDTH/2;
      int h=WEBCAM_HEIGHT/2;
      rc=nodeInput.Create(&tensorInput,&tensor[1],TensorObjTypeRGB,TensorFormatSplit,TensorDataTypeUint8);
      assert(rc==ZtaStatusOk);
      rc=nodeResize.Create(&tensor[1],&tensorResize,w,h);
      assert(rc==ZtaStatusOk);
      // Object detection background. The output is the top left tile of full display
      rc=nodeOutputs[0].Create(&tensorResize,&tensorOutputs[0],TensorObjTypeRGB,TensorFormatInterleaved,TensorDataTypeUint8,
                           0,0,0,0,
                           0,0,w*2,h*2);

      assert(rc==ZtaStatusOk);

      rc=nodeConvert2Mono.Create(&tensorResize,&tensor[2],TensorObjTypeMonochromeSingleChannel,TensorFormatSplit,TensorDataTypeUint8);
      assert(rc==ZtaStatusOk);
      rc=nodeCanny.Create(&tensor[2],&tensor[3]);
      assert(rc==ZtaStatusOk);
      nodeCanny.SetThreshold(81,100);
      // Output for edge detection is the top right tile of full display
      rc=nodeOutputs[1].Create(&tensor[3],&tensorOutputs[1],TensorObjTypeMonochrome,TensorFormatInterleaved,TensorDataTypeUint8,
                           0,0,0,0,
                           w,0,w*2,h*2);
      assert(rc==ZtaStatusOk);

      // Harris corner
      rc=nodeHarris.Create(&tensor[2],&tensorHarris);
      assert(rc==ZtaStatusOk);
      // Output of harris-corner is the bottom left tile of full display
      rc=nodeOutputs[2].Create(&tensorResize,&tensorOutputs[2],TensorObjTypeRGB,TensorFormatInterleaved,TensorDataTypeUint8,
                           0,0,0,0,
                           0,h,w*2,h*2);
      assert(rc==ZtaStatusOk);

      // OpticalFlow
      rc=nodeOpticalFlow.Create(&tensor[2],
                              &tensorOpticalFlowGradientX,
                              &tensorOpticalFlowGradientY,
                              &tensorOpticalFlowGradientT,
                              &tensorOpticalFlowVectX,
                              &tensorOpticalFlowVectY,
                              &tensorOpticalFlowDisplay);
      assert(rc==ZtaStatusOk);
      // Output of optical flow is the bottom right tile of full display
      rc=nodeOutputs[3].Create(&tensorOpticalFlowDisplay,&tensorOutputs[3],TensorObjTypeRGB,TensorFormatInterleaved,TensorDataTypeUint8,
                           0,0,0,0,
                           w,h,w*2,h*2);
      assert(rc==ZtaStatusOk);

      // ------------------
      // This is the first graph. Doing the vision processing
      // ------------------

      graph.Add(&nodeInput);
      graph.Add(&nodeResize);
      // Object detection background
      graph.Add(&nodeOutputs[0]);
      // Edge detection
      graph.Add(&nodeConvert2Mono);
      graph.Add(&nodeCanny);
      graph.Add(&nodeOutputs[1]);
      // HarrisCorner
      graph.Add(&nodeHarris);
      graph.Add(&nodeOutputs[2]);
      // OpticalFlow
      graph.Add(&nodeOpticalFlow);
      graph.Add(&nodeOutputs[3]);
      graph.Verify();

      //---------------------
      // There is the second graph that doing ObjectDetection AI processing
      // ---------------------

      rc=nodeResizeNN.Create(&tensor[1],&tensorSSDInput,300,300);
      assert(rc==ZtaStatusOk);
      rc=nodeNN.Create("detect.tflite",&tensorSSDInput,4,&tensorNN[0],&tensorNN[1],&tensorNN[2],&tensorNN[3]);
      assert(rc==ZtaStatusOk);
      rc=nodeNN.LabelLoad("labelmap.txt");
      assert(rc==ZtaStatusOk);
      graphNN.Add(&nodeResizeNN);
      graphNN.Add(&nodeNN);
      graphNN.Verify();
   }
   // Verify() allocated display outputs. Release those temporary buffers and
   // alias the driver's display buffer before loading the large resident models.
   displayBuffer=DisplayGetBuffer();
   if(testcase==TestCaseAll) {
      for(int i=0;i < MAX_OUTPUT;i++)
         tensorOutputs[i].Alias((ZTA_SHARED_MEM)displayBuffer);
   } else {
      tensorOutput.Alias((ZTA_SHARED_MEM)displayBuffer);
   }

   while(1) {
      if(PushButtonGetState()) {
         graphNN.Abort();
         return 0;
      }

      if(CameraCaptureReady()) {
         displayBuffer=DisplayGetBuffer();
         // New capture available...
         tensorInput.Alias((ZTA_SHARED_MEM)CameraGetCapture());
         if(testcase==TestCaseAll) {
            for(int i=0;i < MAX_OUTPUT;i++) {
               tensorOutputs[i].Alias((ZTA_SHARED_MEM)displayBuffer);
            }
         } else {
            tensorOutput.Alias((ZTA_SHARED_MEM)displayBuffer);
         }

         // Execute first graph to completion since these are fast tasks

         graph.Prepare();
         graph.RunUntilCompletion();

         FLUSH_DATA_CACHE();
         if(testcase==TestCaseHarrisCorner || testcase==TestCaseAll) {
            // Update display with point-of-interests from Harris-Corner algorithm
            uint16_t *harris_p=(uint16_t *)tensorHarris.GetBuf();
            int i;
            int w,h;
            if(testcase==TestCaseAll) {
               w=WEBCAM_WIDTH/2;
               h=WEBCAM_HEIGHT/2;
            } else {
               w=WEBCAM_WIDTH;
               h=WEBCAM_HEIGHT;
            }
            for(i=0;i < h;i++) {
               for(j=0;j < w;j++,harris_p++) {
                  if(*harris_p != 0) {
                     GdiDrawPoint((testcase==TestCaseAll)?(i+h):i,j);
                  }
               }
            }
         }
         if(testcase==TestCaseObjectDetection || testcase==TestCaseAll) {
              // Update display with object detection boxes if available
            if(ssd_valid) {
               for(int i=0;i < ssd_result_cnt;i++) {
                  sprintf(buf,"%s 0.%02d",(char *)ssd_result[i].label,ssd_result[i].probability);
                  GdiDrawText(buf,
                              ssd_result[i].y1+2,
                              ssd_result[i].x1+2);

                  GdiDrawRectangle(ssd_result[i].y1,
                                 ssd_result[i].x1,
                                 ssd_result[i].y2,
                                 ssd_result[i].x2);
               }
            }
         }
         // Update screen label
         sprintf(buf,"%s %s", (char *)testcase_label[testcase],progress_str[progress_cnt]);
         GdiDrawText(buf,0,WEBCAM_WIDTH-strlen(buf)*ALPHABET_DIM-8);
         if(++progress_cnt>=NUM_PROGRESS)
            progress_cnt=0;
         // Update video memory
         DisplayUpdateBuffer();
      } 
      if(testcase==TestCaseObjectDetection || testcase==TestCaseAll) {
         if(graphNN.IsRunning()) {
            graphNN.Run(GRAPH_EXE_TIMEOUT);
            if(!graphNN.IsRunning())
            {
               // Got new result from object detection. Save it to display later
               FLUSH_DATA_CACHE();
               float *box_p=(float *)tensorNN[0].GetBuf();
               float *classes_p=(float *)tensorNN[1].GetBuf();
               float *probability_p=(float *)tensorNN[2].GetBuf();
               float *numDetect_p=(float *)tensorNN[3].GetBuf();
               ssd_result_cnt=(int)numDetect_p[0];
               if(ssd_result_cnt > MAX_SSD_RESULT)
                  ssd_result_cnt=MAX_SSD_RESULT;
               if(ssd_result_cnt < 0)
                  ssd_result_cnt=0;
               for(int i=0;i < ssd_result_cnt;i++) {
                  ssd_result[i].x1=box_p[4*i+1]*WEBCAM_WIDTH;
                  ssd_result[i].y1=box_p[4*i+0]*WEBCAM_HEIGHT;
                  ssd_result[i].x2=box_p[4*i+3]*WEBCAM_WIDTH;
                  ssd_result[i].y2=box_p[4*i+2]*WEBCAM_HEIGHT;
                  ssd_result[i].probability=probability_p[i]*100;
                  ssd_result[i].label=nodeNN.LabelGet((int)classes_p[i]);
                  if(testcase==TestCaseAll) {
                     ssd_result[i].x1=ssd_result[i].x1>>1;
                     ssd_result[i].y1=ssd_result[i].y1>>1;
                     ssd_result[i].x2=ssd_result[i].x2>>1;
                     ssd_result[i].y2=ssd_result[i].y2>>1;
                  }
               }
               ssd_valid=true;
            }
         }
         graphNN.Prepare();     
      }
   }
   return 0;
}

void ztachip_demo() {
   int testcase=TestCaseChatbot;
   int count;

   for(;;) {
      if(testcase == TestCaseChatbot)
         chatbot();
      else
         vision((TestCase)testcase);
      count=0;
      for(;;) {
         if(PushButtonGetState())
            count=0;
         else
            count++;
         if(count > 1000)
            break;
      }
      testcase++;
      if(testcase >= TestCaseMax)
         testcase = 0;
   }
}