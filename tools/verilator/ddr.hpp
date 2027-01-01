// DDR3 timing at the memory controller boundary. Time is in DRAM clocks (CK).
#pragma once
#include "build/rtl_clock.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <ostream>
#include <stdexcept>
#include <unordered_map>
#include <cstdio>

using Time = uint64_t;
struct Config {
    // GHRD/mig.prj: x16, 3 ns CK, CL5/CWL5, 14 row and 10 column bits.
    unsigned width = 16, period_ps = 3000, mib = 256, cl = 5, cwl = 5;
    unsigned rfc_ns = 160, refi_ns = 7800, soc_hz = ZTA_RTL_CLOCK_HZ, controller = 3;
    unsigned rcd_ps = 13500, rp_ps = 13500, ras_ps = 36000, wr_ps = 15000;
    void gen1() {
        width = 32; period_ps = 2500; mib = 1024; cl = 6; cwl = 5; rfc_ns = 260;
    }
    void rate(unsigned mt) {
        if (mt < 400 || mt > 1600) throw std::runtime_error("DDR rate must be 400..1600 MT/s");
        period_ps = (2000000 + mt/2) / mt;
        cl = std::max(5u,(13500 + period_ps-1) / period_ps);
        cwl = mt <= 800 ? 5 : mt <= 1066 ? 6 : mt <= 1333 ? 7 : 8;
    }
    void check() const {
        if ((width != 16 && width != 32 && width != 64) || mib < 1 || mib > 1024 ||
            soc_hz < 1000000 || soc_hz > 1000000000 || cl < 4 || cl > 31 || cwl < 4 || cwl > 31 ||
            rfc_ns < 1 || rfc_ns > 2000 || controller > 1000 ||
            refi_ns < 2500 || refi_ns > 100000 || !rcd_ps || !rp_ps || !ras_ps || !wr_ps ||
            std::max({rcd_ps,rp_ps,ras_ps,wr_ps}) > 100000)
            throw std::runtime_error("Invalid DDR geometry, timing or SoC frequency");
    }
    Time limit() const { return Time(mib)<<20; }
    double soc_mhz() const { return soc_hz / 1000000.0; }
    double mt() const { return 2000000.0 / period_ps; }
};

class Ddr {
    struct Bank {
        int row = -1;
        Time precharge = 0;
    };
    std::array<Bank,8> banks{};
    std::deque<Time> activations;
    Time cmd = 0, data_end = 0, column = 0, next_refresh;
    bool last_write = false;
    Time ck(unsigned ps) const { return (ps + cfg.period_ps-1)/cfg.period_ps; }
    // Round up to the next edge in either domain. Hz preserves fractional
    // MHz clocks. Widen before multiplying so long replays cannot wrap.
    static constexpr Time ps_per_second = 1000000000000ULL;
    static Time scale(Time t, Time mul, Time div) {
        return (__uint128_t(t)*mul+div-1)/div;
    }
    Time from_soc(Time cycle) const {
        return scale(cycle,ps_per_second,Time(cfg.period_ps)*cfg.soc_hz);
    }
    Time to_soc(Time t) const {
        return scale(t,Time(cfg.period_ps)*cfg.soc_hz,ps_per_second);
    }

    void refresh(Time now) {
        while (next_refresh <= now) {
            Time start = std::max({cmd, next_refresh, data_end});
            bool open = false;
            for (auto &b : banks) {
                if (b.row >= 0) {
                    open = true;
                    start = std::max(start,b.precharge);
                    b.row = -1;
                }
            }
            cmd = start + (open ? ck(cfg.rp_ps) : 0) + ck(cfg.rfc_ns*1000);
            next_refresh += ck(cfg.refi_ns*1000);
            ++refreshes;
        }
    }
public:
    const Config cfg;
    Time hits=0, misses=0, conflicts=0, refreshes=0, turns=0;
    explicit Ddr(Config config):cfg(config) {
        cfg.check();
        next_refresh = ck(cfg.refi_ns*1000);
    }
    void advance(Time cycle) { refresh(from_soc(cycle)); }

    // One physical BL8 burst transfers width bytes in four clocks.
    // ROW_BANK_COLUMN mapping, 1024 columns per row and 8 banks.
    Time burst(Time cycle, uint32_t address, bool write) {
        Time now = from_soc(cycle + cfg.controller);
        refresh(std::max(now, cmd));
        Time t = std::max(cmd,now);
        unsigned page = address / (1024*(cfg.width/8));
        Bank &b = banks[page%8];
        int row = page/8;
        if (b.row != row) {
            if (b.row >= 0) {
                t = std::max(t,b.precharge) + ck(cfg.rp_ps); // PRE, tRP
                ++conflicts;
            } else ++misses;
            if (!activations.empty())
                t = std::max(t,activations.back()+std::max<Time>(4,ck(7500))); // tRRD
            if (activations.size()==4) {
                t = std::max(t,activations.front()+ck(45000)); // tFAW
                activations.pop_front();
            }
            activations.push_back(t); // ACT
            b.row = row;
            b.precharge = t + ck(cfg.ras_ps); // tRAS
            t += ck(cfg.rcd_ps); // tRCD
        } else ++hits;
        // One shared data bus. Leave two idle CK at read-to-write turnaround.
        t = std::max(t,column);
        auto latency = write ? cfg.cwl : cfg.cl;
        if (data_end && last_write != write) {
            ++turns;
            if (last_write) t = std::max(t,data_end + std::max<Time>(4,ck(7500))); // tWTR
            else if (t+latency < data_end+2) t = data_end+2-latency;
        }
        cmd = t+1;
        column = t+4; // tCCD
        data_end = t + latency + 4;
        last_write = write;
        b.precharge = std::max(b.precharge,write ? data_end + ck(cfg.wr_ps) :
                                  t + std::max<Time>(4,ck(7500))); // tWR / tRTP
        return to_soc(data_end);
    }
};

class AxiMemory {
    static constexpr unsigned beat = 16, depth = 8;
    using Words = std::array<uint32_t,4>;
    struct Read { Words data; Time ready; uint32_t addr; bool last; };
    struct Write { uint32_t addr; unsigned left; };
    std::unordered_map<uint32_t,std::array<uint8_t,4096>> pages;
    std::deque<Read> reads;
    std::deque<Write> writes;
    std::deque<Time> replies;
    unsigned outstanding = 0;
    void validate(uint32_t a,unsigned count,unsigned size,unsigned burst) {
        // Some accelerator transfers span a 4 KiB boundary. Split for DRAM
        // timing at each BL8 boundary, retaining the original AXI RLAST.
        if ((a&4095)+beat*count>4096) {
            ++crossings;
            if (strict || crossings==1) {
                char msg[120];
                std::snprintf(msg,sizeof msg,"AXI burst at 0x%08x crosses 4 KiB boundary (%u beats)",a,count);
                if (strict) throw std::runtime_error(msg);
                std::fprintf(stderr,"Warning: %s\n",msg);
            }
        }
        if ((a & 15) || burst!=1 || size!=4 ||
            Time(a)+beat*count>ddr.cfg.limit()) {
            char msg[160];
            std::snprintf(msg,sizeof msg,"Expected in-range aligned 128-bit INCR burst, got "
                          "addr=%08x beats=%u size=%u burst=%u",a,count,size,burst);
            throw std::runtime_error(msg);
        }
    }
public:
    Ddr ddr;
    Time read_bytes=0, write_bytes=0, strobed_bytes=0;
    Time crossings=0;
    // Trace accepted AXI data beats only. A simultaneous read and write
    // produce two rows with the same cycle. Stalled beats produce none.
    std::ostream *axi_trace=nullptr;
    Time axi_origin=0;
    bool verbose=false, strict=false;
    explicit AxiMemory(Config cfg):ddr(cfg) {}
    uint8_t get(uint32_t a) const {
        auto p = pages.find(a>>12);
        return p == pages.end() ? 0 : p->second[a&4095];
    }
    void put(uint32_t a,uint8_t v) {
        if (a >= ddr.cfg.limit()) throw std::runtime_error("DDR address out of range");
        pages[a>>12][a&4095]=v;
    }

    // Drive before the edge. The head stays unchanged during R/B backpressure.
    template<class Bus> void drive(Bus &s, Time now) const {
        s.SDRAM_arready = outstanding < depth;
        s.SDRAM_awready = writes.size()+replies.size() < depth;
        s.SDRAM_wready = !writes.empty();
        s.SDRAM_bvalid = !replies.empty() && replies.front() <= now;
        s.SDRAM_rvalid = !reads.empty() && reads.front().ready <= now;
        s.SDRAM_rlast = s.SDRAM_rvalid && reads.front().last;
        for (unsigned i=0;i<4;i++)
            s.SDRAM_rdata[i] = s.SDRAM_rvalid ? reads.front().data[i] : 0;
    }

    // Sample already settled AXI signals just before the rising edge.
    template<class Bus> void sample(const Bus &s, Time now) {
        ddr.advance(now);
        if (s.SDRAM_bvalid && s.SDRAM_bready) replies.pop_front();
        if (s.SDRAM_rvalid && s.SDRAM_rready) {
            if (axi_trace)
                *axi_trace << (now-axi_origin) << ",R," << reads.front().addr << ",65535\n";
            if (reads.front().last) --outstanding;
            reads.pop_front();
            read_bytes += beat;
        }
        if (s.SDRAM_awvalid && s.SDRAM_awready) {
            unsigned n=s.SDRAM_awlen+1u;
            validate(s.SDRAM_awaddr,n,s.SDRAM_awsize,s.SDRAM_awburst);
            if (verbose) std::printf("%llu AW %08x x%u\n",(unsigned long long)now,s.SDRAM_awaddr,n);
            writes.push_back({s.SDRAM_awaddr,n});
        }
        if (s.SDRAM_wvalid && s.SDRAM_wready) {
            auto &w=writes.front();
            if (bool(s.SDRAM_wlast) != (w.left==1)) throw std::runtime_error("AXI WLAST mismatch");
            for (unsigned i=0;i<beat;i++) if ((s.SDRAM_wstrb>>i)&1) {
                put(w.addr+i,s.SDRAM_wdata[i/4]>>(8*(i%4)));
                ++strobed_bytes;
            }
            if (axi_trace)
                *axi_trace << (now-axi_origin) << ",W," << w.addr << ',' << unsigned(s.SDRAM_wstrb) << '\n';
            write_bytes += beat;
            uint32_t a=w.addr;
            w.addr += beat;
            if (!--w.left || w.addr%ddr.cfg.width==0) {
                auto done=ddr.burst(now,a,true);
                if (!w.left) {
                    replies.push_back(done);
                    writes.pop_front();
                }
            }
        }
        // Read snapshots include all previously accepted W beats, even if B
        // is still pending. The buffer also prevents changes under R stalls.
        if (s.SDRAM_arvalid && s.SDRAM_arready) {
            uint32_t a=s.SDRAM_araddr;
            unsigned n=s.SDRAM_arlen+1u;
            validate(a,n,s.SDRAM_arsize,s.SDRAM_arburst);
            if (verbose) std::printf("%llu AR %08x x%u\n",(unsigned long long)now,a,n);
            ++outstanding;
            Time done=0;
            for (unsigned i=0;i<n;i++,a+=beat) {
                if (i==0 || a%ddr.cfg.width==0) done=ddr.burst(now,a,false);
                Read r{{},done,a,i+1==n};
                for (unsigned j=0;j<beat;j++) r.data[j/4] |= uint32_t(get(a+j))<<(8*(j%4));
                reads.push_back(r);
            }
        }
    }
};
