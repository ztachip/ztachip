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
#include "soc.h"
#include "../base/zta.h"
#include "../base/util.h"

#define NUM_CAMERA_CAPTURE  4

#define NUM_VIDEO_FRAME     2

static void *buffer_vga[NUM_VIDEO_FRAME];

static void *buffer_camera[NUM_CAMERA_CAPTURE];

static void *curr_camera_capture=0;

static int curr_video=0;

extern unsigned int *vgabuf;

static int camera_last_read=0;

uint8_t *DisplayCanvas=0;


//----------------------------
// Initialize VGA display driver
// The driver configures the Xilinx's VDMA IP
//-----------------------------

ZtaStatus DisplayInit(int w,int h) {
   int r,sz;
   static bool init=false;
   if(init)
      return ZtaStatusOk;
   if(w!=DISPLAY_WIDTH || h!=DISPLAY_HEIGHT)
      return ZtaStatusFail;
   sz=DISPLAY_WIDTH*3*(DISPLAY_HEIGHT+2);
   // Configure VGA display output stream
   for(r=0;r < NUM_VIDEO_FRAME;r++) {
      buffer_vga[r]=malloc(sz);
      memset(buffer_vga[r],0,sz);
      APB[APB_VIDEO_BUFFER+r]=(unsigned int)buffer_vga[r];
   }
   APB[APB_VIDEO_ENABLE]=1;
   DisplayCanvas=(uint8_t *)buffer_vga[curr_video];
   init=true;
   return ZtaStatusOk;
}

//---------------------------------
// Make the current working display buffer returned from DisplayGetBuffer()
// to be the active screen display buffer
//-----------------------------------

ZtaStatus DisplayUpdateBuffer() {
   APB[APB_VIDEO_BUFFER]=(uint32_t)buffer_vga[curr_video];
   curr_video++;
   if(curr_video >= NUM_VIDEO_FRAME)
      curr_video=0;
   DisplayCanvas=(uint8_t *)buffer_vga[curr_video];
   return ZtaStatusOk;
}

//------------------------------------
// Initialize the camera driver
// The driver configures the Xilinx's VDMA IP core
//------------------------------------

ZtaStatus CameraInit(int w,int h) {
   int r;
   static bool init=false;
   if(init)
      return ZtaStatusOk;
   if(w!=WEBCAM_WIDTH || h!=WEBCAM_HEIGHT)
      return ZtaStatusFail;
   curr_camera_capture=malloc(WEBCAM_WIDTH*3*(WEBCAM_HEIGHT+2));
   // Configure camera input stream
   for(r=0;r < NUM_CAMERA_CAPTURE;r++) {
      buffer_camera[r]=malloc(WEBCAM_WIDTH*3*(WEBCAM_HEIGHT+2));
      APB[APB_CAMERA_BUFFER+r]=(unsigned int)buffer_camera[r];
   }
   APB[APB_CAMERA_ENABLE]=1;
   init=true;
   return ZtaStatusOk;
}

// No DMA address changes here. CameraCaptureReady already exchanged
// the completed slot in the four-buffer input ring for a spare. The
// back canvas is also detached from the currently presented buffer.
// Both pools allocate RGB24 with the same two extra scan lines. The
// old back canvas becomes the spare returned to the camera ring on
// the NEXT ready event. Never put the active display address there.
// As with DisplayUpdateBuffer, call this from the single video owner.
uint8_t *DisplayTakeCapture() {
   static_assert(DISPLAY_WIDTH==WEBCAM_WIDTH && DISPLAY_HEIGHT==WEBCAM_HEIGHT,
                 "direct camera display requires matching geometry");
   void *spare=buffer_vga[curr_video];
   buffer_vga[curr_video]=curr_camera_capture;
   curr_camera_capture=spare;
   DisplayCanvas=(uint8_t *)buffer_vga[curr_video];
   return DisplayCanvas;
}

// Check if capture from camera is ready

bool CameraCaptureReady() {
   int next_read,curr_read;
   unsigned int vv;
   void *temp;

   next_read=APB[APB_CAMERA_CURR_FRAME];
   if(next_read != camera_last_read) {
      camera_last_read=next_read;
      curr_read=(camera_last_read==0)?(NUM_CAMERA_CAPTURE-1):camera_last_read-1;
      // Swap current camera buffer for the current capture buffer
      temp=buffer_camera[curr_read];
      buffer_camera[curr_read]=curr_camera_capture;
      curr_camera_capture=temp;
      APB[APB_CAMERA_BUFFER+curr_read]=(unsigned int)buffer_camera[curr_read];
      return true;
   }
   else
      return false;
}

//---------------------------------------
// Get latest camera capture if available
//---------------------------------------

uint8_t *CameraGetCapture() {
   return (uint8_t *)curr_camera_capture;
}

//----------------------------------------
// Set LED state (on/off)
//----------------------------------------

void LedSetState(uint32_t ledState) {
   APB[APB_LED]=ledState;
}

//-----------------------------------------
// Get push button current state
//-----------------------------------------

uint32_t PushButtonGetState() {
   return APB[APB_PB];
}

//-----------------------------------------
// Read UART characters
//-----------------------------------------

uint8_t UartRead() {
   return (uint8_t)APB[APB_UART_READ];
}

//-------------------------------------------
// Write UART character
//---------------------------------------------

void UartWrite(uint8_t ch) {
   APB[APB_UART_WRITE]=(uint32_t)ch;
}

//-----------------------------------------------
// Return number of available UART characters for
// reading
//-----------------------------------------------

int UartReadAvailable() {
   return (int)APB[APB_UART_READ_AVAIL];
}

//-----------------------------------------------
// Return number of spaces available for UART
// transmission FIFO
//-----------------------------------------------

int UartWriteAvailable() {
   return (int)APB[APB_UART_WRITE_AVAIL];
}


//---------------------------------------------------------
// Initialize Ethernet driver
//---------------------------------------------------------

ZtaStatus EthernetLiteInit(uint8_t macAddr[6]) {
   // Always hardcoded for now
   macAddr[0] = 0x00;
   macAddr[1] = 0x00;
   macAddr[2] = 0x5E;
   macAddr[3] = 0x00;
   macAddr[4] = 0xFA;
   macAddr[5] = 0xCE;
   return ZtaStatusOk;
}

//--------------------------------------------------------------
// Simple Ethernet Driver based on Xilinx EthernetLite IP
// Primarily used to download files (such as LLM model) 
// with TFTP 
// This function is blocked until the Ethernet packet can be sent
//--------------------------------------------------------------

int EthernetLiteSend(uint8_t *pkt,int pktLen)
{
   int cnt;
   uint32_t start;
   static int nextBuf=0;
   
   start=TimeGet();
   cnt = (pktLen+3)/4;

   if(nextBuf==0) {
      while(APB[APB_ETH_TXPINGCTRL] & 0x1) {
         while((int)TimeGet()-(int)start > 5000)
            return 0;
      }
      for(int i=0;i < cnt;i++,pkt+=4) {
         APB[APB_ETH_TXPINGBUF+i] = *((uint32_t*)pkt);
      }
      APB[APB_ETH_TXPINGLEN] = pktLen;
      APB[APB_ETH_TXPINGCTRL] = 1;
      nextBuf = 1;
   } else { 
      while(APB[APB_ETH_TXPONGCTRL] & 0x1) {
         while((int)TimeGet()-(int)start > 5000)
            return 0;
      }
      for(int i=0;i < cnt;i++,pkt+=4) {
         APB[APB_ETH_TXPONGBUF+i] = *((uint32_t*)pkt);
      }
      APB[APB_ETH_TXPONGLEN] = pktLen;
      APB[APB_ETH_TXPONGCTRL] = 1;
      nextBuf = 1;
   }
   return pktLen;
}

//-------------------------------------------------------
// Simple Ethernet Driver based on Xilinx EthernetLite IP
// Primarily used to download files (such as LLM model) 
// with TFTP 
// This function is blocked until an Ethernet packet is 
// received
//-------------------------------------------------------

int EthernetLiteReceive(uint8_t *pkt,int pktLen)
{
   static int nextBuf=0;
   int cnt=pktLen/4; 

   if(nextBuf==0 && APB[APB_ETH_RXPINGCTRL] & 0x1)
   {
      for(int i=0;i < cnt;i++,pkt+=4) {
         *((uint32_t*)pkt) = APB[APB_ETH_RXPINGBUF+i];
      }
      APB[APB_ETH_RXPINGCTRL] = 0;
      nextBuf=1;
      return cnt*4;
   }
   if(nextBuf==1 && APB[APB_ETH_RXPONGCTRL] & 0x1)
   {
      for(int i=0;i < cnt;i++,pkt+=4) {
         *((uint32_t*)pkt) = APB[APB_ETH_RXPONGBUF+i];
      }
      APB[APB_ETH_RXPONGCTRL] = 0;
      nextBuf=0;
      return cnt*4;
   }
   return 0;
}



