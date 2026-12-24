// Small, single-hart GDB Remote Serial Protocol server. Loopback only.
#pragma once
#include <arpa/inet.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#include <cctype>
#include <charconv>
#include <string_view>
#include "tap_server.hpp"

namespace rsp {
using std::string;
using View=std::string_view;
constexpr char hex[]="0123456789abcdef";
struct BadPacket {};
struct Disconnect {};

static string byte(unsigned v) { return {hex[(v>>4)&15],hex[v&15]}; }
static string word(uint32_t v) {
    return byte(v)+byte(v>>8)+byte(v>>16)+byte(v>>24);
}
static unsigned number(View s) {
    unsigned n=0;
    auto r=std::from_chars(s.data(),s.data()+s.size(),n,16);
    if (r.ec!=std::errc() || r.ptr!=s.data()+s.size()) throw BadPacket{};
    return n;
}
static unsigned little(View s) {
    if (s.size()!=8) throw BadPacket{};
    unsigned n=0;
    for (int i=3;i>=0;i--) n=(n<<8)|number(s.substr(i*2,2));
    return n;
}
static unsigned take(View &s,char delim) {
    auto i=s.find(delim);
    if (i==View::npos) throw BadPacket{};
    auto n=number(s.substr(0,i));
    s.remove_prefix(i+1);
    return n;
}

struct Socket {
    int fd;
    ~Socket() { if (fd>=0) close(fd); }
};
class Channel {
    int fd;
    string previous;
    void send_all(View s) {
        while (!s.empty()) {
            auto n=send(fd,s.data(),s.size(),MSG_NOSIGNAL);
            if (n<0 && errno==EINTR) continue;
            if (n<=0) throw Disconnect{};
            s.remove_prefix(n);
        }
    }
    char get() {
        char c;
        while (true) {
            auto n=recv(fd,&c,1,0);
            if (n<0 && errno==EINTR) continue;
            if (n!=1) throw Disconnect{};
            return c;
        }
    }
public:
    explicit Channel(int fd):fd(fd) {}
    int descriptor() const { return fd; }
    bool interrupt() {
        char c;
        auto n=recv(fd,&c,1,MSG_DONTWAIT|MSG_PEEK);
        if (n<0 && (errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR)) return false;
        if (n<=0) throw Disconnect{};
        if (c==3) { get(); return true; }
        return false;
    }
    string receive() {
        for (;;) {
            char c=get();
            if (c=='-') send_all(previous);
            if (c==3) return "?";
            if (c!='$') continue;
            string packet;
            unsigned sum=0;
            while ((c=get())!='#') {
                if (packet.size()>=4096) throw Disconnect{};
                sum+=uint8_t(c);
                packet+=c;
            }
            string check{get(),get()};
            if (check!=byte(sum)) { send_all("-"); continue; }
            send_all("+");
            return packet;
        }
    }
    void reply(const string &s) {
        unsigned sum=0;
        for (unsigned char c:s) sum+=c;
        previous="$"+s+"#"+byte(sum);
        send_all(previous);
    }
};

static string description() {
    string xml="<target><architecture>riscv:rv32</architecture>"
               "<feature name=\"org.gnu.gdb.riscv.cpu\">";
    for (auto name:{"zero","ra","sp","gp","tp","t0","t1","t2","fp","s1","a0","a1",
                    "a2","a3","a4","a5","a6","a7","s2","s3","s4","s5","s6","s7",
                    "s8","s9","s10","s11","t3","t4","t5","t6","pc"})
        xml+=string("<reg name=\"")+name+"\" bitsize=\"32\"/>";
    return xml+"</feature></target>";
}

class Target {
    Debug debug;
    Sim &sim;
    Vsim_top &cpu;
    Channel io;
    tap::Server tap;
    uint32_t pc=0;
    bool finished=false;
    unsigned reg(unsigned index) {
        if (index>32) throw BadPacket{};
        return index==32 ? pc : index ? cpu.gpr[index] : 0;
    }
    void set_reg(unsigned index, unsigned value) {
        if (reg(index)==value) return;
        if (index==32) {
            if (value&3) throw BadPacket{};
            debug.jump(value);
            pc=value;
        } else debug.set(index,value);
    }
    string memory(View request,bool write) {
        unsigned a=take(request,',');
        unsigned count=write ? take(request,':') : number(request);
        Time end=Time(a)+count;
        bool ram=end<=sim.mem.ddr.cfg.limit();
        bool scratch=!write && a>=0x40000000 && end<=0x40008000;
        bool mmio=a>=0x80000000 && end<=0x80002000 && !(a&3) && count==4;
        if ((!ram && !scratch && !mmio) || count>2048) return "E0e";
        // Never split MMIO words into four operations. A read can have side effects.
        if (write) {
            if (request.size()!=2*count) throw BadPacket{};
            for (char c:request) if (!std::isxdigit((unsigned char)c)) throw BadPacket{};
        }
        auto t0=reg(5),t1=reg(6);
        string data;
        while (count) {
            bool wide=!(a&3) && count>=4;
            unsigned size=wide ? 4 : 1;
            debug.set(5,a);
            if (write) {
                debug.set(6,wide ? little(request.substr(0,8)) : number(request.substr(0,2)));
                debug.inject(wide ? 0x0062a023 : 0x00628023); // sw/sb t1,0(t0)
                request.remove_prefix(size*2);
            } else {
                auto value=debug.inject(wide ? 0x0002a003 : 0x0002c003); // lw/lbu x0,0(t0)
                data+=wide ? word(value) : byte(value);
            }
            a+=size;
            count-=size;
        }
        if (write) debug.set(6,t1);
        debug.set(5,t0);
        return write ? "OK" : data;
    }
    string breakpoint(View s,bool enable) {
        unsigned type=take(s,',');
        if (type>1) return "";
        unsigned addr=take(s,',');
        if (number(s)!=4 || (addr&3)) return "E16";
        int slot=-1;
        for (int i=0;i<8;i++) {
            if (!(cpu.bp_enable & (1<<i))) slot=i;
            else if (cpu.bp_addr[i]==addr) {
                if (!enable) cpu.bp_enable &= ~(1<<i);
                return "OK";
            }
        }
        if (!enable) return "OK";
        if (slot<0) return "E1c";
        cpu.bp_addr[slot]=addr;
        cpu.bp_enable |= 1<<slot;
        return "OK";
    }
    string run(bool step) {
        // Debugger memory inspection also injects real loads. Exclude it.
        sim.capture_axi(true);
        debug.command(0,Debug::RESUME | (step ? Debug::STEP : 0));
        bool interrupted=false;
        tap.begin();
        while (!cpu.halted) {
            if (sim.cycles%128==0 && io.interrupt()) {
                debug.command(0,Debug::HALT);
                interrupted=true;
                break;
            }
            if (!tap.active()) { sim.tick(); continue; }
            sim.settle();
            if (tap.sample(sim)) tap.hold(sim,io.descriptor());
            // A manual tap step can reach a regular GDB breakpoint.
            if (!cpu.halted) sim.advance();
        }
        debug.drain();
        sim.capture_axi(false);
        if (cpu.trapped) {
            // DebugPlugin latches the EBREAK PC. Capture it before any injection.
            pc=debug.command(4,0,false);
            debug.jump(pc);
        } else pc=debug.inject(0x17); // auipc x0,0 returns the next PC
        return interrupted ? "S02" : "S05";
    }

    string dispatch(View s) {
        constexpr View prefix="qXfer:features:read:target.xml:";
        if (s.substr(0,10)=="qSupported") return "PacketSize=1000;qXfer:features:read+";
        if (s.substr(0,prefix.size())==prefix) {
            s.remove_prefix(prefix.size());
            auto pos=take(s,',');
            auto n=std::min(number(s),4095u);
            static const string xml=description();
            if (pos>=xml.size()) return "l";
            return (pos+n<xml.size()?"m":"l")+xml.substr(pos,n);
        }
        if (s.substr(0,6)=="qRcmd," && tap.enabled()) {
            s.remove_prefix(6);
            if (s.size()%2) throw BadPacket{};
            string cmd,reply,encoded;
            while (!s.empty()) {
                auto c=number(s.substr(0,2));
                if (c<32 || c>126) throw BadPacket{};
                cmd+=char(c);
                s.remove_prefix(2);
            }
            if (cmd.substr(0,4)!="tap ") return "";
            try {
                bool resume=false;
                reply=tap.command(sim,cmd.substr(4),false,resume);
            } catch (const std::runtime_error &e) {
                reply=string("error ")+e.what()+"\n";
            }
            if (reply.size()>2047) reply="error Response too long. Use a narrower filter.\n";
            for (unsigned char c:reply) encoded+=byte(c);
            return encoded.empty() ? "OK" : encoded;
        }
        if (s=="qAttached") return "1";
        if (s=="qC") return "QC1";
        if (s=="qfThreadInfo") return "m1";
        if (s=="qsThreadInfo") return "l";
        if (s.empty()) return "";
        char op=s.front();
        s.remove_prefix(1);
        switch (op) {
        case '?': return "S05";
        case 'H': case 'T': return "OK";
        case 'g': {
            string result;
            for (unsigned i=0;i<=32;i++) result+=word(reg(i));
            return result;
        }
        case 'p': return word(reg(number(s)));
        case 'P': {
            auto index=take(s,'=');
            set_reg(index,little(s));
            return "OK";
        }
        case 'G':
            if (s.size()!=33*8) throw BadPacket{};
            for (unsigned i=0;i<=32;i++) set_reg(i,little(s.substr(8*i,8)));
            return "OK";
        case 'm': case 'M': return memory(s,op=='M');
        case 'Z': case 'z': return breakpoint(s,op=='Z');
        case 's': case 'c':
            if (!s.empty()) set_reg(32,number(s));
            return run(op=='s');
        case 'D': case 'k': finished=true; return "OK";
        default: return "";
        }
    }
public:
    Target(Sim &sim,int fd):debug(sim),sim(sim),cpu(sim.cpu),io(fd),tap(sim) {}
    void session() {
        while (!finished) {
            auto s=io.receive();
            if (sim.mem.verbose) std::cerr<<"GDB "<<s<<"\n";
            try { io.reply(dispatch(s)); }
            catch (BadPacket &) { io.reply("E16"); }
        }
    }
};
} // namespace rsp

static void serve(Sim &sim,unsigned port) {
    rsp::Socket listener{socket(AF_INET,SOCK_STREAM,0)};
    int one=1;
    sockaddr_in addr{};
    addr.sin_family=AF_INET;
    addr.sin_port=htons(port);
    addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    setsockopt(listener.fd,SOL_SOCKET,SO_REUSEADDR,&one,sizeof one);
    if (bind(listener.fd,reinterpret_cast<sockaddr*>(&addr),sizeof addr)<0 || listen(listener.fd,1)<0)
        throw std::runtime_error(std::strerror(errno));
    std::cout<<"GDB ready: target remote 127.0.0.1:"<<port<<std::endl;
    rsp::Socket client{accept(listener.fd,nullptr,nullptr)};
    if (client.fd<0) throw std::runtime_error(std::strerror(errno));
    setsockopt(client.fd,IPPROTO_TCP,TCP_NODELAY,&one,sizeof one);
    try { rsp::Target(sim,client.fd).session(); }
    catch (rsp::Disconnect &) {}
}
