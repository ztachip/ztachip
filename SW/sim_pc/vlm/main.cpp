// Console version of SW/src/vision_ai.cpp::chatbot().
// Run from SW/sim_pc/vlm. Optional arguments select the directory holding
// both SIM_PC ZUF files and the BMP read on each $IMAGE command.
// Build and model-generation commands are in README.md beside this file.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <exception>
#include <iostream>
#include <string>
#include <vector>
#include "apps/llm/llm.h"
#include "apps/llm/vision_encoder.h"
#include "photo.h"

static constexpr char SYSTEM_PROMPT[]="You are a helpful assistant";

static volatile sig_atomic_t interrupted=0;

static void OnInterrupt(int) {
   interrupted=1;
}

// Read a line from the terminal only when idle. While a graph is running,
// poll for Ctrl+C without blocking.
class Chatbot_UI {
public:
   void SwitchToUser() {
      signal(SIGINT,SIG_DFL);
      printf("You> ");
      fflush(stdout);
      m_waiting=true;
   }

   const char *GetInput() {
      if(!m_waiting)
         return interrupted ? "\003" : nullptr;
      if(!std::getline(std::cin,m_input))
         return "$QUIT";
      if(!m_input.empty() && m_input.back()=='\r')
         m_input.pop_back();
      m_waiting=false;
      interrupted=0;
      signal(SIGINT,OnInterrupt);
      return m_input.c_str();
   }

   void ShowMessage(const char *msg) {
      printf("%s\n",msg);
      fflush(stdout);
   }

private:
   bool m_waiting=false;
   std::string m_input;
};

// Follow vision_ai.cpp::chatbot(). Only one graph runs at a time. The
// encoder runs once per $IMAGE and the decoder runs once per question.
static int chatbot(const std::string& modelDir,const char *imageFile) {
   ZtaStatus rc;
   Chatbot_UI chatbotUI;

   // Declare owners before borrowers so graphs are destroyed first. The
   // encoder reads [0] and fills [1]. The decoder borrows [1] for prefill.
   TENSOR tensorLLM[2];
   GraphNodeVisionEncoder nodeVisionEncoder;
   GraphNodeLLM nodeLLM;
   Graph graphLLM;
   Graph graphVLM;
   bool llmBusy=false;
   bool vlmBusy=false;
   const char *prompt=0;
   const std::string visionModel=modelDir+"/VISION_SIM_PC.ZUF";
   const std::string textModel=modelDir+"/TEXT_SIM_PC.ZUF";

   // The PC graph contains only the encoder. Its input is planar INT8
   // [3,512,512], and its output is FP32 [64,576].
   std::vector<int> dim={3,VLM_IMAGE_SIZE,VLM_IMAGE_SIZE};
   rc=tensorLLM[0].Create(TensorDataTypeInt8,TensorFormatSplit,TensorObjTypeRGB,dim);
   if(rc!=ZtaStatusOk)
      return 1;
   rc=nodeVisionEncoder.Create(&tensorLLM[0],&tensorLLM[1],VLM_IMAGE_SIZE,VLM_IMAGE_SIZE);
   if(rc!=ZtaStatusOk)
      return 1;
   rc=nodeVisionEncoder.Open(visionModel.c_str());
   if(rc!=ZtaStatusOk) {
      fprintf(stderr,"Cannot load %s\n",visionModel.c_str());
      return 1;
   }
   graphVLM.Add(&nodeVisionEncoder);
   if(graphVLM.Verify()!=ZtaStatusOk)
      return 1;

   rc=nodeLLM.Create();
   if(rc!=ZtaStatusOk)
      return 1;
   rc=nodeLLM.Open(textModel.c_str());
   if(rc!=ZtaStatusOk) {
      fprintf(stderr,"Cannot load %s\n",textModel.c_str());
      return 1;
   }
   if(nodeLLM.SystemPrompt(SYSTEM_PROMPT)!=ZtaStatusOk)
      return 1;
   if(nodeLLM.SetSamplingPolicyGreedy(40)!=ZtaStatusOk)
      return 1;
   nodeLLM.SetConsoleOutput(true);
   graphLLM.Add(&nodeLLM);
   if(graphLLM.Verify()!=ZtaStatusOk)
      return 1;

   printf("Enter a question, $IMAGE to process %s, $CLEAR for text only, or $QUIT to exit.\n",imageFile);
   chatbotUI.SwitchToUser();
   // Each graph owns its progress between polls. Issue the first short
   // poll when accepting a command, then resume in 40 ms slices below.
   // A synchronous reference call may take longer than the poll budget.
   while(1) {
      prompt=chatbotUI.GetInput();
      if(prompt && *prompt) {
         if(prompt[0]==3) {
            if(vlmBusy) {
               graphVLM.Abort();
               nodeVisionEncoder.Reset();
               vlmBusy=false;
               if(nodeLLM.SystemPrompt(SYSTEM_PROMPT)!=ZtaStatusOk)
                  return 1;
            } else {
               graphLLM.Abort();
               nodeLLM.Clear();
               llmBusy=false;
            }
            chatbotUI.ShowMessage("\nCancelled.");
         }
         else if(strcmp(prompt,"$IMAGE")==0) {
            // Read first so a bad BMP leaves the previous conversation intact.
            if(!ReadImage(imageFile,tensorLLM[0])) {
               fprintf(stderr,"Expected a 640x480 uncompressed 24-bit BMP at %s\n",imageFile);
               chatbotUI.SwitchToUser();
               continue;
            }
            chatbotUI.ShowMessage("PROCESSING IMAGE. PLEASE WAIT...");
            graphLLM.Abort();
            // Release the LLM workspace before starting the vision graph.
            nodeLLM.Reset();
            llmBusy=false;
            if(graphVLM.Prepare()!=ZtaStatusOk)
               return 1;
            rc=graphVLM.Run(1);
            if(rc!=ZtaStatusOk && rc!=ZtaStatusPending)
               return 1;
            vlmBusy=true;
         }
         else if(strcmp(prompt,"$CLEAR")==0) {
            // Reset forgets both prefixes. Queue the initial text prompt again.
            graphLLM.Abort();
            nodeLLM.Reset();
            if(nodeLLM.SystemPrompt(SYSTEM_PROMPT)!=ZtaStatusOk)
               return 1;
            chatbotUI.ShowMessage("Text only.");
         }
         else if(strcmp(prompt,"$QUIT")==0) {
            graphLLM.Abort();
            graphVLM.Abort();
            return 0;
         }
         else {
            if(nodeLLM.UserPrompt(prompt)!=ZtaStatusOk)
               return 1;
            llmBusy=true;
            printf("Assistant> ");
            fflush(stdout);
            if(graphLLM.Prepare()!=ZtaStatusOk)
               return 1;
            rc=graphLLM.Run(10);
            if(rc!=ZtaStatusOk && rc!=ZtaStatusPending)
               return 1;
         }
      }
      if(vlmBusy) {
         if(graphVLM.IsRunning()) {
            rc=graphVLM.Run(40);
            if(rc!=ZtaStatusOk && rc!=ZtaStatusPending)
               return 1;
         } else {
            // Keep the output tensor alive when releasing the encoder workspace.
            nodeVisionEncoder.Reset();
            vlmBusy=false;
            if(nodeLLM.SystemPrompt(SYSTEM_PROMPT)!=ZtaStatusOk)
               return 1;
            // The decoder processes these embeddings with the next question.
            if(nodeLLM.VisionPrompt(&tensorLLM[1])!=ZtaStatusOk)
               return 1;
            chatbotUI.ShowMessage("Ask something about the image");
         }
      }
      if(llmBusy) {
         if(graphLLM.IsRunning()) {
            rc=graphLLM.Run(40);
            if(rc!=ZtaStatusOk && rc!=ZtaStatusPending)
               return 1;
         }
         // SetConsoleOutput already streams the answer to the terminal.
         if(!nodeLLM.m_output.empty())
            nodeLLM.m_output.clear();
         if(!graphLLM.IsRunning()) {
            // Clear rewinds the KV cache to the system and image prefix.
            // Follow-up questions reuse the image without running the encoder.
            nodeLLM.Clear();
            llmBusy=false;
            printf("\n");
         }
      }
      if(!llmBusy && !vlmBusy)
         chatbotUI.SwitchToUser();
   }
}

int main(int argc,char **argv) {
   if(argc>3 || (argc>1 && strcmp(argv[1],"--help")==0)) {
      printf("Usage: vlm [model-directory [photo.bmp]]\n");
      return argc>3 ? 2 : 0;
   }
   const char *modelDir=argc>1 ? argv[1] : "../../apps/llm/models/generated_pc";
   const char *imageFile=argc>2 ? argv[2] : "../../fs/photo.bmp";
   try {
      int rc=chatbot(modelDir,imageFile);
      if(rc)
         fprintf(stderr,"Chatbot initialization or execution failed.\n");
      return rc;
   } catch(const std::exception& error) {
      fprintf(stderr,"VLM error: %s\n",error.what());
      return 1;
   }
}
