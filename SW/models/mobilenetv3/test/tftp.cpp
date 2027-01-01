// SPDX-License-Identifier: Apache-2.0
// Host regression for the production ZUF reader and board TFTP client.
// Only the device calls are replaced. Feed replies through EthernetLite
// so an incorrect filename, block negotiation or short header read fails.
// No sockets, board, SDL window or embedded file table are involved.
#include "base/net.h"
#include "base/zuf.h"
#include "hal/hal.h"
#include <algorithm>
// Keep the regression checks active with a release host compiler.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

namespace {
constexpr int IP=14, UDP=IP+20, TFTP=UDP+8;
constexpr uint8_t server[]={10,10,10,10}, board[]={10,10,10,99};
std::vector<uint8_t> model, reply;
unsigned blockSize, requests, prefixStops, completions, block;

unsigned get16(const uint8_t *p) { return p[0]*256u+p[1]; }
void put16(int i, unsigned n) {
    reply[i]=uint8_t(n>>8);
    reply[i+1]=uint8_t(n);
}

// The client polls for one reply after each send. The first request
// probes the ZUF header and aborts inside DATA(1). The second restarts
// at block 1 and acknowledges the short final block.
void dataBlock() {
    const size_t offset=size_t(block)*blockSize;
    assert(offset<=model.size());
    const size_t count=std::min<size_t>(blockSize,model.size()-offset);
    put16(TFTP,3);
    put16(TFTP+2,++block);
    reply.insert(reply.end(),model.begin()+offset,model.begin()+offset+count);
}
}

uint32_t TimeGet() {
    static uint32_t tick=0;
    return ++tick;
}
ZtaStatus EthernetLiteInit(uint8_t *) { return ZtaStatusOk; }

int EthernetLiteSend(uint8_t *p,int len) {
    assert(reply.empty() && len>=42);
    if(get16(p+12)==0x0806) {
        assert(get16(p+20)==1 && !memcmp(p+38,server,4));
        reply.assign(p,p+42);
        put16(20,2);
        memcpy(&reply[28],server,4);
        return len;
    }
    assert(len>=TFTP+4 && get16(p+12)==0x0800);
    assert(!memcmp(p+IP+12,board,4) && !memcmp(p+IP+16,server,4));
    const unsigned op=get16(p+TFTP);
    if(op==5) {
        assert(get16(p+TFTP+2)==3 && block==1);
        ++prefixStops;
        return len;
    }
    if(op==4) {
        assert(get16(p+TFTP+2)==block);
        if(size_t(block)*blockSize>model.size()) {
            ++completions;
            return len;
        }
    } else {
        assert(op==1 && get16(p+UDP+2)==69);
        static const char rrq[]="MOBILENETV3.ZUF\0octet\0blksize\0" "1468";
        assert(len==TFTP+2+int(sizeof(rrq)) && !memcmp(p+TFTP+2,rrq,sizeof(rrq)));
        ++requests;
        block=0;
    }
    // Supply the fields consumed by net.cpp. The simulated peer uses
    // a fresh transfer port, as required after the request to port 69.
    reply.assign(p,p+TFTP);
    memcpy(&reply[IP+12],server,4);
    memcpy(&reply[IP+16],board,4);
    put16(UDP+2,get16(p+UDP));
    put16(UDP,50000+requests);
    if(op==1 && model.empty()) {
        const char missing[]="\0\5\0\1File not found";
        reply.insert(reply.end(),missing,missing+sizeof(missing));
    } else if(op==1 && blockSize==1468) {
        const char oack[]="\0\6blksize\0" "1468";
        reply.insert(reply.end(),oack,oack+sizeof(oack));
    } else {
        reply.resize(TFTP+4);
        dataBlock();
    }
    put16(IP+2,reply.size()-IP);
    put16(UDP+4,reply.size()-UDP);
    return len;
}

int EthernetLiteReceive(uint8_t *p,int len) {
    assert(!reply.empty() && int(reply.size())<=len);
    int count=int(reply.size());
    memcpy(p,reply.data(),count);
    reply.clear();
    return count;
}

int main(int argc,char **argv) {
    assert(argc==2);
    NetInit(0x0a0a0a63);
    ZUF zuf;
    auto load=[&]() {
        return zuf.Open("MOBILENETV3","MobileNetV3","classification",8*1024*1024);
    };

    // Re-enter the view after a missing file and after a short download.
    // Neither failure may leave a shared model that shadows the next RRQ.
    blockSize=1468;
    puts("Expect a header read error when the server has no model");
    assert(load()==ZtaStatusFail && requests==1 && reply.empty());
    std::ifstream file(argv[1],std::ios::binary);
    model.assign(std::istreambuf_iterator<char>(file),{});
    assert(model.size()>4096);
    const uint8_t eof=model.back();
    model.pop_back();
    puts("Expect an incomplete file error for a truncated transfer");
    assert(load()==ZtaStatusFail && requests==3 && reply.empty());
    assert(prefixStops==1 && completions==1);
    model.push_back(eof);

    for(unsigned size : {512u,1468u}) {
        blockSize=size;
        requests=prefixStops=completions=0;
        assert(load()==ZtaStatusOk);
        assert(requests==2 && prefixStops==1 && completions==1 && reply.empty());
        // The aligned parameter blob is the last record before EOF.
        uint8_t *weights;
        uint32_t bytes;
        assert(zuf.ReadArrayU8("graph.parameters",bytes,&weights));
        assert(bytes>0 && bytes<model.size() && !(uintptr_t(weights)&4095));
        assert(!memcmp(weights,model.data()+model.size()-1-bytes,bytes));
        printf("PASS MOBILENETV3.ZUF with %u-byte TFTP blocks\n",size);
    }
}
