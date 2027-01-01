#include "Vsim_top.h"
#include "ddr.hpp"
#include "devices.hpp"
#include <cstring>
#include <elf.h>
#include <fstream>
#include <iostream>
#include <string>
#include <iomanip>
#include "../../SW/base/config.h"

#if MAIN_CLOCK_HZ != ZTA_RTL_CLOCK_HZ
#warning "SW/base/config.h MAIN_CLOCK_HZ differs from HW/src/config.vhd main_clock_c. HW-sim uses the VHDL clock."
#endif

static std::array<uint32_t,4096> tcm{};
extern "C" int tcm_word(int i) { return tcm.at(i); }

extern "C" int fp32(int x,int y,int op) {
    static_assert(sizeof(float)==4 && sizeof(int)==4);
    float a,b;
    std::memcpy(&a,&x,4);
    std::memcpy(&b,&y,4);
    float z=op==2 ? a*b : op==1 ? a-b : a+b;
    std::memcpy(&x,&z,4);
    return x;
}

// Machine words of smoke.S so the default test needs no cross compiler.
static void smoke(AxiMemory &mem) {
    tcm[0]=0x000042b7;
    tcm[1]=0x00028067;
    uint32_t address=0x4000;
    for (uint32_t word : std::initializer_list<uint32_t>{
        0x000104B7,0x12345937,0x67890913,0x0124A023,0x000129B7,0x0009AA03,
        0x0004AA83,0x032A9A63,0x80002337,0xC0030313,0x00032383,0x07F00E13,
        0x03C39063,0x00432383,0x0103D393,0x00006E37,0xA33E0E13,0x01C39663,
        0x00A00393,0x0080006F,0x00F00393,0xC0000337,0x00732023,0x0000006F})
        for (int i=0;i<4;i++) mem.put(address++,word>>(8*i));
}

static void load_elf(const std::string &path,AxiMemory &mem) {
    std::ifstream in(path,std::ios::binary|std::ios::ate);
    if (!in) throw std::runtime_error("Cannot open "+path);
    const Time length=in.tellg();
    auto read=[&](Time offset,void *p,size_t n) {
        if (offset+n>length || !in.seekg(offset).read(static_cast<char*>(p),n))
            throw std::runtime_error("Truncated ELF");
    };
    Elf32_Ehdr e;
    read(0,&e,sizeof e);
    if (std::memcmp(e.e_ident,ELFMAG,SELFMAG) || e.e_ident[EI_CLASS]!=ELFCLASS32 ||
        e.e_ident[EI_DATA]!=ELFDATA2LSB || e.e_machine!=EM_RISCV || e.e_type!=ET_EXEC ||
        e.e_phentsize!=sizeof(Elf32_Phdr) || e.e_entry!=0)
        throw std::runtime_error("Need a little-endian RV32 executable with reset entry at zero");
    bool boot=false;
    for (unsigned i=0;i<e.e_phnum;i++) {
        Elf32_Phdr p;
        read(e.e_phoff+i*sizeof p,&p,sizeof p);
        if (p.p_type!=PT_LOAD) continue;
        if (Time(p.p_paddr)+p.p_memsz>mem.ddr.cfg.limit() || p.p_filesz>p.p_memsz ||
            Time(p.p_offset)+p.p_filesz>length || p.p_vaddr!=p.p_paddr)
            throw std::runtime_error("Invalid or out-of-range ELF segment");
        if (p.p_paddr==0 && p.p_filesz>=4) boot=true;
        // Both TCM and unallocated memory pages start at zero.
        for (unsigned pos=0;pos<p.p_filesz;) {
            uint8_t block[4096];
            unsigned n=std::min(4096u,p.p_filesz-pos);
            read(Time(p.p_offset)+pos,block,n);
            for (unsigned j=0;j<n;j++) {
                uint32_t a=p.p_paddr+pos+j;
                if (a<sizeof tcm) reinterpret_cast<uint8_t*>(tcm.data())[a]=block[j];
                else mem.put(a,block[j]);
            }
            pos+=n;
        }
    }
    if (!boot) throw std::runtime_error("Missing TCM reset vector");
}

struct Sim {
    Vsim_top cpu;
    AxiMemory mem;
    Devices devices;
    std::ofstream axi_log;
    void capture_axi(bool enabled) {
        if (!axi_log.is_open()) return;
        mem.axi_trace = enabled ? &axi_log : nullptr;
        if (!enabled) axi_log.flush();
    }
    Time cycles=0;
    explicit Sim(Config cfg):mem(cfg) {}
    ~Sim() { cpu.final(); }
    void settle() {
        mem.drive(cpu,cycles);
        cpu.eval();
    }
    void tick() { settle(); advance(); }
    void advance() {
        if (cpu.reset_n) {
            mem.sample(cpu,cycles);
            if (devices.enabled()) devices.sample(cpu,cycles);
        }
        // Clocks rise together. Two fast edges per main clock.
        cpu.clk=1; cpu.clk2=1; cpu.eval();
        cpu.clk2=0; cpu.eval();
        cpu.clk=0; cpu.clk2=1; cpu.eval();
        cpu.clk2=0; cpu.eval();
        ++cycles;
        if (devices.enabled() && cpu.reset_n) devices.drive(cpu,cycles);
    }
    void reset() {
        cpu.buttons=0;
        cpu.serial_rx=1;
        cpu.tap_addr=0;
        cpu.clk=cpu.clk2=cpu.reset_n=cpu.bp_enable=cpu.dbg_valid=0;
        // Assert asynchronous resets before the first rising edge. The UART
        // transmitter must observe an empty FIFO on its first idle sample.
        cpu.reset_n=1; cpu.eval();
        cpu.reset_n=0; cpu.eval();
        for (int i=0;i<16;i++) tick();
        // Match the free-running PCORE trace counter (cycle 0 at reset release).
        mem.axi_origin=cycles;
        cpu.reset_n=1;
    }
    void stats() {
        auto &d=mem.ddr;
        std::cout<<"Cycles "<<cycles<<"  PC 0x"<<std::hex<<cpu.pc<<"  LED 0x"<<unsigned(cpu.led)
                 <<std::dec<<"  AXI read/write "<<mem.read_bytes<<"/"<<mem.write_bytes<<" bytes\n"
                 <<"DDR hits "<<d.hits<<"  closed "<<d.misses<<"  conflicts "<<d.conflicts
                 <<"  turns "<<d.turns<<"  refreshes "<<d.refreshes<<"\n";
        if (mem.crossings) std::cout<<"AXI bursts crossing a 4 KiB boundary: "<<mem.crossings<<"\n";
    }
};

#include "debug.hpp"
#include "gdb.hpp"

int main(int argc,char **argv) try {
    Config cfg;
    std::string elf,axi_path,profile="ghrd";
    Time cycles=10000;
    unsigned port=0,cl=cfg.cl,cwl=cfg.cwl;
    bool set_cl=false,set_cwl=false;
    bool verbose=false, strict=false, repeat=false;
    for (int i=1;i<argc;i++)
        if (std::string(argv[i])=="--profile" && i+1<argc) profile=argv[++i];
    if (profile=="gen1") cfg.gen1();
    else if (profile!="ghrd") throw std::runtime_error("Unknown profile "+profile);
    for (int i=1;i<argc;i++) {
        std::string opt=argv[i];
        if (opt=="--run-kernel") { repeat=true; continue; }
        if (opt=="--strict-axi") { strict=true; continue; }
        if (opt=="--verbose") { verbose=true; continue; }
        if (opt=="--help") {
            std::cout<<"zta-sim [--elf FILE] [--gdb PORT] [--cycles N|--run-kernel] [--verbose] [--strict-axi]\n"
                       "  [--profile ghrd|gen1] [--ddr-mt 400..1600] [--ddr-width 16|32|64]\n"
                       "  [--ddr-mib N] [--cl N] [--cwl N] [--trfc-ns N] [--trefi-ns N]\n"
                       "  [--trcd-ps N] [--trp-ps N] [--tras-ps N] [--twr-ps N]\n"
                       "  [--soc-mhz N] [--controller-cycles N] [--axi-trace FILE]\n";
            return 0;
        }
        if (++i==argc) throw std::runtime_error("Missing value for "+opt);
        std::string val=argv[i];
        if (opt=="--profile") continue;
        if (opt=="--axi-trace") { axi_path=val; continue; }
        if (opt=="--elf") { elf=val; continue; }
        if (val.empty() || val.find_first_not_of("0123456789")!=std::string::npos)
            throw std::runtime_error("Expected unsigned decimal number for "+opt);
        auto n=std::stoull(val);
        if (n>UINT32_MAX) throw std::runtime_error("Option out of range");
        if (opt=="--cycles" && n) cycles=n;
        else if (opt=="--gdb" && n && n<=65535) port=n;
        else if (opt=="--ddr-width") cfg.width=n;
        else if (opt=="--ddr-mt") cfg.rate(n);
        else if (opt=="--ddr-mib") cfg.mib=n;
        else if (opt=="--cl") { cl=n; set_cl=true; }
        else if (opt=="--cwl") { cwl=n; set_cwl=true; }
        else if (opt=="--trfc-ns") cfg.rfc_ns=n;
        else if (opt=="--trefi-ns") cfg.refi_ns=n;
        else if (opt=="--trcd-ps") cfg.rcd_ps=n;
        else if (opt=="--trp-ps") cfg.rp_ps=n;
        else if (opt=="--tras-ps") cfg.ras_ps=n;
        else if (opt=="--twr-ps") cfg.wr_ps=n;
        else if (opt=="--soc-mhz" && n>=1 && n<=1000) cfg.soc_hz=n*1000000;
        else if (opt=="--controller-cycles") cfg.controller=n;
        else throw std::runtime_error("Invalid option or value "+opt+" "+val);
    }
    if (set_cl) cfg.cl=cl;
    if (set_cwl) cfg.cwl=cwl;
    cfg.check();
    std::cout<<"RTL clock "<<ZTA_RTL_CLOCK_HZ<<" Hz\n";
    std::cout<<"DDR3 "<<cfg.mt()<<" MT/s x"<<cfg.width<<"  "<<cfg.mib<<" MiB  CL"<<cfg.cl
             <<" CWL"<<cfg.cwl<<"  peak "<<cfg.mt()*cfg.width/8<<" MB/s"
             <<"  AXI 128-bit "<<std::setprecision(10)<<cfg.soc_mhz()<<" MHz\n";
    Sim sim(cfg);
    if (repeat && (elf.empty() || port || !sim.devices.enabled()))
        throw std::runtime_error("Use make run with a standalone kernel");
    sim.devices.console=repeat;
    sim.mem.verbose=verbose;
    sim.mem.strict=strict;
    if (elf.empty()) smoke(sim.mem);
    else load_elf(elf,sim.mem);
    if (!axi_path.empty()) {
        sim.axi_log.exceptions(std::ios::failbit | std::ios::badbit);
        sim.axi_log.open(axi_path);
        // Report the resolved model settings, including any clock override.
        std::ofstream settings;
        settings.exceptions(std::ios::failbit | std::ios::badbit);
        settings.open(axi_path + ".json");
        settings << "{\"soc_mhz\":" << std::setprecision(10) << cfg.soc_mhz() << ",\"ddr_width\":" << cfg.width
                 << ",\"ddr_mt\":" << cfg.mt() << "}\n";
        settings.close();
        sim.axi_log << "cycle,channel,address,strobe\n";
    }
    sim.reset();
    Debug debug(sim); debug.boot();
    if (port) serve(sim,port);
    else {
        sim.capture_axi(true);
        debug.command(0,Debug::RESUME);
        unsigned prev=~0u;
        const Time end=sim.cycles+cycles;
        while (repeat || sim.cycles<end) {
            if (repeat && sim.cpu.led == 15) {
                // FAIL is queued before the LED write. Wait for a full idle
                // character so the UART monitor sees the last stop bit.
                // Bound the wait by the 256-byte FIFO plus the shift register.
                constexpr unsigned frame = Devices::frame_ticks;
                unsigned idle = 0;
                for (unsigned n = 0; idle < frame && n < 258 * frame; ++n) {
                    sim.tick();
                    idle = sim.cpu.serial_tx ? idle + 1 : 0;
                }
                return 1;
            }
            sim.tick();
            if (verbose && prev!=sim.cpu.pc) {
                std::printf("%llu pc=%08x\n",(unsigned long long)sim.cycles,sim.cpu.pc);
                prev=sim.cpu.pc;
            }
            if (elf.empty() && sim.cpu.led) break;
        }
    }
    sim.capture_axi(false);
    sim.stats();
    if (!port && elf.empty()) {
        bool ok=sim.cpu.led==10 && sim.mem.write_bytes>=16 && sim.mem.read_bytes>=32;
        for (unsigned i=0;i<4;i++) ok &= sim.mem.get(0x10000+i)==((0x12345678u>>(8*i))&255);
        std::cout<<(ok?"PASS":"FAIL")<<" VexRiscv TCM, DDR, DP status and GPIO\n";
        return ok ? 0 : 1;
    }
    return 0;
} catch (const std::exception &e) {
    std::cerr<<"zta-sim: "<<e.what()<<"\n";
    return 1;
}
