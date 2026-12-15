#ifndef _THIRDPARTY_TFTP_H_

#define _THIRDPARTY_TFTP_H_

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

ZtaStatus NetInit(uint32_t localIP);

size_t NetTftpDownload(uint32_t serverIP,char *fileName,uint8_t *buf,size_t bufSize,bool printProgress);

#ifdef __cplusplus
}
#endif
#endif
