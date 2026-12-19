//----------------------------------------------------------------------------
// Copyright [2014] [Ztachip Technologies Inc]
//
// Author: Vuong Nguyen
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//----------------------------------------------------------------------------
//----------
//-- This module implements dual-port ram with byte-enable for Xilinx
//----------

module DPRAM_BE
   #(parameter
        numwords_a=32,
        numwords_b=32,
        widthad_a=32,
        widthad_b=32,
        width_a=32,
        width_b=32
    )
    (
        input [widthad_a-1:0] address_a,
        input [width_a/8-1:0] byteena_a,
        input clock0,
        input [width_a-1:0] data_a,
        output [width_b-1:0] q_b,
        input wren_a,
        input [widthad_b-1:0] address_b
    );

// XREG has 32 accumulator bytes and two independently enabled result
// bytes. A 272-bit byte-write RAM costs an extra RAMB18 per PCORE.
// Keep the accumulator in the existing XPM and map just the last two
// bytes to LUTRAM. Leave all other shapes, including the 2x RAM, alone.
localparam SPLIT_XREG = (numwords_a == 256 && numwords_b == 256 &&
                         widthad_a == 8 && widthad_b == 8 &&
                         width_a == 272 && width_b == 272);
localparam XPM_WRITE_WIDTH = SPLIT_XREG ? 256 : width_a;
localparam XPM_READ_WIDTH  = SPLIT_XREG ? 256 : width_b;

generate
if (SPLIT_XREG) begin : xreg_result
    // As in simulation/DPRAM_BE.vhd, sample the read address at the
    // clock edge. A same-address write updates only the enabled bytes.
    reg [7:0] rd_addr = 8'b0;
    always @(posedge clock0)
        rd_addr <= address_b;

    genvar lane;
    for (lane = 0; lane < 2; lane = lane + 1) begin : result_byte
        (* ram_style = "distributed" *) reg [7:0] mem [0:255];
        integer i;
        initial begin
            for (i = 0; i < 256; i = i + 1)
                mem[i] = 8'b0;
        end

        always @(posedge clock0)
            if (wren_a && byteena_a[32+lane])
                mem[address_a] <= data_a[256+8*lane +: 8];

        assign q_b[256+8*lane +: 8] = mem[rd_addr];
    end
end
endgenerate

xpm_memory_sdpram #(
    .ADDR_WIDTH_A(widthad_a), // DECIMAL
    .ADDR_WIDTH_B(widthad_b), // DECIMAL
    .AUTO_SLEEP_TIME(0), // DECIMAL
    .BYTE_WRITE_WIDTH_A(8), // DECIMAL
    .CASCADE_HEIGHT(0), // DECIMAL
    .CLOCKING_MODE("common_clock"), // String
    .ECC_MODE("no_ecc"), // String
    .MEMORY_INIT_FILE("none"), // String
    .MEMORY_INIT_PARAM("0"), // String
    .MEMORY_OPTIMIZATION("true"), // String
    .MEMORY_PRIMITIVE("auto"), // String
    .MEMORY_SIZE(numwords_a*XPM_WRITE_WIDTH), // DECIMAL
    .MESSAGE_CONTROL(0), // DECIMAL
    .READ_DATA_WIDTH_B(XPM_READ_WIDTH), // DECIMAL
    .READ_LATENCY_B(1), // DECIMAL
    .READ_RESET_VALUE_B("0"), // String
    .RST_MODE_A("SYNC"), // String
    .RST_MODE_B("SYNC"), // String
    .SIM_ASSERT_CHK(0), // DECIMAL; 0=disable simulation messages, 1=enable simulation messages
    .USE_EMBEDDED_CONSTRAINT(0), // DECIMAL
    .USE_MEM_INIT(1), // DECIMAL
    .USE_MEM_INIT_MMI(0), // DECIMAL
    .WAKEUP_TIME("disable_sleep"), // String
    .WRITE_DATA_WIDTH_A(XPM_WRITE_WIDTH), // DECIMAL
    .WRITE_MODE_B("no_change"), // String
    .WRITE_PROTECT(1) // DECIMAL
)
xpm_memory_sdpram_inst
(
    .dbiterrb(),     // 1-bit output: Status signal to indicate double bit error occurrence
    .doutb(q_b[XPM_READ_WIDTH-1:0]),         // READ_DATA_WIDTH_B-bit output: Data output for port B read operations.
    .sbiterrb(),     // 1-bit output: Status signal to indicate single bit error occurrence
    .addra(address_a),   // ADDR_WIDTH_A-bit input: Address for port A write operations.
    .addrb(address_b),   // ADDR_WIDTH_B-bit input: Address for port B read operations.
    .clka(clock0),       // 1-bit input: Clock signal for port A. Also clocks port B when
    .clkb(clock0),       // 1-bit input: Clock signal for port B when parameter CLOCKING_MODE is
                          // "independent_clock". Unused when parameter CLOCKING_MODE is
                          // "common_clock".
    .dina(data_a[XPM_WRITE_WIDTH-1:0]),       // WRITE_DATA_WIDTH_A-bit input: Data input for port A write operations.
    .ena(wren_a),        // 1-bit input: Memory enable signal for port A. Must be high on clock
    .enb(1),           // 1-bit input: Memory enable signal for port B. Must be high on clock
    .injectdbiterra(0), // 1-bit input: Controls double bit error injection on input data when
                           // ECC enabled (Error injection capability is not available in
                           // "decode_only" mode).
    .injectsbiterra(0), // 1-bit input: Controls single bit error injection on input data when
                           // ECC enabled (Error injection capability is not available in
                           // "decode_only" mode).
    .regceb(1),         // 1-bit input: Clock Enable for the last register stage on the output
                           // data path.
    .rstb(0),           // 1-bit input: Reset signal for the final port B output register
                           // stage. Synchronously resets output port doutb to the value specified
                           // by parameter READ_RESET_VALUE_B.
    .sleep(0),          // 1-bit input: sleep signal to enable the dynamic power saving feature.
    .wea(byteena_a[XPM_WRITE_WIDTH/8-1:0])       // WRITE_DATA_WIDTH_A/BYTE_WRITE_WIDTH_A-bit input: Write enable vector
                           // for port A input data port dina. 1 bit wide when word-wide writes
                           // are used. In byte-wide write configurations, each bit controls the
                           // writing one byte of dina to address addra. For example, to
                           // synchronously write only bits [15-8] of dina when WRITE_DATA_WIDTH_A
                           // is 32, wea would be 4'b0010.
);

endmodule
