// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "tap.hpp"
#include <arpa/inet.h>
#include <poll.h>

// GDB's continue request stays outstanding for the entire hold. Only this
// local socket is serviced, one command per connection. The client can go
// away and reconnect without releasing the capture.
namespace tap {
struct FileDescriptor {
    int fd;
    ~FileDescriptor() { if (fd>=0) close(fd); }
};
class Server : public Capture {
    const char *path=std::getenv("ZTA_TAP_DIR");
    const char *key=std::getenv("ZTA_TAP_KEY");
    static string receive(int fd) {
        string text;
        char c;
        while (text.size()<=2048 && recv(fd,&c,1,0)==1) {
            if (c=='\n') return text;
            if (c<' ' || c>'~') break;
            text+=c;
        }
        throw runtime_error("Incomplete or invalid tap command");
    }
    static void send_all(int fd,const string &s) {
        for (size_t pos=0;pos<s.size();) {
            auto n=send(fd,s.data()+pos,s.size()-pos,MSG_NOSIGNAL);
            if (n<0 && errno==EINTR) continue;
            if (n<=0) break;
            pos+=n;
        }
    }
public:
    explicit Server(Sim &sim) {
        if (!enabled()) return;
        if (auto expr=std::getenv("ZTA_TRIGGER")) {
            bool resume=false;
            std::cerr<<command(sim,string("trigger ")+expr,false,resume);
        }
    }
    bool enabled() const { return path && key; }
    void hold(Sim &sim,int gdb) {
        FileDescriptor listener{socket(AF_INET,SOCK_STREAM,0)};
        sockaddr_in addr{};
        addr.sin_family=AF_INET;
        addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        socklen_t size=sizeof addr;
        if (listener.fd<0 || bind(listener.fd,reinterpret_cast<sockaddr*>(&addr),size)<0 ||
            listen(listener.fd,8)<0 || getsockname(listener.fd,reinterpret_cast<sockaddr*>(&addr),&size)<0)
            throw runtime_error(std::strerror(errno));
        // Publish the ephemeral port only once this hold is ready.
        string file=string(path)+"/port", temp=file+".tmp";
        std::ofstream info;
        info.exceptions(std::ios::failbit | std::ios::badbit);
        info.open(temp);
        info<<ntohs(addr.sin_port)<<"\n";
        info.close();
        if (std::rename(temp.c_str(),file.c_str())!=0) throw runtime_error(std::strerror(errno));
        std::cerr<<"Signal Tap "<<status(sim)
                 <<"GDB is waiting. Run python3 tools/verilator/tap.py in a second terminal.\n";
        bool resume=false;
        while (!resume) {
            pollfd pollers[]={{listener.fd,POLLIN,0},{gdb,POLLRDHUP,0}};
            if (poll(pollers,2,-1)<0) {
                if (errno==EINTR) continue;
                throw runtime_error(std::strerror(errno));
            }
            if (pollers[1].revents) throw runtime_error("GDB disconnected during freeze");
            FileDescriptor client{accept(listener.fd,nullptr,nullptr)};
            if (client.fd<0) {
                if (errno==EINTR) continue;
                throw runtime_error(std::strerror(errno));
            }
            timeval timeout{5,0};
            setsockopt(client.fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof timeout);
            setsockopt(client.fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof timeout);
            string reply;
            try {
                if (receive(client.fd)!=key) throw runtime_error("Wrong tap session");
                reply=command(sim,receive(client.fd),true,resume);
            } catch (const runtime_error &e) {
                reply=string("error ")+e.what()+"\n";
            }
            if (resume) unlink(file.c_str());
            send_all(client.fd,reply);
        }
    }
};
} // namespace tap
