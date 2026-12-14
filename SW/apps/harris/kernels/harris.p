#include "../../../base/zta.h"
#include "harris.h"

// Harris workers for harris.m. Thread tid writes one of 16 positions.
// A vector lane tracks that position in a separate 4x4 tile. Each 6x6
// input includes the one-pixel border required by the 3x3 windows.

_share vint16 harris::inbuf[HARRIS_MAX_INBUF];
_share vint16 harris::x_gradient[HARRIS_MAX_OUTBUF];
_share vint16 harris::y_gradient[HARRIS_MAX_OUTBUF];
_share int16 harris::k_x[TILE_MAX_KZ][TILE_MAX_KZ];
_share int16 harris::k_y[TILE_MAX_KZ][TILE_MAX_KZ];
vint16 *harris::in_p;
vint16 *harris::x_gradient_p;
vint16 *harris::y_gradient_p;
int harris::pad;
vint32 harris::_A;
vint32 harris::_B;

// Map tid to a window origin with pitch six and to outputs with pitch four.
_kernel_ void harris::init() {
   int i,j;
   i=tid;
   j=(i&3)+(i>>2)*(TILE_DX_DIM+TILE_MAX_KZ-1);
   in_p=&inbuf[j];
   x_gradient_p=&x_gradient[i];
   y_gradient_p=&y_gradient[i];
   pad = (TILE_DX_DIM-1);
   // Shared Sobel coefficients for the two spatial derivatives.
   k_x[0][0]=-1;
   k_x[0][1]=0;
   k_x[0][2]=1;
   k_x[1][0]=-2;
   k_x[1][1]=0;
   k_x[1][2]=2;
   k_x[2][0]=-1;
   k_x[2][1]=0;
   k_x[2][2]=1;
   k_y[0][0]=-1;
   k_y[0][1]=-2;
   k_y[0][2]=-1;
   k_y[1][0]=0;
   k_y[1][1]=0;
   k_y[1][2]=0;
   k_y[2][0]=1;
   k_y[2][1]=2;
   k_y[2][2]=1;
}

// Accumulate both derivatives in one traversal, then store signed values.
_kernel_ void harris::calc_gradient() {
   int x,y;
   vint16 max,min;
   vint16 *p2;

   p2=in_p;


   _A=0;
   _B=0;
#pragma unroll
   for(y=0;y < TILE_MAX_KZ;y++) {
#pragma unroll
      for(x=0;x < TILE_MAX_KZ;x++) {
         _A += p2[0]*k_x[y][x];
         _B += p2[0]*k_y[y][x];
         p2++;
      }
      p2 += pad;
   }
   x_gradient_p[0]=_A>>0;
   y_gradient_p[0]=_B>>0;
}

// Pass 1. Compute a nonnegative Harris response per pixel.

_share vint16 harris1::x_gradient[HARRIS_MAX_INBUF];
_share vint16 harris1::y_gradient[HARRIS_MAX_INBUF];
_share vint16 harris1::score[TILE_DX_DIM*TILE_DY_DIM];
vint16 *harris1::x_gradient_p;
vint16 *harris1::y_gradient_p;
int harris1::pad;
vint32 harris1::_XX;
vint32 harris1::_YY;
vint32 harris1::_XY;
vint32 harris1::_SUM;

// Use the same window origin and row skip for both gradient planes.
_kernel_ void harris1::init() {
   int i,j;
   i=tid;
   j=(i&3)+(i>>2)*(TILE_DX_DIM+TILE_MAX_KZ-1);
   x_gradient_p=&x_gradient[j];
   y_gradient_p=&y_gradient[j];
   pad = (TILE_DX_DIM-1);
}

// Sum gx*gx, gy*gy and gx*gy over 3x3. Divide each sum by 2^11 with
// rounding before computing trace^2/16 - det. Divide this value by
// 2^11 with rounding, then negate and clip negative scores to zero.

_kernel_ void harris1::calc() {
   int i;
   int x,y;
   vint16 xx,yy,xy;
   vint16 sum;
   vint16 *x_p,*y_p;

   x_p=x_gradient_p;
   y_p=y_gradient_p;


   _XX=0;
   _YY=0;
   _XY=0;
#pragma unroll
   for(y=0;y < TILE_MAX_KZ;y++) {
#pragma unroll
      for(x=0;x < TILE_MAX_KZ;x++) {
         _XX += x_p[0]*x_p[0];
         _YY += y_p[0]*y_p[0];
         _XY += x_p[0]*y_p[0];
         x_p++;
         y_p++;
      }
      x_p += pad;
      y_p += pad;
   }

   _XX=_XX>>10;
   _XX+=1;
   xx=_XX>>1;

   _YY=_YY>>10;
   _YY+=1;
   yy=_YY>>1;

   _XY=_XY>>10;
   _XY+=1;
   xy=_XY>>1;
   
   // Form trace squared as (xx + yy)^2.
   _SUM=xx*yy;
   _SUM=(_SUM<<1);
   _SUM += xx*xx;
   _SUM += yy*yy;

   // Apply the Harris coefficient 1/16 to the squared trace.
   _SUM = _SUM >> 4;
         
   _SUM -= xx*yy;
   _SUM += xy*xy;

   _SUM = _SUM>>10;
   _SUM += 1;
   sum = _SUM >> 1;

   i=tid;
   score[i]=0-sum;
   _VMASK=LT(score[i],0);
   score[i]=0;
   _VMASK=-1;
}

// Pass 2. Local non-maximum suppression on the score plane.

_share vint16 harris2::score[HARRIS_MAX_INBUF];
_share vint16 harris2::output[TILE_DX_DIM*TILE_DY_DIM];
vint16 *harris2::score_p;
vint16 *harris2::output_p;
int harris2::pad;

// Map each 3x3 score window to the corresponding packed output.
_kernel_ void harris2::init() {
   int i,j;
   i=tid;
   j=(i&3)+(i>>2)*(TILE_DX_DIM+TILE_MAX_KZ-1);
   score_p=&score[j];
   output_p=&output[i];
   pad = (TILE_DX_DIM-1);
}

// Set a lane's mask bit if any neighbor exceeds its center. The strict
// comparison preserves equal maxima, including adjacent tied scores.
_kernel_ void harris2::calc() {
   int x,y;
   vint16 *p2;
   vint16 v;
   int c;

   p2=score_p;

   // The center of a 3x3 window in a six-column input is at offset 7.

   v=p2[7];
   c=0;
#pragma unroll
   for(y=0;y < TILE_MAX_KZ;y++) {
#pragma unroll
      for(x=0;x < TILE_MAX_KZ;x++) {
         c=c | GT(p2[0],v);
         p2++;
      }
      p2 += pad;
   }
   output_p[0]=v;
   _VMASK=c;
   output_p[0]=0;
   _VMASK=-1;
}




