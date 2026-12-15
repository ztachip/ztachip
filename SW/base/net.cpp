#include <stdint.h>
#include <string.h>
#include <strings.h>
#include "util.h"
#include "net.h"
#include "../src/soc.h"

#define ETH_TYPE_ARP 0x0806

#define ETH_TYPE_IP  0x0800

#define ARP_REQUEST 1

#define ARP_REPLY   2

#define IP_PROTO_UDP 17

#define TFTP_PORT 69

#define TFTP_RRQ  1

#define TFTP_DATA 3

#define TFTP_ACK  4

#define TFTP_ERROR 5

#define TFTP_OACK 6

#define ETH_HDR 14

#define IP_HDR  20

#define UDP_HDR 8

#define TFTP_OFFSET (ETH_HDR+IP_HDR+UDP_HDR)

#define TFTP_BLOCK 512

#define TFTP_MAX_BLOCK 1468  // IPv4 MTU 1500 minus IP, UDP and TFTP headers

// EthernetLiteReceive copies whole 32-bit words, truncating its length argument.
#define TFTP_RX_SIZE(block) ROUND(TFTP_OFFSET+4+(block),4)

#define ARP_TIMEOUT 1000

#define ARP_RETRY   3

#define TFTP_TIMEOUT 2000

#define TFTP_RETRY   5

static uint8_t local_mac[6] = {0x00,0x00,0x5E,0x00,0xFA,0xCE};

static uint32_t local_ip = 0x0A0A0A01;

alignas(4) static uint8_t txpacket[100];

alignas(4) static uint8_t rxpacket[TFTP_RX_SIZE(TFTP_MAX_BLOCK)];

// Calculate IP checksum

static uint16_t checksum(uint8_t *buf) {
    uint32_t sum=0;
    for(int i=0;i<20;i+=2)
        sum += (buf[i]<<8) | buf[i+1];
    while(sum>>16) sum=(sum&0xffff)+(sum>>16);
    return ~sum;
}

// Receive ethernet packet
// If packet received is ARP request then respond to it if 
// the request is for my ip address

static int ethRx(uint8_t *pkt, int len) {
    uint8_t arpReply[64];
    uint32_t targetIP;

    len = EthernetLiteReceive(pkt,len);

    if(len < 42) return len;

    if(((pkt[12]<<8)|pkt[13]) != 0x0806)
        return len; // Not an ARP

    uint8_t *arp = pkt + 14;

    uint16_t opcode = (arp[6]<<8) | arp[7];

    if(opcode != 1)
        return len;

    targetIP = (arp[24]<<24)|(arp[25]<<16)|(arp[26]<<8)|arp[27];

    if(targetIP != local_ip)
        return 0;

    memcpy(arpReply, pkt+6, 6);
    memcpy(arpReply+6, local_mac, 6);
    arpReply[12]=0x08;
    arpReply[13]=0x06;

    uint8_t *r = arpReply + 14;

    r[0]=0x00; r[1]=0x01;
    r[2]=0x08; r[3]=0x00;
    r[4]=6;
    r[5]=4;
    r[6]=0x00; r[7]=0x02;

    memcpy(r+8, local_mac, 6);
    r[14]=(local_ip>>24)&0xff;
    r[15]=(local_ip>>16)&0xff;
    r[16]=(local_ip>>8)&0xff;
    r[17]=local_ip&0xff;

    memcpy(r+18, arp+8, 6);
    memcpy(r+24, arp+14, 4);

    EthernetLiteSend(arpReply,42);
    return 0;
}

// Resolve peer IP address using ARP protocol

static bool arpResolve(uint32_t targetIP,uint8_t *targetMAC) {
    uint8_t arpPkt[64];
    uint32_t start;
    int retry=0;

    while(retry<ARP_RETRY) {
        memset(arpPkt,0,sizeof(arpPkt));

        memset(arpPkt,0xff,6);
        memcpy(arpPkt+6,local_mac,6);
        H2N16(ETH_TYPE_ARP,arpPkt+12);

        uint8_t *arp=arpPkt+14;
        H2N16(1,arp+0);
        H2N16(0x0800,arp+2);
        arp[4]=6; arp[5]=4;
        H2N16(ARP_REQUEST,arp+6);

        memcpy(arp+8,local_mac,6);
        H2N(local_ip,arp+14);
        memset(arp+18,0,6);
        H2N(targetIP,arp+24);

        if(EthernetLiteSend(arpPkt,42)==0)
            return false;

        start=TimeGet();
        while((int)TimeGet()-(int)start < ARP_TIMEOUT)
        {
            int len=ethRx(arpPkt,sizeof(arpPkt));
            if(len<42) continue;
            if(((arpPkt[12]<<8)|arpPkt[13])!=ETH_TYPE_ARP) continue;

            uint8_t *r=arpPkt+14;
            if(((r[6]<<8)|r[7])!=ARP_REPLY) continue;
            if(memcmp(r+14,&targetIP,4)!=0) continue;

            memcpy(targetMAC,r+8,6);
            return true;
        }
        retry++;
    }
    return false;
}

// Build and send UDP packet

static int sendUdp(uint8_t *dstMAC,uint32_t dstIP,
                    uint16_t srcPort,uint16_t dstPort,
                    uint8_t *payload,int payloadLen) {
    uint16_t cs;
    if(payloadLen<0 || payloadLen>(int)sizeof(txpacket)-TFTP_OFFSET)
        return 0;

    memcpy(txpacket,dstMAC,6);
    memcpy(txpacket+6,local_mac,6);
    H2N16(ETH_TYPE_IP,txpacket+12);

    uint8_t *ip=txpacket+ETH_HDR;
    ip[0]=0x45;
    ip[1]=0;
    H2N16(IP_HDR+UDP_HDR+payloadLen,ip+2);
    H2N16(0,ip+4);
    H2N16(0,ip+6);
    ip[8]=64;
    ip[9]=IP_PROTO_UDP;
    H2N16(0,ip+10);
    H2N(local_ip,ip+12);
    H2N(dstIP,ip+16);
    cs=checksum(ip);
    H2N16(cs,ip+10);

    uint8_t *udp=ip+IP_HDR;
    H2N16(srcPort,udp+0);
    H2N16(dstPort,udp+2);
    H2N16(UDP_HDR+payloadLen,udp+4);
    H2N16(0,udp+6);

    memcpy(udp+8,payload,payloadLen);

    return EthernetLiteSend(txpacket,TFTP_OFFSET+payloadLen);
}

// Initialize NET layer
ZtaStatus NetInit(uint32_t localIP) {
    EthernetLiteInit(local_mac);
    local_ip = localIP;
    return ZtaStatusOk;
}

// RFC 2348. The only requested option is "blksize". Accept a smaller
// server-selected value, but never let it exceed our receive buffer.
static int tftpBlockSize(const uint8_t *opt,int len) {
    if(len<10 || strncasecmp((const char *)opt,"blksize",7)!=0 ||
       opt[7]!=0 || opt[len-1]!=0)
        return 0;
    int value=0;
    for(int i=8;i<len-1;i++) {
        if(opt[i]<'0' || opt[i]>'9')
            return 0;
        value=value*10+opt[i]-'0';
        if(value>TFTP_MAX_BLOCK)
            return 0;
    }
    return value>=8 ? value : 0;
}

// Perform file download from TFTP server
size_t NetTftpDownload(uint32_t serverIP,char *fileName,uint8_t *buf,size_t bufSize,bool printProgress) {
    uint8_t serverMAC[6];
    uint8_t rrq[sizeof(txpacket)-TFTP_OFFSET];
    uint8_t ack[4];
    uint16_t localPort=40000;
    uint16_t serverPort=0; // Set by OACK or the first DATA packet
    size_t total=0;
    uint16_t expectedBlock=1;
    int retry=0;
    uint32_t start=0;
    size_t lastPrintTotal=0;
    int blockSize=TFTP_BLOCK;
    bool sendRequest=true;

    // Keep a plain RRQ prefix for servers that reject TFTP options.
    static const char option[]="blksize\0" "1468";
    size_t nameLen=strlen(fileName)+1;
    if(nameLen>sizeof(rrq)-2-sizeof("octet")-sizeof(option))
        return 0;
    H2N16(TFTP_RRQ,rrq);
    memcpy(rrq+2,fileName,nameLen);
    memcpy(rrq+2+nameLen,"octet",sizeof("octet"));
    int plainLen=2+nameLen+sizeof("octet");
    memcpy(rrq+plainLen,option,sizeof(option));
    int rrqLen=plainLen+sizeof(option);

    if(printProgress)
        printf("\r\n");
    if(!arpResolve(serverIP,serverMAC))
        return 0;

    while(1)
    {
        if(sendRequest) {
            if(!sendUdp(serverMAC,serverIP,localPort,TFTP_PORT,rrq,rrqLen))
                return 0;
            sendRequest=false;
            start=TimeGet();
        }
        if(TimeGet()-start > TFTP_TIMEOUT) {
            if(++retry>TFTP_RETRY)
                return 0;
            if(!serverPort) {
                // Some old servers silently discard an RRQ with options.
                if(rrqLen!=plainLen) {
                    rrqLen=plainLen;
                    localPort++;
                }
                sendRequest=true;
            } else {
                // Once negotiated, repeat ACK(0) or the last DATA ACK.
                if(!sendUdp(serverMAC,serverIP,localPort,serverPort,ack,sizeof(ack)))
                    return 0;
                start=TimeGet();
            }
            continue;
        }
        int len=ethRx(rxpacket,TFTP_RX_SIZE(blockSize));
        if(len<TFTP_OFFSET+4) continue;
        if(((rxpacket[12]<<8)|rxpacket[13])!=ETH_TYPE_IP) continue;
        uint8_t *ip=rxpacket+ETH_HDR;
        if(ip[0]!=0x45 || ip[9]!=IP_PROTO_UDP || (ip[6]&0x3f) || ip[7]) continue;
        uint32_t srcIP;
        N2H(ip+12,srcIP);
        if(srcIP!=serverIP) continue;
        uint8_t *udp=ip+IP_HDR;
        uint16_t srcPort=(udp[0]<<8)|udp[1];
        uint16_t dstPort=(udp[2]<<8)|udp[3];
        uint16_t udpLen=(udp[4]<<8)|udp[5];
        if(dstPort!=localPort || !srcPort || (serverPort && srcPort!=serverPort)) continue;
        if(udpLen<UDP_HDR+4 || udpLen>len-ETH_HDR-IP_HDR ||
           ((ip[2]<<8)|ip[3])!=IP_HDR+udpLen) continue;
        uint8_t *tftp=udp+UDP_HDR;
        uint16_t opcode=(tftp[0]<<8)|tftp[1];
        if(opcode==TFTP_OACK) {
            if(total || rrqLen==plainLen) continue;
            int size=tftpBlockSize(tftp+2,udpLen-UDP_HDR-2);
            if(!size) {
                uint8_t error[]={0,TFTP_ERROR,0,8,0};
                sendUdp(serverMAC,serverIP,localPort,srcPort,error,sizeof(error));
                return 0;
            }
            if(serverPort && size!=blockSize) continue;
            serverPort=srcPort;
            blockSize=size;
            H2N16(TFTP_ACK,ack);
            H2N16(0,ack+2);
            if(!sendUdp(serverMAC,serverIP,localPort,serverPort,ack,sizeof(ack)))
                return 0;
            start=TimeGet();
            continue;
        }
        if(opcode==TFTP_ERROR) {
            int code=(tftp[2]<<8)|tftp[3];
            if(!serverPort && rrqLen!=plainLen && (code==4 || code==8)) {
                rrqLen=plainLen;
                localPort++;
                sendRequest=true;
                continue;
            }
            return 0;
        }
        if(opcode!=TFTP_DATA) continue;

        // A server that ignores the option sends DATA(1) directly at 512 bytes.
        uint16_t block=(tftp[2]<<8)|tftp[3];
        int dataLen=udpLen-UDP_HDR-4;
        if(dataLen>blockSize) continue;
        if(block!=expectedBlock) {
            if(total && block==(uint16_t)(expectedBlock-1))
                sendUdp(serverMAC,serverIP,localPort,serverPort,ack,sizeof(ack));
            continue;
        }
        serverPort=srcPort;
        if((size_t)dataLen>bufSize-total) {
            // A ZUF header read can end inside the first negotiated block.
            uint8_t error[]={0,TFTP_ERROR,0,3,0};
            sendUdp(serverMAC,serverIP,localPort,serverPort,error,sizeof(error));
            if(total<bufSize)
                memcpy(buf+total,tftp+4,bufSize-total);
            return bufSize;
        }
        H2N16(TFTP_ACK,ack);
        H2N16(block,ack+2);
        if(!sendUdp(serverMAC,serverIP,localPort,serverPort,ack,sizeof(ack)))
            return 0;
        expectedBlock++;
        start=TimeGet();
        retry=0;
        if(dataLen)
            memcpy(buf+total,tftp+4,dataLen);
        if(printProgress && total==0)
            printf("TFTP block size %d bytes\r\n",blockSize);
        total+=dataLen;
        if(printProgress && total-lastPrintTotal>1000000) {
            printf("%u/%uM\r",(unsigned)(total/1000000),(unsigned)(bufSize/1000000));
            fflush(stdout);
            lastPrintTotal=total;
        }
        if(dataLen<blockSize) {
            if(printProgress)
                printf("\r\n");
            return total;
        }
    }
}
