#pragma once
// VexRiscv DebugPlugin. All memory accesses use real CPU load/store instructions.
struct Debug {
    Sim &sim;
    Vsim_top &cpu;
    static constexpr uint32_t HALT=1<<17, RESUME=1<<25, STEP=1<<4;
    explicit Debug(Sim &sim):sim(sim),cpu(sim.cpu) {}
    uint32_t command(unsigned address, uint32_t data, bool write=true) {
        cpu.dbg_addr=address;
        cpu.dbg_write=write;
        cpu.dbg_data=data;
        cpu.dbg_valid=1;
        for (int i=0;i<10000;i++) {
            sim.settle();
            bool ready=cpu.dbg_ready;
            sim.tick();
            if (ready) {
                cpu.dbg_valid=0;
                return cpu.dbg_rsp;
            }
        }
        throw std::runtime_error("Debug bus timeout");
    }
    void drain() {
        for (unsigned i=0;i<10000;i++) {
            sim.tick();
            if (cpu.halted && !cpu.busy && i>=3) return;
        }
        throw std::runtime_error("CPU did not halt");
    }
    uint32_t inject(uint32_t instruction) {
        command(4,instruction);
        drain();
        return command(4,0,false);
    }
    void set(unsigned reg,uint32_t value) {
        if (!reg) return;
        inject(((value+0x800)&0xfffff000)|(reg<<7)|0x37); // lui
        inject((value<<20)|(reg<<15)|(reg<<7)|0x13); // addi
    }
    void jump(uint32_t value) {
        auto save=cpu.gpr[5];
        set(5,value);
        inject(0x00028067); // jalr zero,t0,0
        set(5,save);
    }
    void boot() {
        // The generated core powers up at 0x80000000. Halt through reset,
        // let the cache tag initialization complete and set the ELF entry.
        for (int i=0;i<360;i++) command(0,HALT);
        drain();
        jump(0);
    }
};
