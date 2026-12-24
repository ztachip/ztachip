// SPDX-License-Identifier: Apache-2.0
// Sample only while GDB is running the inferior. No debug bus transactions.
#pragma once
#include <algorithm>
#include <array>
#include <cstdlib>
#include <iomanip>
#include <regex>
#include <sstream>
#include <vector>

namespace tap {
using std::string;
using std::runtime_error;
using Value = unsigned __int128;
struct Probe { const char *name; unsigned width, word; };
constexpr Probe probes[] = {
#include "tap_table.inc"
};
constexpr auto last = probes[std::size(probes)-1];
constexpr unsigned words = last.word + (last.width+31)/32;
constexpr unsigned depth = 16384;

inline const Probe &lookup(const string &name) {
    for (auto &p : probes) if (name==p.name) return p;
    throw runtime_error("Unknown signal " + name + ". Use signals to list available names.");
}

inline Value integer(const string &text, unsigned width) {
    bool hex=text.substr(0,2)=="0x" || text.substr(0,2)=="0X";
    unsigned base=hex ? 16 : 10;
    Value value=0, limit=~Value(0)>>(128-width);
    if (text.size()<=(hex?2:0)) throw runtime_error("Missing number");
    for (size_t i=hex?2:0;i<text.size();++i) {
        unsigned char c=text[i];
        if (!std::isxdigit(c)) throw runtime_error("Expected a decimal or hexadecimal number");
        unsigned d=std::isdigit(c) ? c-'0' : std::tolower(c)-'a'+10;
        if (d>=base || d>limit || value>(limit-d)/base)
            throw runtime_error("Invalid or out-of-range number " + text);
        value=value*base+d;
    }
    return value;
}
inline unsigned count(const string &text, unsigned max) {
    auto n=integer(text,32);
    if (!n || n>max) throw runtime_error("Count must be 1.."+std::to_string(max));
    return unsigned(n);
}
inline string hex(Value n,unsigned width=32) {
    string s(2+(width+3)/4,'0');
    s[1]='x';
    for (unsigned i=s.size();i>2;n>>=4) s[--i]="0123456789abcdef"[n&15];
    return s;
}

struct Frame {
    Time cycle;
    std::array<uint32_t,words> bus;
    void read(const Sim &s) {
        cycle=s.cycles-s.mem.axi_origin;
        for (unsigned i=0;i<words;++i) bus[i]=s.cpu.tap_bus[i];
    }
    Value get(const Probe &p) const {
        Value v=0;
        for (unsigned i=(p.width+31)/32;i;--i) v=(v<<32)|bus[p.word+i-1];
        return v;
    }
};

// Parse once when arming. && binds more tightly than ||. All comparisons
// are unsigned, and edges require two consecutive samples of a one-bit net.
struct Test {
    const Probe *probe;
    enum Op { Rise, Fall, Change, EQ, NE, LT, LE, GT, GE } op;
    Value rhs=0;
    explicit Test(const string &term) {
        static const std::regex syntax(
            R"(^\s*(?:(rising\s+|falling\s+|change\s+|!)\s*)?([a-zA-Z][a-zA-Z0-9_.]*)\s*(?:(==|!=|<=|>=|<|>)\s*(0[xX][a-fA-F0-9]+|[0-9]+))?\s*$)");
        std::smatch m;
        if (!std::regex_match(term,m,syntax) || (m[1].matched && m[3].matched))
            throw runtime_error("Invalid trigger term: "+term);
        probe=&lookup(m[2]);
        if (m[1].matched) {
            char c=m[1].str()[0];
            op=c=='r'?Rise:c=='f'?Fall:c=='c'?Change:EQ;
            if ((op==Rise || op==Fall) && probe->width!=1)
                throw runtime_error("Use change for multi-bit signals");
        } else if (m[3].matched) {
            string rel=m[3];
            op=rel=="=="?EQ:rel=="!="?NE:rel=="<"?LT:rel=="<="?LE:rel==">"?GT:GE;
            rhs=integer(m[4],probe->width);
        } else op=NE;
    }
    bool matches(const Frame &now,const Frame *prev) const {
        Value v=now.get(*probe);
        switch (op) {
        case Rise: return prev && v && !prev->get(*probe);
        case Fall: return prev && !v && prev->get(*probe);
        case Change: return prev && v!=prev->get(*probe);
        case EQ: return v==rhs;
        case NE: return v!=rhs;
        case LT: return v<rhs;
        case LE: return v<=rhs;
        case GT: return v>rhs;
        case GE: return v>=rhs;
        }
        return false;
    }
};
struct Trigger {
    string text;
    std::vector<std::vector<Test>> alternatives;
    explicit Trigger(const string &expr):text(expr),alternatives(1) {
        if (expr.size()>256) throw runtime_error("Expression too long");
        size_t pos=0;
        for (;;) {
            auto end=std::min(expr.find("&&",pos),expr.find("||",pos));
            alternatives.back().emplace_back(expr.substr(pos,end-pos));
            if (end==string::npos) break;
            if (expr[end]=='|') alternatives.emplace_back();
            pos=end+2;
        }
    }
    bool matches(const Frame &now,const Frame *prev) const {
        for (auto &group : alternatives) {
            bool ok=true;
            for (auto &t : group) if (!t.matches(now,prev)) { ok=false; break; }
            if (ok) return true;
        }
        return false;
    }
};

class Capture {
    std::vector<Trigger> armed;
    std::vector<Frame> ring;
    unsigned next=0, used=0, remaining=0;
    string reason;
    const Frame &recent(unsigned back=0) const { return ring[(next+depth-1-back)%depth]; }
    void arm(const string &expr) {
        if (armed.size()>=6) throw runtime_error("At most six triggers");
        armed.emplace_back(expr);
    }
    void clear() { armed.clear(); remaining=0; }
    static string readout(Sim &sim,const std::vector<string> &args);
public:
    bool active() const { return !armed.empty() || remaining; }
    void begin() { next=used=0; } // Exclude injected GDB operations between runs.
    bool sample(const Sim &sim) {
        if (ring.empty()) ring.resize(depth);
        const Frame *prev=used ? &recent() : nullptr;
        Frame &now=ring[next];
        now.read(sim);
        next=(next+1)%depth;
        used=std::min(used+1,depth);
        bool hit=remaining && prev && --remaining==0;
        if (hit) reason="cycle";
        for (auto i=armed.begin();i!=armed.end();) {
            if (!i->matches(now,prev)) { ++i; continue; }
            if (!hit) reason=i->text;
            hit=true;
            i=armed.erase(i);
        }
        return hit;
    }
    string command(Sim &sim,const string &line,bool frozen,bool &resume);
    string status(const Sim &sim) const {
        return "frozen "+std::to_string(recent().cycle)+" "+std::to_string(used)+" "+
               (sim.cpu.halted?"halted ":"GDB-waiting ")+reason+"\n";
    }
};

inline string Capture::command(Sim &sim,const string &line,bool frozen,bool &resume) {
    std::istringstream in(line);
    std::vector<string> a;
    for (string item;in>>item;) a.push_back(item);
    if (a.empty()) throw runtime_error("Missing command");
    const string &op=a[0];
    std::ostringstream out;
    if ((op=="clear" && a.size()==1) || (op=="trigger" && a.size()==2 && a[1]=="clear")) {
        clear();
        return "cleared\n";
    }
    if (op=="trigger" && a.size()>=2) {
        arm(line.substr(line.find(a[1],line.find(op)+op.size())));
        return "armed "+armed.back().text+"\n";
    }
    if (op=="triggers" && a.size()==1) {
        for (auto &t:armed) out<<t.text<<"\n";
        if (remaining) out<<"cycle "<<remaining<<"\n";
        if (!active()) out<<"none\n";
    } else if (op=="signals" && a.size()<=2) {
        for (auto &p:probes)
            if (a.size()==1 || string(p.name).find(a[1])!=string::npos)
                out<<p.name<<" "<<p.width<<"\n";
    } else if (op=="signal" || (op=="history" && frozen)) {
        unsigned n=1, start=1;
        if (op=="history") {
            n=std::min(used,a.size()>1 ? count(a[1],depth) : 16u);
            start=2;
        } else if (a.size()==1) throw runtime_error("Use signal NAME [NAME ...]");
        std::vector<const Probe*> names;
        for (unsigned i=start;i<a.size();++i) names.push_back(&lookup(a[i]));
        if (names.empty()) for (auto &p:probes) names.push_back(&p);
        out<<"cycle";
        for (auto p:names) out<<" "<<p->name;
        out<<"\n";
        Frame live;
        if (!frozen) { sim.cpu.eval(); live.read(sim); }
        for (unsigned i=n;i;--i) {
            auto &row=frozen ? recent(i-1) : live;
            out<<row.cycle;
            for (auto p:names) out<<" "<<hex(row.get(*p),p->width);
            out<<"\n";
        }
    } else if (op=="cycle" && a.size()<=2) {
        unsigned n=a.size()==1 ? 1 : count(a[1],1000000);
        if (!frozen) {
            remaining=n;
            return "armed cycle "+std::to_string(n)+"\n";
        }
        reason="step";
        while (n-- && !sim.cpu.halted) {
            sim.advance();
            sim.settle();
            if (sample(sim)) break;
        }
        if (sim.cpu.halted) reason="GDB-stop-pending";
        return status(sim);
    } else if (frozen && op=="status" && a.size()==1) return status(sim);
    else if (frozen && (op=="continue" || op=="release") && a.size()==1) {
        if (op=="release") clear();
        resume=true;
        return "resumed\n";
    } else if (frozen) return readout(sim,a);
    else throw runtime_error("Expected trigger EXPR, triggers, clear, signals, signal NAME or cycle N");
    return out.tellp() ? out.str() : "\n";
}

// Physical storage only. Selecting a row is combinational. Both clocks are
// low, so evaluating a selector does not advance time or issue a load.
inline string Capture::readout(Sim &sim,const std::vector<string> &a) {
    auto &cpu=sim.cpu;
    std::ostringstream out;
    if (a[0]=="registers" && a.size()==1) {
        for (unsigned i=0;i<32;++i) out<<"x"<<i<<" "<<hex(i?cpu.gpr[i]:0)<<"\n";
        return out.str();
    }
    auto select=[&](unsigned row) { cpu.tap_addr=row; cpu.eval(); };
    if (a[0]=="memory" && (a.size()==2 || a.size()==3)) {
        unsigned base=integer(a[1],32), n=a.size()==3 ? count(a[2],256) : 1;
        Time end=Time(base)+4*n;
        bool scratch=base>=0x40000000 && end<=0x40008000;
        if ((base&3) || (!scratch && end>sim.mem.ddr.cfg.limit()))
            throw runtime_error("Use an aligned TCM, DDR or SRAM address. No MMIO.");
        for (unsigned i=0;i<n;++i) {
            unsigned addr=base+4*i;
            uint32_t value=0;
            if (scratch) {
                select((addr-0x40000000)/16);
                value=cpu.tap_sram[(addr/4)%4];
            } else if (addr<0x4000) {
                select(addr/4);
                value=cpu.tap_tcm;
            } else {
                for (unsigned j=0;j<4;++j) value|=uint32_t(sim.mem.get(addr+j))<<(8*j);
            }
            out<<hex(addr)<<" "<<hex(value)<<"\n";
        }
    } else if ((a[0]=="pcore" || a[0]=="imu" || a[0]=="xreg") && a.size()==4) {
        unsigned vm=integer(a[1],1), core=integer(a[2],8);
        if (core>=sizeof(cpu.tap_local)/sizeof(cpu.tap_local[0])) throw runtime_error("Invalid core");
        unsigned bits=a[0]=="pcore"?8:a[0]=="xreg"?7:4;
        unsigned row=integer(a[3],bits);
        select((vm<<bits)|row);
        for (unsigned i=0;i<8;++i) {
            if (a[0]=="xreg") out<<i<<" "<<hex(cpu.tap_acc[core][i]);
            else {
                bool imu=a[0]=="imu";
                auto word=imu ? cpu.tap_imu[core][i/2] : cpu.tap_local[core][i/2];
                if (imu) out<<(i<4?"I":"P")<<i%4;
                else out<<i;
                out<<" "<<hex((word>>(16*(i%2))) & (imu?0x1fff:0xffff),16);
            }
            out<<"\n";
        }
    } else throw runtime_error("Unknown command or arguments. See tap.py --help");
    select(0);
    return out.str();
}
} // namespace tap
