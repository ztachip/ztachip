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

// This file implements ZUF file format

#include "zuf.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "util.h"
#include "net.h"
#ifdef ZTA_EMBEDDED_MODELS
#include "builtin_files.h"
#endif

#define BYTE_ALIGNMENT 16 // Tensor begins at byte alignment address
 
// The graph creates and closes its nodes on the application thread. Multiple
// nodes can use the same immutable model (e.g. SmolVLM2 vision and text).
// Retain a single aligned transfer only while at least one node has it open.
struct ZUF::Download {
    Download *next;
    uint8_t *data;
    uint32_t length, users;
    char id[64];
};
ZUF::Download *ZUF::downloads = nullptr;


ZUF::ZUF() {
    m_fp = 0;
    m_top = 0;
    m_download = nullptr;
    m_length = 0;
}

// Destructor

ZUF::~ZUF() {
    Close();
}

// Open and create a ZUF file

static bool validIdentity(const char *value) {
    if(!value || !*value || strlen(value)>63) return false;
    bool visible=false;
    for(;*value;++value) {
        if(*value<' ' || *value>'~') return false;
        if(*value!=' ') visible=true;
    }
    return visible;
}

ZtaStatus ZUF::Create(const char *fname,const char *model,const char *component) {
    Close();
    if(!fname || !validIdentity(model) || !validIdentity(component))
        return ZtaStatusFail;
    ZUF_HEADER h;
    m_fp = fopen(fname,"wb");
    if(!m_fp)
        return ZtaStatusFail;
    m_wpos = 0;
    memset(&h,0,sizeof(h));
    write(&h,sizeof(ZUF_HEADER));
    WriteItemString("model.name",const_cast<char *>(model));
    WriteItemString("model.component",const_cast<char *>(component));
    return ZtaStatusOk;
}

// Done. Close the file

ZtaStatus ZUF::CreateComplete() {
    if (m_fp) {
        ZUF_HEADER h;
        uint8_t type=ZUF_TYPE_EOF;
        write(&type, 1);
        memset(&h,0,sizeof(h));
        memcpy(h.magicNumber,ZUF_MAGIC_NUMBER,sizeof(h.magicNumber));
        H2N(ZUF_VERSION,h.ver);
        H2N((uint32_t)m_wpos,h.len); // Handle small model only
        writeReset();
        write(&h,sizeof(ZUF_HEADER));       
        fclose(m_fp);
        m_fp = 0;
    }
    return ZtaStatusOk;
}

static_assert(sizeof(ZUF_HEADER)==44,"ZUF version 1 header");

// Decode one complete record. File fields can start at unaligned addresses.
static bool record(uint8_t *base,uint32_t limit,uint32_t pos,ZUF_CONFIG_ELE &e) {
    if(pos>limit || limit-pos<12) return false;
    uint8_t *p=base+pos;
    if(p[0]<ZUF_TYPE_UINT32 || p[0]>ZUF_TYPE_FP16) return false;
    e.type=(ZUF_TYPE)p[0];
    memcpy(&e.sz,p+1,4);
    if(e.sz<12 || e.sz>limit-pos) return false;
    uint8_t *end=p+e.sz;
    e.key=(char *)p+5;
    uint8_t *nul=(uint8_t *)memchr(e.key,0,e.sz-10);
    if(!nul || nul==p+5 || nul-(p+5)>1023) return false;
    memcpy(&e.lstSize,nul+1,4);
    unsigned gap=nul[5]-ZUF_TYPE_GAP;
    if(gap>=BYTE_ALIGNMENT || (size_t)(end-nul)<6+gap) return false;
    uint8_t *payload=nul+6+gap;
    if((payload-base)%BYTE_ALIGNMENT) return false;
    e.data=payload;
    e.dataLen=(uint32_t)(end-payload);
    if(e.type==ZUF_TYPE_STRING)
        return e.lstSize && e.dataLen && end[-1]==0 && e.lstSize<=e.dataLen;
    const unsigned width=e.type==ZUF_TYPE_UINT8 ? 1 :
        (e.type==ZUF_TYPE_FP16 || e.type==ZUF_TYPE_BFLOAT ? 2 : 4);
    return e.dataLen%width==0 && e.dataLen/width==e.lstSize;
}

#ifndef QUANTIZER
// Both identity strings fit in the first 256 bytes of either source.
static const char *identity(uint8_t *base,uint32_t limit,uint32_t &pos,const char *key) {
    ZUF_CONFIG_ELE e;
    if(!record(base,limit,pos,e) || strcmp(e.key,key) ||
       e.type!=ZUF_TYPE_STRING || e.lstSize!=1 || e.dataLen>64) return nullptr;
    const char *value=(const char *)e.data;
    if(!validIdentity(value) || strlen(value)+1!=e.dataLen) return nullptr;
    pos+=e.sz;
    return value;
}
#endif

ZtaStatus ZUF::Open(const char *id,const char *model,const char *component,uint32_t maxBytes) {
    Close();
#ifndef QUANTIZER
    if(!validIdentity(id) || !validIdentity(model) || !validIdentity(component))
        return ZtaStatusFail;
    const size_t len=strlen(id);
    if(strspn(id,"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=len ||
       (len>=3 && !strcmp(id+len-3,"_PC"))) {
        printf("Expected an uppercase model ID without a filename extension. Got %s\r\n",id);
        return ZtaStatusFail;
    }
    char file[68]; // 63 characters, .ZUF and the terminator
    memcpy(file,id,len);
    memcpy(file+len,".ZUF",5);
    uint8_t prefix[256];
    const uint8_t *image=nullptr;
    size_t imageBytes=0;
#ifdef ZTA_EMBEDDED_MODELS
    image=ztaBuiltinFile(file,&imageBytes);
#endif
    Download *shared=nullptr;
    if(!image) {
        for(shared=downloads;shared;shared=shared->next)
            if(!strcmp(shared->id,id)) break;
        if(shared) {
            image=shared->data;
            imageBytes=shared->length;
        }
    }
    size_t n;
    if(image) {
        // A bad embedded model must fail locally. Never retry it over TFTP.
        printf("Loading %s model file %s\r\n",shared ? "shared" : "embedded",file);
        n=imageBytes<sizeof(prefix) ? imageBytes : sizeof(prefix);
        memcpy(prefix,image,n);
    } else {
        printf("Loading model file %s\r\n",file);
        n=NetTftpDownload(0x0a0a0a0a,file,prefix,sizeof(prefix),false);
    }
    ZUF_HEADER h;
    if(n<sizeof(h)) {
        printf("Cannot read ZUF header from %s\r\n",file);
        return ZtaStatusFail;
    }
    memcpy(&h,prefix,sizeof(h));
    uint32_t length;
    N2H(h.len,length);
    const uint32_t version[4]={0,0,0,ZUF_VERSION};
    const uint8_t reserved[16]={};
    if(memcmp(h.magicNumber,ZUF_MAGIC_NUMBER,8) || memcmp(h.ver,version,sizeof(version)) ||
       memcmp(h.reserved,reserved,sizeof(reserved)) || length<n || length<=sizeof(h) ||
       (image && (length!=imageBytes || ((uintptr_t)image & 4095)))) {
        printf("Invalid ZUF header in %s\r\n",file);
        return ZtaStatusFail;
    }
    uint32_t pos=sizeof(h);
    const char *name=identity(prefix,n,pos,"model.name");
    const char *part=identity(prefix,n,pos,"model.component");
    if(!name || !part) {
        printf("Missing or invalid ZUF identity in %s. Expected %s/%s. Upgrade or regenerate.\r\n",
               file,model,component);
        return ZtaStatusFail;
    }
    if(strcmp(name,model) || strcmp(part,component)) {
        printf("Wrong ZUF model in %s. Expected %s/%s, got %s/%s.\r\n",
               file,model,component,name,part);
        return ZtaStatusFail;
    }
    if(length>maxBytes || length>UINT32_MAX-4095-sizeof(Download)) {
        printf("ZUF too large for %s/%s\r\n",model,component);
        return ZtaStatusFail;
    }
    if(image) {
        // Even a shared view must pass the caller's identity and size checks.
        m_top=const_cast<uint8_t *>(image);
        if(shared) {
            m_download=shared;
            ++shared->users;
            m_length=length; // Its record stream was verified on first open.
            return ZtaStatusOk;
        }
    } else {
        // Store the small owner record before the aligned weight data.
        m_download=(Download *)malloc(sizeof(Download)+length+4095);
        if(!m_download) return ZtaStatusFail;
        m_top=(uint8_t *)(((uintptr_t)(m_download+1)+4095)&~(uintptr_t)4095);
        m_download->data=m_top;
        m_download->length=length;
        m_download->users=1;
        memcpy(m_download->id,id,len+1);
        m_download->next=downloads;
        downloads=m_download;
        if(NetTftpDownload(0x0a0a0a0a,file,m_top,length,true)!=length ||
           memcmp(prefix,m_top,n)) {
            printf("Incomplete or changed ZUF file %s\r\n",file);
            Close();
            return ZtaStatusFail;
        }
    }
    if(m_top[length-1]!=ZUF_TYPE_EOF) {
        printf("Incomplete or changed ZUF file %s\r\n",file);
        Close();
        return ZtaStatusFail;
    }
    while(pos<length-1) {
        ZUF_CONFIG_ELE e;
        if(!record(m_top,length-1,pos,e) || !strcmp(e.key,"model.name") ||
           !strcmp(e.key,"model.component")) {
            printf("Invalid ZUF record in %s\r\n",file);
            Close();
            return ZtaStatusFail;
        }
        if(e.type==ZUF_TYPE_STRING) {
            uint32_t count=0;
            const uint8_t *s=(const uint8_t *)e.data;
            for(uint32_t i=0;i<e.dataLen;i++) if(!s[i]) ++count;
            if(count!=e.lstSize) {
                printf("Invalid ZUF string array %s\r\n",e.key);
                Close();
                return ZtaStatusFail;
            }
        }
        pos+=e.sz;
    }
    m_length=length;
    return ZtaStatusOk;
#else
    return ZtaStatusFail;
#endif
}

void ZUF::Close() {
    if(m_fp) fclose(m_fp);
    m_fp=nullptr;
    if(m_download && --m_download->users==0) {
        Download **link=&downloads;
        while(*link!=m_download) link=&(*link)->next;
        *link=m_download->next;
        free(m_download);
    }
    m_download=nullptr;
    m_top=nullptr;
    m_length=0;
}

// Write a configuration item

void ZUF::writeConfig(ZUF_TYPE type,const char *key,uint32_t numItems,void *items) {
    uint8_t byte;
    uint32_t totalLen;
    uint32_t gap;
    uint32_t itemsLen;
    uint32_t strLen;
    char* p;

    totalLen = sizeof(uint8_t) +  // type 
                sizeof(uint32_t) +  // len
                (uint32_t)strlen(key) + 1 +  // key (null terminated)
                sizeof(uint32_t) + // numItems
                sizeof(uint8_t); // gap
    gap = (uint32_t)(((((m_wpos+totalLen)+BYTE_ALIGNMENT-1)/BYTE_ALIGNMENT)*BYTE_ALIGNMENT)-(m_wpos+totalLen));
    switch (type) {
        case ZUF_TYPE_UINT32:
            itemsLen = sizeof(uint32_t)*numItems;
            break;
        case ZUF_TYPE_FLOAT:
            itemsLen = sizeof(float) * numItems;
            break;
        case ZUF_TYPE_BFLOAT:
        case ZUF_TYPE_FP16:
            itemsLen = sizeof(float16_t) * numItems;
            break;
        case ZUF_TYPE_STRING:
            itemsLen = 0;
            p = (char *)items;
            for (uint32_t i = 0; i < numItems; i++) {
                strLen = (uint32_t)strlen(p)+1;
                itemsLen += strLen;
                p += strLen;
            }
            break;
        case ZUF_TYPE_UINT8:
            itemsLen = numItems;
            break;
        default:
            assert(0);
    }
    totalLen += gap + itemsLen;
    byte = (uint8_t)type;
    write(&byte, sizeof(byte));
    write(&totalLen, sizeof(totalLen));
    write((char *)key, strlen(key)+1);
    write(&numItems, sizeof(numItems));
    byte = ZUF_TYPE_GAP + gap;
    write(&byte, sizeof(byte));
    byte = 0;
    for (uint32_t i=0; i < gap; i++)
        write(&byte, 1);
    assert((m_wpos/BYTE_ALIGNMENT)*BYTE_ALIGNMENT == m_wpos);
    write(items, itemsLen);
}

// Write a configuration item which is a UINT32 number

void ZUF::WriteItemU32(const char *key,uint32_t v) {
    writeConfig(ZUF_TYPE_UINT32, key, 1, &v);
}

// Write a configuration item which is a float number

void ZUF::WriteItemFloat(const char* key, float v) {
    writeConfig(ZUF_TYPE_FLOAT, key, 1, &v);
}

// Write a configuration item which is a BFLOAT

void ZUF::WriteItemBfloat(const char* key, float16_t v) {
    writeConfig(ZUF_TYPE_BFLOAT, key, 1, &v);
}

// Write a configuration item which is a FLOAT16

void ZUF::WriteItemFP16(const char* key, float16_t v) {
    writeConfig(ZUF_TYPE_FP16, key, 1, &v);
}

// Write a configuration item which is a string

void ZUF::WriteItemString(const char* key, char *str) {
    writeConfig(ZUF_TYPE_STRING, key, 1, str);
}

// Write a configuration item which is an array of UINT32

void ZUF::WriteItemArrayU32(const char* key, uint32_t arrSize, uint32_t *arr) {
    writeConfig(ZUF_TYPE_UINT32, key, arrSize, arr);
}

// Write a configuration item which is an array of float numbers

void ZUF::WriteItemArrayFloat(const char* key, uint32_t arrSize, float* arr) {
    writeConfig(ZUF_TYPE_FLOAT, key, arrSize, arr);
}

// Write a configuration item which is an array of BFLOAT

void ZUF::WriteItemArrayBFLOAT(const char* key, uint32_t arrSize, float16_t* arr) {
    writeConfig(ZUF_TYPE_BFLOAT, key, arrSize, arr);
}

// Write a configuration item which is an array of FLOAT16

void ZUF::WriteItemArrayFP16(const char* key, uint32_t arrSize, float16_t* arr) {
    writeConfig(ZUF_TYPE_FP16, key, arrSize, arr);
}

// Write a configuration item which is an array of strings

void ZUF::WriteItemArrayString(const char* key, uint32_t arrSize, char* arr) {
    writeConfig(ZUF_TYPE_STRING, key, arrSize, arr);
}

// Write a configuration item which is an array of UINT8

void ZUF::WriteItemArrayU8(const char* key, uint32_t arrSize, uint8_t* arr) {
    writeConfig(ZUF_TYPE_UINT8, key, arrSize, arr);
}

// Find a configuration item based on key value

bool ZUF::findKey(const char* key,ZUF_CONFIG_ELE& ele) {
    if(!m_top || !key) return false;
    // Open already checked every byte span. Skip over tensor data by length.
    uint32_t pos=sizeof(ZUF_HEADER);
    while(pos<m_length-1) {
        if(!strcmp((const char *)m_top+pos+5,key))
            return record(m_top,m_length,pos,ele);
        uint32_t length;
        memcpy(&length,m_top+pos+1,sizeof(length));
        pos+=length;
    }
    return false;
}

bool ZUF::ReadItemU32(const char* key, uint32_t& v) {
    ZUF_CONFIG_ELE ele;

    if (!findKey(key, ele)) {
        return false;
    }
    if (ele.type != ZUF_TYPE_UINT32) {
        return false;
    }
    if (ele.lstSize != 1) {
        return false;
    }
    v = *((uint32_t*)ele.data);
    return true;
}

// Read a configuration item which is a float

bool ZUF::ReadItemFloat(const char* key, float& v) {
    ZUF_CONFIG_ELE ele;

    if (!findKey(key, ele)) {
        return false;
    }
    if (ele.type != ZUF_TYPE_FLOAT) {
        return false;
    }
    if (ele.lstSize != 1) {
        return false;
    }
    v = *((float*)ele.data);
    return true;
}

// Read a configuration item which is a BFLOAT

bool ZUF::ReadItemBFLOAT(const char* key, float16_t& v) {
    ZUF_CONFIG_ELE ele;

    if (!findKey(key, ele)) {
        return false;
    }
    if (ele.type != ZUF_TYPE_BFLOAT) {
        return false;
    }
    if (ele.lstSize != 1) {
        return false;
    }
    v = *((float16_t*)ele.data);
    return true;
}

// Read a configuration item which is a FP16

bool ZUF::ReadItemFP16(const char* key, float16_t& v) {
    ZUF_CONFIG_ELE ele;

    if (!findKey(key, ele)) {
        return false;
    }
    if (ele.type != ZUF_TYPE_FP16) {
        return false;
    }
    if (ele.lstSize != 1) {
        return false;
    }
    v = *((float16_t*)ele.data);
    return true;
}

// Read a configuration item which is a string

bool ZUF::ReadItemString(const char* key,char **str) {
    ZUF_CONFIG_ELE ele;

    if (!findKey(key, ele)) {
        return false;
    }
    if (ele.type != ZUF_TYPE_STRING) {
        return false;
    }
    if (ele.lstSize != 1) {
        return false;
    }
    *str = (char *)ele.data;
    return true;
}

// Read a configuration item which is an array of UINT8

bool ZUF::ReadArrayU8(const char *key, uint32_t &arraySize, uint8_t **array) {
    ZUF_CONFIG_ELE ele;

    if (!findKey(key, ele)) {
        return false;
    }
    if (ele.type != ZUF_TYPE_UINT8) {
        return false;
    }
    arraySize = ele.dataLen;
    *array = (uint8_t*)ele.data;
    return true;
}

// Read configuration item which is an array of float numbers

bool ZUF::ReadArrayFloat(const char* key, uint32_t& arraySize, float** array) {
    ZUF_CONFIG_ELE ele;

    if (!findKey(key, ele)) {
        return false;
    }
    if (ele.type != ZUF_TYPE_FLOAT) {
        return false;
    }
    assert((ele.dataLen%sizeof(float))==0);
    arraySize = ele.dataLen/sizeof(float);
    *array = (float*)ele.data;
    return true;
}

// Read a configuration item which is an array of BFLOAT

bool ZUF::ReadArrayBfloat(const char* key, uint32_t& arraySize, float16_t** array) {
    ZUF_CONFIG_ELE ele;

    if (!findKey(key, ele)) {
        return false;
    }
    if (ele.type != ZUF_TYPE_BFLOAT) {
        return false;
    }
    assert((ele.dataLen % sizeof(float16_t)) == 0);
    arraySize = ele.dataLen / sizeof(float16_t);
    *array = (float16_t*)ele.data;
    return true;
}

// Read a configuration item which is an array of FP16

bool ZUF::ReadArrayFP16(const char* key, uint32_t& arraySize, float16_t** array) {
    ZUF_CONFIG_ELE ele;

    if (!findKey(key, ele)) {
        return false;
    }
    if (ele.type != ZUF_TYPE_FP16) {
        return false;
    }
    assert((ele.dataLen % sizeof(float16_t)) == 0);
    arraySize = ele.dataLen / sizeof(float16_t);
    *array = (float16_t*)ele.data;
    return true;
}

// Read a configuration item which is an array of strings

bool ZUF::ReadArrayString(const char* key,uint32_t &arraySize,char **array) {
    ZUF_CONFIG_ELE ele;

    if (!findKey(key, ele)) {
        return false;
    }
    if (ele.type != ZUF_TYPE_STRING) {
        return false;
    }
    arraySize = ele.lstSize;
    *array = (char*)ele.data;
    return true;
}
