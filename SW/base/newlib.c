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
#include <stdint.h>
#include <stdbool.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include "../src/soc.h"
// Standalone tests embed only the files listed by the selected modules.
#ifdef TEST_KERNEL
#define ZTA_BUILTIN_FILES
#include "test_files.h"
#elif !defined(ZTA_STANDALONE_PROBE) && !defined(SIMULATION)
#define ZTA_BUILTIN_FILES
#include "builtin_files.h"
#include "../fs/gen/alphabet2.c"
#ifdef ZTA_YOLO_DEMO
// Link the original packed ZUF once, like the standalone test fixtures.
// Its graph.parameters offset is page aligned relative to the start of
// the file. Align the file too so PCORE DMA can use those weights in place.
extern const uint8_t y10n[], y10n_end[];
__asm__(".pushsection .rodata.y10n, \"a\"\n"
        ".balign 4096\n"
        "y10n:\n"
        ".incbin \"fs/Y10N.ZUF\"\n"
        "y10n_end:\n"
        ".size y10n, y10n_end-y10n\n"
        ".popsection\n");
#endif
#include "../fs/gen/photo.c"
#if !defined(SIMULATION) && !defined(TEST_KERNEL)
#include "../thirdparty/FatFs/ff.h"
#endif
#endif

// This file implements functions required by newlib
// Functions implement filesystem calls, task management and memory management

#define FP_FIRST    (STDERR_FILENO+1)

#define FP_MAX_NUM  16

extern void _heap_start();

extern void _heap_end();

static unsigned int heap=(unsigned int)_heap_start;

#ifdef ZTA_BUILTIN_FILES
#if !defined(SIMULATION) && !defined(TEST_KERNEL)
static bool usd_is_init=false;

static FATFS FatFs;
#endif

// List of files opened

static struct {
   bool status;
   int len;
   int curr;
#if !defined(SIMULATION) && !defined(TEST_KERNEL)
   FIL fp;
#endif
   const uint8_t *body;
} files[FP_MAX_NUM];
#endif

int _kill(int pid, int sig) {
    errno = EINVAL;
    return -1;
}

int _getpid(void) {
    return 1;
}

// Is file console output

int _isatty(int file) {
    return (file == STDOUT_FILENO || file == STDERR_FILENO);
}

void _exit(int code) {
#ifdef TEST_KERNEL
    extern void test_fail(int, int, int);
    test_fail(-3, 0, code);
#elif defined(ZTA_STANDALONE_PROBE)
    // Surface fatal runtime errors (for example, a reference assertion).
    extern void kernel_failed(void) __attribute__((weak));
    if (code) {
        LedSetState(0xf);
        if (kernel_failed) kernel_failed();
    }
#endif
    for(;;) {}
}

// Allocate memory block from heap

void *_sbrk (int nbytes) {
   void *p;
   p=(void *)heap;
   heap += nbytes;
   if(heap >= (unsigned int)_heap_end)
      _exit(-1);
   return p;
}

// Return amount of heap that get used

unsigned int heap_usage() {
    return (unsigned int)heap-(unsigned int)_heap_start;
}

unsigned int heap_avail() {
    return (unsigned int)_heap_end-(unsigned int)heap;
}

#if defined(ZTA_BUILTIN_FILES) && !defined(TEST_KERNEL)
// Keep a single lookup for stdio and readers that can use a direct view.
const uint8_t *ztaBuiltinFile(const char *name, size_t *bytes) {
   if(strcmp(name,"alphabet2.bmp")==0) {
      *bytes=sizeof(alphabet2);
      return alphabet2;
   }
#ifdef ZTA_YOLO_DEMO
   if(strcmp(name,"Y10N.ZUF")==0) {
      *bytes=(uintptr_t)y10n_end-(uintptr_t)y10n;
      return y10n;
   }
#endif
   if(strcmp(name,"photo.bmp")==0) {
      *bytes=sizeof(photo);
      return photo;
   }
   *bytes=0;
   return NULL;
}
#endif

// Open a file

int _open(const char *name, int flags, int mode) {
#ifndef ZTA_BUILTIN_FILES
   errno = ENOSYS;
   return -1;
#else
   int i;
#if !defined(SIMULATION) && !defined(TEST_KERNEL)
   FILINFO finfo;
#endif
   for(i=0;i < FP_MAX_NUM;i++) {
      if(!files[i].status)
         break;
   }
   if(i >= FP_MAX_NUM) {
      errno = ENOENT;
      return -1;
   }
#ifdef TEST_KERNEL
   for(int j=0;test_files[j].name;j++) {
      if(strcmp(name,test_files[j].name)==0) {
         files[i].status=true;
         files[i].curr=0;
         files[i].len=test_files[j].len;
         files[i].body=test_files[j].data;
         return i+FP_FIRST;
      }
   }
   errno=ENOENT;
   return -1;
#else
   size_t bytes;
   const uint8_t *data=ztaBuiltinFile(name,&bytes);
   if(data) {
      files[i].status=true;
      files[i].curr=0;
      files[i].len=bytes;
      files[i].body=data;
   } else {
#ifdef SIMULATION
      errno = ENOENT;
      return -1;
#else
      if(!usd_is_init) {
         if(f_mount(&FatFs, "", 0) != FR_OK) {
            errno = ENOENT;
            return -1;            
         }
         usd_is_init = true;
      }
      if(f_open(&files[i].fp,name,FA_READ)==FR_OK) {
         f_stat (name,&finfo); 
         files[i].status=true;
         files[i].curr=0;
         files[i].len=finfo.fsize;
         files[i].body=0; // body=0 means this is not a RAM based file      
      } else {
         errno = ENOENT;
         return -1;
      }
#endif
   }
   return i+FP_FIRST;
#endif
#endif
}

// Close a file

int _close(int file) {
#ifndef ZTA_BUILTIN_FILES
   errno = ENOSYS;
   return -1;
#else
   file -= FP_FIRST;
   if((file < 0 || file >= FP_MAX_NUM) || !files[file].status) {
      errno = EBADF;
      return -1;
   }
   files[file].status=false;
#if !defined(SIMULATION) && !defined(TEST_KERNEL)
   if(files[file].body==0) {
      f_close(&files[file].fp);
   }
#endif
   return 0;
#endif
}

// Read from an opened file

#ifndef ZTA_BUILTIN_FILES

ssize_t _read(int file, void *ptr, size_t len) {
   errno = ENOSYS;
   return -1;
}
int _fstat(int file, struct stat *st) {
   errno = ENOSYS;
   return -1;
}
ssize_t _write(int fd, const void *ptr, size_t len) {
   errno = ENOSYS;
   return -1;
}
off_t _lseek(int file, off_t ptr, int dir) {
   errno = ENOSYS;
   return -1;
}

#else

ssize_t _read(int file, void *ptr, size_t len) {
   int remain;
   file -= FP_FIRST;
   if((file < 0 || file >= FP_MAX_NUM) || !files[file].status) {
      errno = EBADF;
      return -1;
   }
   remain=files[file].len-files[file].curr;
   if(len > remain)
      len=remain;
   if(files[file].body)
      memcpy(ptr,files[file].body+files[file].curr,len);
#if !defined(SIMULATION) && !defined(TEST_KERNEL)
   else {
      UINT len2;
      f_read(&files[file].fp,ptr,len,&len2);
   }
#endif
   files[file].curr += len;
   return len;
}

// Get statistics about the file such as its length

int _fstat(int file, struct stat *st) {
   file -= FP_FIRST;
   if((file < 0 || file >= FP_MAX_NUM) || !files[file].status) {
      errno = EBADF;
      return -1;
   }
   memset(st,0,sizeof(struct stat));
   st->st_size=files[file].len;
   return 0;
}

// Write to a file
// Not implemented

ssize_t _write(int fd, const void *ptr, size_t len) {
#if defined(SIMULATION) && !defined(ZTA_VERILATOR)
   // UART is unavailable. A zero-space polling loop would never finish.
   errno = ENOSYS;
   return -1;
#else
   if(fd == STDOUT_FILENO || fd == STDERR_FILENO) {
      // The standalone runner writes test names and results directly to UART.
#ifndef TEST_KERNEL
      int i;
      char *p;
      for(i=0,p=(char *)ptr;i < len;i++,p++) {
         while(UartWriteAvailable()==0);
         UartWrite(*p);
      }
#endif
      return len;
   }
   else {
      errno = ENOSYS;
      return -1;
   }
#endif
}

// Position a read cursor of an opened file

off_t _lseek(int file, off_t ptr, int dir) {
   file -= FP_FIRST;
   if((file < 0 || file >= FP_MAX_NUM) || !files[file].status) {
      errno = EBADF;
      return -1;
   }
   if(dir==SEEK_SET)
      files[file].curr=ptr;
   else if(dir==SEEK_CUR)
      files[file].curr+=ptr;
   else
      files[file].curr=files[file].len;
   if(files[file].curr>files[file].len)
      files[file].curr=files[file].len;
#if !defined(SIMULATION) && !defined(TEST_KERNEL)
   if(files[file].body==0)
      f_lseek(&files[file].fp,files[file].curr);
#endif
   return files[file].curr;
}
#endif
