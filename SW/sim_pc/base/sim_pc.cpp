// Host services shared by PC applications. The graph scheduler calls the
// usual board APIs. Each application links its own synchronous CPU kernels.
#include "sim_pc.h"
#include <stddef.h>
#include "../../base/ztalib.h"
#include "../../base/net.h"
#include <cassert>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <new>

namespace {
using Clock = std::chrono::steady_clock;
using Ticks = std::chrono::duration<int64_t,std::ratio<1,120000000>>;
const auto startTime = Clock::now();
}

uint32_t TimeGet(void) {
   return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-startTime).count());
}

uint32_t Time2Get(void) {
   return uint32_t(std::chrono::duration_cast<Ticks>(Clock::now()-startTime).count());
}

// TENSOR owns the allocation. Keep a native pointer throughout its lifetime.
// Allocation failure propagates to the application's error handler.
ZTA_SHARED_MEM ztaAllocSharedMem(int size) {
   void *buf=std::malloc(size);
   if(!buf)
      throw std::bad_alloc();
   return buf;
}

void ztaFreeSharedMem(ZTA_SHARED_MEM buf) {
   std::free(buf);
}

// Every reference kernel finishes before returning. There is no separate
// device memory, data cache flush or outstanding hardware job to wait for.
void FLUSH_DATA_CACHE(void) {}
void ztaJobDone(unsigned int) {}
bool ztaIsJobQueueDone(int) { return true; }

uint32_t ztaGetNextJobId(int queue) {
   // JOB_QUEUE reads the top byte. The low 24 bits count jobs per queue.
   static uint32_t next[MAX_JOB_QUEUE]={};
   assert(queue>=0 && queue<MAX_JOB_QUEUE);
   return (uint32_t(queue)<<24) | (next[queue]++ & 0xffffff);
}

// The PC uses a local path and ignores the server address and progress flag.
// Start at byte zero on every request, including the initial header read.
// Returning the actual byte count lets callers detect a truncated file.
size_t NetTftpDownload(uint32_t,char *fileName,uint8_t *buf,size_t bufSize,bool) {
   std::ifstream file(fileName,std::ios::binary);
   if(!file)
      return 0;
   file.read(reinterpret_cast<char *>(buf),bufSize);
   return size_t(file.gcount());
}
