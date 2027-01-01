#ifndef _TARGET_APPS_GDI_GDI_H_
#define _TARGET_APPS_GDI_GDI_H_

#include <stdlib.h>
#include <string.h>
#include <vector>
#include "../../src/soc.h"
#include "../../base/zta.h"
#include "../../base/util.h"
#include "../../base/tensor.h"

extern bool GdiInit(); 

extern uint8_t *GdiFont;

#define ALPHABET_DIM 16

// Keep alphabet2.bmp indexing identical for the CPU and DMA paths.
// The atlas skips one entry in the seventh row and has eight rows.
inline uint8_t *GdiGlyph(unsigned char ch) {
    int idx=ch?ch-1:0;
    if(idx>=6*16) idx++;
    if(idx>=8*16) idx=0;
    return GdiFont+3*((idx/16)*16*256+(idx%16)*16);
}

#ifdef ZTA_FPGA
void GdiTextStrip(const char *str,int len,uint8_t *dst,int queue);
#endif

// Omit the queue for the portable CPU path. Only use DMA on a raw
// back canvas once all accelerator readers of the image have drained.
inline void GdiDrawText(const char *str,int r,int c,int queue=-1) {
    uint8_t *screen=DisplayGetBuffer();
    int i,j;
    uint8_t *s,*d;
    int len,len2;

    if(r<0) r=0;
    if((r+ALPHABET_DIM) >= WEBCAM_HEIGHT)
        return;
    if(c<0) c=0;
    len=strlen(str);
    len2=((WEBCAM_WIDTH-c) >> 4);
    len=(len<len2)?len:len2;
#ifdef ZTA_FPGA
    if(queue>=0 && len>0) {
        GdiTextStrip(str,len,screen+3*(r*WEBCAM_WIDTH+c),queue);
        return;
    }
#endif
    for(j=0;j < len;j++) {
        s=GdiGlyph((unsigned char)*str++);
        d=&screen[3*(r*WEBCAM_WIDTH+c)];
        for(i=0;i < ALPHABET_DIM;i++) {
            memcpy(d,s,ALPHABET_DIM*3);
            s += (ALPHABET_DIM<<4)*3;
            d += WEBCAM_WIDTH*3;
        }
        c+=ALPHABET_DIM;
    }
}

// Draw rectangle

inline void GdiDrawRectangle(int r1,int c1,int r2,int c2) {
    int r,c;
    uint8_t *p;
    uint8_t *screen=DisplayGetBuffer();

    // Top line
    if(r1<0) r1=0;
    if(r1 >= (WEBCAM_HEIGHT-1)) r1=WEBCAM_HEIGHT-2;
    if(c1<0) c1=0;
    if(c1 >= (WEBCAM_WIDTH-1)) c1=WEBCAM_WIDTH-2;
    if(r2<0) r2=0;
    if(r2 >= (WEBCAM_HEIGHT-1)) r2=WEBCAM_HEIGHT-2;
    if(c2<0) c2=0;
    if(c2 >= (WEBCAM_WIDTH-1)) c2=WEBCAM_WIDTH-2;

    // top line
    for(c=c1,p=&screen[3*(r1*WEBCAM_WIDTH+c1)];c <= c2;c++,p+=3) {
        p[0]=0xff;
        p[1]=0;
        p[2]=0;
    }
    // Left line
    for(r=r1,p=&screen[3*(r1*WEBCAM_WIDTH+c1)];r <= r2;r++,p+=(WEBCAM_WIDTH*3)) {
        p[0]=0xff;
        p[1]=0;
        p[2]=0;
    }
    // Right line
    for(r=r1,p=&screen[3*(r1*WEBCAM_WIDTH+c2)];r <= r2;r++,p+=(WEBCAM_WIDTH*3)) {
        p[0]=0xff;
        p[1]=0;
        p[2]=0;
    }
    // Bottom line
    for(c=c1,p=&screen[3*(r2*WEBCAM_WIDTH+c1)];c <= c2;c++,p+=3) {
        p[0]=0xff;
        p[1]=0;
        p[2]=0;
    }
}

// Draw a point

inline void GdiDrawPoint(int r,int c) {
    // Harris can return points on the last row or column. Clip the
    // 2x2 marker so it cannot wrap to the next row or leave the canvas.
    uint8_t *screen=DisplayGetBuffer();
    for(int y=r;y<=r+1 && y<DISPLAY_HEIGHT;y++) {
        for(int x=c;x<=c+1 && x<DISPLAY_WIDTH;x++) {
            if(x<0 || y<0)
                continue;
            uint8_t *pixel=screen+3*(y*DISPLAY_WIDTH+x);
            pixel[0]=0xff;
            pixel[1]=pixel[2]=0;
        }
    }
}

#endif
