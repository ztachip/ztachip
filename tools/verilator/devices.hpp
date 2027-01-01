// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "build/rtl_clock.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>

// Standalone kernel GPIO and serial pins.
// All simulated time is advanced by Sim::advance, including UART bit timing.
class Devices {
    // Match the integer baud divider in uart.vhd, even during DDR sweeps.
    static constexpr unsigned ticks=ZTA_RTL_CLOCK_HZ/115200;
    std::string dir;
    std::ifstream input;
    std::ofstream output;
    unsigned leds=16, bits=0, tx=0, rx=0;
    Time send_at=0, sample_at=0;
    bool receiving=false, idle_seen=false;
    unsigned received=0;

    unsigned control(const char *name) const {
        unsigned value=0;
        std::ifstream(dir+name)>>value;
        return value;
    }
    void publish(const std::string &name,const std::string &data) {
        auto file=dir+name;
        std::ofstream out;
        out.exceptions(std::ios::failbit|std::ios::badbit);
        out.open(file+".tmp",std::ios::binary);
        out.write(data.data(),data.size());
        out.close();
        if (std::rename((file+".tmp").c_str(),file.c_str()))
            throw std::runtime_error("Could not publish "+file);
    }
public:
    static constexpr unsigned frame_ticks=10*ticks;  // 8N1
    bool console=false;
    Devices() {
        auto root=std::getenv("ZTA_SIM_DEVICES");
        if (!root || !*root) return;
        dir=std::string(root)+"/";
        input.open(dir+"uart.in",std::ios::binary);
        output.open(dir+"uart.out",std::ios::binary);
        if (!input || !output) throw std::runtime_error("Cannot open simulated UART");
    }
    bool enabled() const { return !dir.empty(); }
    void drive(Vsim_top &cpu,Time now) {
        if ((now&1023)==0) {
            cpu.buttons=control("button")&15;
        }
        if (now<send_at) return;
        if (!bits) {
            input.clear();
            int ch=input.get();
            if (ch<0) { send_at=now+512; return; }
            rx=(1u<<9)|(unsigned(ch)<<1); // start bit, data LSB first, stop bit
            bits=10;
        }
        cpu.serial_rx=rx&1;
        rx>>=1;
        --bits;
        send_at=now+ticks;
    }
    void sample(const Vsim_top &cpu,Time now) {
        if (cpu.led!=leds) {
            leds=cpu.led;
            publish("led",std::to_string(leds)+"\n");
            if (console) std::fprintf(stderr,"LED 0x%x\n",leds);
        }
        if (!receiving) {
            // The RTL output starts low at power-up. Only a falling edge
            // after idle can start a character, including a genuine NUL.
            if (cpu.serial_tx) idle_seen=true;
            if (cpu.serial_tx || !idle_seen) return;
            idle_seen=false;
            receiving=true;
            tx=received=0;
            sample_at=now+ticks+ticks/2;
        } else if (now>=sample_at) {
            if (received==8) {
                if (cpu.serial_tx) {
                    if (console) {
                        std::putchar(tx);
                        std::fflush(stdout);
                    } else output.put(char(tx)).flush();
                    idle_seen=true;
                }
                receiving=false;
            } else {
                tx|=unsigned(cpu.serial_tx)<<received++;
                sample_at+=ticks;
            }
        }
    }
};
