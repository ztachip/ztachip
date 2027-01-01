#include "ddr.hpp"
#include <cassert>
#include <iostream>
#include <sstream>

struct Bus {
    unsigned SDRAM_arvalid=0, SDRAM_arready=0, SDRAM_arlen=0, SDRAM_araddr=0, SDRAM_arburst=1, SDRAM_arsize=4;
    unsigned SDRAM_awvalid=0, SDRAM_awready=0, SDRAM_awlen=0, SDRAM_awaddr=0, SDRAM_awburst=1, SDRAM_awsize=4;
    unsigned SDRAM_wready=0, SDRAM_wvalid=0, SDRAM_wstrb=0, SDRAM_wlast=0;
    unsigned SDRAM_rready=0, SDRAM_rvalid=0, SDRAM_rlast=0, SDRAM_bready=0, SDRAM_bvalid=0;
    uint32_t SDRAM_rdata[4]{}, SDRAM_wdata[4]{};
};

static void handshakes() {
    AxiMemory mem(Config{});
    Bus b;
    std::ostringstream beats;
    mem.axi_trace = &beats;
    Time cycle=0;
    auto tick=[&]() {
        mem.drive(b,cycle);
        mem.sample(b,cycle++);
    };
    b.SDRAM_awvalid=b.SDRAM_wvalid=1;
    b.SDRAM_awlen=1;
    b.SDRAM_awaddr=0x4000;
    tick();
    assert(b.SDRAM_awready && !b.SDRAM_wready);
    b.SDRAM_awvalid=0;
    b.SDRAM_wdata[0]=0x11223344;
    b.SDRAM_wstrb=5;
    tick();
    assert(b.SDRAM_wready && !b.SDRAM_bvalid);
    b.SDRAM_wdata[3]=0xaabbccdd;
    b.SDRAM_wstrb=0xf000;
    b.SDRAM_wlast=1;
    tick();
    b.SDRAM_wvalid=0;
    assert(mem.strobed_bytes==6 && !b.SDRAM_bvalid);
    b.SDRAM_arvalid=1;
    b.SDRAM_araddr=0x4000;
    b.SDRAM_arlen=1;
    tick();
    assert(b.SDRAM_arready);
    b.SDRAM_arvalid=0;
    for (int i=0;i<100 && !b.SDRAM_rvalid;i++) tick();
    assert(b.SDRAM_bvalid && b.SDRAM_rvalid && !b.SDRAM_rlast);
    mem.put(0x4000,0xff);
    for (int i=0;i<5;i++) {
        tick();
        assert(b.SDRAM_rvalid && b.SDRAM_bvalid && !b.SDRAM_rlast && b.SDRAM_rdata[0]==0x00220044);
    }
    // No read was accepted during the five cycles of backpressure.
    assert(beats.str()=="1,W,16384,5\n2,W,16400,61440\n");
    const auto first_read = cycle;
    b.SDRAM_bready=b.SDRAM_rready=1;
    tick();
    tick();
    assert(!b.SDRAM_bvalid && b.SDRAM_rvalid && b.SDRAM_rlast && b.SDRAM_rdata[3]==0xaabbccdd);
    tick();
    assert(!b.SDRAM_rvalid && mem.read_bytes==32);
    const auto expected = "1,W,16384,5\n2,W,16400,61440\n" +
        std::to_string(first_read) + ",R,16384,65535\n" +
        std::to_string(first_read+1) + ",R,16400,65535\n";
    assert(beats.str()==expected);
    b.SDRAM_rready=0;
    b.SDRAM_arlen=0;
    b.SDRAM_arvalid=1;
    for (int i=0;i<8;i++) { tick(); assert(b.SDRAM_arready); }
    tick();
    assert(!b.SDRAM_arready);
}

static void invalid() {
    for (int i=0;i<5;i++) {
        AxiMemory mem(Config{});
        Bus b;
        b.SDRAM_arvalid=1;
        if (i==0) b.SDRAM_araddr=1;
        if (i==1) b.SDRAM_araddr=0x10000000;
        if (i==2) b.SDRAM_arburst=0;
        if (i==3) b.SDRAM_arsize=2;
        if (i==4) { b.SDRAM_araddr=4080; b.SDRAM_arlen=1; mem.strict=true; }
        mem.drive(b,0);
        try { mem.sample(b,0); assert(false); }
        catch (const std::runtime_error &) {}
    }
}

static Time stream(unsigned width,unsigned rate) {
    Config cfg;
    cfg.width=width;
    cfg.rate(rate);
    AxiMemory mem(cfg);
    Bus b;
    b.SDRAM_arvalid=b.SDRAM_rready=1;
    b.SDRAM_arlen=7;
    constexpr unsigned bytes=65536;
    for (Time cycle=0;cycle<50000;cycle++) {
        mem.drive(b,cycle);
        mem.sample(b,cycle);
        if (b.SDRAM_arvalid && b.SDRAM_arready) {
            b.SDRAM_araddr+=128;
            if (b.SDRAM_araddr==bytes) b.SDRAM_arvalid=0;
        }
        if (mem.read_bytes==bytes) {
            double mb=double(bytes)*cfg.soc_mhz()/(cycle+1);
            assert(mb<=std::min(16.0*cfg.soc_mhz(),cfg.mt()*width/8));
            assert(mem.ddr.refreshes>0);
            std::cout<<rate<<" MT/s x"<<width<<"  64 KiB sequential read "<<mb<<" MB/s\n";
            return cycle+1;
        }
    }
    throw std::runtime_error("Stream timed out");
}

// Hold the memory timings fixed and check a known refresh edge for
// each SoC rate. The stream sweep below uses the configured clock.
static void timing(unsigned soc_hz, Time refresh) {
    Config cfg;
    cfg.soc_hz=soc_hz;
    Ddr d(cfg);
    auto cold=d.burst(0,0,false);
    auto hit=d.burst(100,16,false)-100;
    auto conflict=d.burst(200,16384,false)-200;
    assert(hit<cold && cold<conflict);
    assert(d.hits==1 && d.conflicts==1 && d.misses==1);
    d.burst(300,16384,true);
    auto turn=d.burst(300,16384,false)-300;
    assert(turn>cold && d.turns==2);
    d.advance(refresh-1);
    assert(d.refreshes==0);
    d.advance(refresh);
    assert(d.refreshes==1 && d.burst(refresh,16384,false)-refresh>cold);
    assert(d.misses==2);
}

int main() {
    // 7800 ns at each frequency, rounded up to a whole SoC cycle.
    timing(62500000,488);
    timing(100000000,780);
    timing(125000000,975);
    handshakes();
    invalid();
    auto slow=stream(16,400);
    auto x16=stream(16,800);
    auto x32=stream(32,800);
    auto x64=stream(64,1600);
    // At low frequencies the 128-bit AXI channel can saturate before
    // even x16 DDR. More DRAM bandwidth then gives the same throughput.
    assert(slow>=x16 && x16>=x32 && x64>0);
    if (Config{}.soc_hz>=100000000) assert(slow>x16 && x16>x32);
    std::cout<<"PASS DDR timing and AXI handshakes\n";
}
