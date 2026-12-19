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
//-- This module implements simple dual-port ram for Xilinx
//----------

module DPRAM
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
        input clock,
        input [width_a-1:0] data_a,
        output [width_b-1:0] q_b,
        input wren_a,
        input [widthad_b-1:0] address_b 
    );

// Use RAM32M for the DP template store, IREG lanes, FPU operand
// FIFOs (16 x 128) and AXI response FIFOs (32 x 132). The VHDL
// scfifo delays write visibility by one cycle via waddr_rr, so a
// coincident read/write on an empty FIFO cannot expose a valid word.
// Ports A/B/C read six bits independently of the common D write address.
generate
if ((numwords_a == numwords_b) && (width_a == width_b) &&
    (widthad_a == widthad_b) &&
    ((numwords_a == 16 && widthad_a == 4 && (width_a == 834 || width_a == 128)) ||
     (numwords_a == 32 && widthad_a == 5 && (width_a ==   8 || width_a == 132)))) begin : shallow
    localparam GROUPS = (width_a + 5) / 6;
    wire [GROUPS*6-1:0] din;
    wire [GROUPS*6-1:0] dout;
    wire [4:0] wr_addr;
    reg [4:0] rd_addr = 5'b0;
    assign wr_addr = {{(5-widthad_a){1'b0}}, address_a};
    assign din = {{(GROUPS*6-width_a){1'b0}}, data_a};
    assign q_b = dout[width_b-1:0];

    // The simulation DPRAM registers the read address, not the data.
    always @(posedge clock)
        rd_addr <= {{(5-widthad_b){1'b0}}, address_b};

    genvar i;
    for (i = 0; i < GROUPS; i = i+1) begin : slice6
        RAM32M ram (
            .WCLK(clock), .WE(wren_a), .ADDRD(wr_addr),
            .ADDRA(rd_addr), .ADDRB(rd_addr), .ADDRC(rd_addr),
            .DIA(din[6*i +: 2]), .DIB(din[6*i+2 +: 2]),
            .DIC(din[6*i+4 +: 2]), .DID(2'b00),
            .DOA(dout[6*i +: 2]), .DOB(dout[6*i+2 +: 2]),
            .DOC(dout[6*i+4 +: 2]), .DOD()
        );
    end
end else if (numwords_a == 64 && numwords_b == 64 &&
             widthad_a == 6 && widthad_b == 6 &&
             width_a == 58 && width_b == 58) begin : command64
    // AXI command FIFOs. Match the simulation DPRAM's registered read
    // address. A coincident write to that address occurs while the FIFO
    // is empty. Its valid state is delayed by the FIFO's waddr_rr.
    // Three independent read bits per RAM64M. Port D writes all planes.
    localparam CHUNKS = (width_a + 2) / 3;
    wire [CHUNKS*3-1:0] din;
    wire [CHUNKS*3-1:0] dout;
    reg [5:0] rd_addr = 6'b0;
    assign din = {{(CHUNKS*3-width_a){1'b0}}, data_a};
    assign q_b = dout[width_b-1:0];

    always @(posedge clock)
        rd_addr <= address_b;

    genvar j;
    for (j = 0; j < CHUNKS; j = j+1) begin : slice3
        RAM64M ram (
            .WCLK(clock), .WE(wren_a), .ADDRD(address_a),
            .ADDRA(rd_addr), .ADDRB(rd_addr), .ADDRC(rd_addr),
            .DIA(din[3*j]), .DIB(din[3*j+1]), .DIC(din[3*j+2]), .DID(1'b0),
            .DOA(dout[3*j]), .DOB(dout[3*j+1]), .DOC(dout[3*j+2]), .DOD()
        );
    end
end else begin : standard
wire [0:0] byteena_a;

assign byteena_a[0] = wren_a;

xpm_memory_sdpram #( 
    .ADDR_WIDTH_A(widthad_a), // DECIMAL
    .ADDR_WIDTH_B(widthad_b), // DECIMAL
    .AUTO_SLEEP_TIME(0), // DECIMAL
    .BYTE_WRITE_WIDTH_A(width_a), // DECIMAL
    .CASCADE_HEIGHT(0), // DECIMAL
    .CLOCKING_MODE("common_clock"), // String
    .ECC_MODE("no_ecc"), // String
    .MEMORY_INIT_FILE("none"), // String
    .MEMORY_INIT_PARAM("0"), // String
    .MEMORY_OPTIMIZATION("true"), // String
    .MEMORY_PRIMITIVE("auto"), // String
    .MEMORY_SIZE(numwords_a*width_a), // DECIMAL
    .MESSAGE_CONTROL(0), // DECIMAL
    .READ_DATA_WIDTH_B(width_b), // DECIMAL
    .READ_LATENCY_B(1), // DECIMAL
    .READ_RESET_VALUE_B("0"), // String
    .RST_MODE_A("SYNC"), // String
    .RST_MODE_B("SYNC"), // String
    .SIM_ASSERT_CHK(0), // DECIMAL; 0=disable simulation messages, 1=enable simulation messages
    .USE_EMBEDDED_CONSTRAINT(0), // DECIMAL
    .USE_MEM_INIT(1), // DECIMAL
    .USE_MEM_INIT_MMI(0), // DECIMAL
    .WAKEUP_TIME("disable_sleep"), // String
    .WRITE_DATA_WIDTH_A(width_a), // DECIMAL
    .WRITE_MODE_B("no_change"), // String
    .WRITE_PROTECT(1) // DECIMAL
)
xpm_memory_sdpram_inst
(
    .dbiterrb(),     // 1-bit output: Status signal to indicate double bit error occurrence
    .doutb(q_b),         // READ_DATA_WIDTH_B-bit output: Data output for port B read operations.
    .sbiterrb(),     // 1-bit output: Status signal to indicate single bit error occurrence
    .addra(address_a),   // ADDR_WIDTH_A-bit input: Address for port A write operations.
    .addrb(address_b),   // ADDR_WIDTH_B-bit input: Address for port B read operations.
    .clka(clock),        // 1-bit input: Clock signal for port A. Also clocks port B when
    .clkb(clock),        // 1-bit input: Clock signal for port B when parameter CLOCKING_MODE is
                        // "independent_clock". Unused when parameter CLOCKING_MODE is
                          // "common_clock".
    .dina(data_a),       // WRITE_DATA_WIDTH_A-bit input: Data input for port A write operations.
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
    .wea(byteena_a)       // WRITE_DATA_WIDTH_A/BYTE_WRITE_WIDTH_A-bit input: Write enable vector
                           // for port A input data port dina. 1 bit wide when word-wide writes
                           // are used. In byte-wide write configurations, each bit controls the
                           // writing one byte of dina to address addra. For example, to
                           // synchronously write only bits [15-8] of dina when WRITE_DATA_WIDTH_A
                           // is 32, wea would be 4'b0010.
);

end
endgenerate

endmodule
