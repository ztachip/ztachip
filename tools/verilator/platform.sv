// Functional platform replacements for the GHDL soc_base netlist.
// A registered read address gives write-first behaviour on a collision.
module DPRAM_DUAL_CLOCK #(parameter numwords_a=1,numwords_b=1,widthad_a=1,widthad_b=1,width_a=1,width_b=1)
 (input [widthad_a-1:0] address_a, input [widthad_b-1:0] address_b,
  input clock_a, clock_b, wren_a, input [width_a-1:0] data_a, output [width_b-1:0] q_b);
  logic [width_a-1:0] mem [0:numwords_a-1];
  logic [widthad_b-1:0] rd;
  always @(posedge clock_a) if (wren_a) mem[address_a] <= data_a;
  always @(posedge clock_b) rd <= address_b;
  assign q_b = mem[rd];
endmodule

module DPRAM #(parameter numwords_a=1,numwords_b=1,widthad_a=1,widthad_b=1,width_a=1,width_b=1)
 (input [widthad_a-1:0] address_a, input [widthad_b-1:0] address_b,
  input clock, wren_a, input [width_a-1:0] data_a, output [width_b-1:0] q_b);
  DPRAM_DUAL_CLOCK #(numwords_a,numwords_b,widthad_a,widthad_b,width_a,width_b)
    ram (.clock_a(clock),.clock_b(clock),.*);
endmodule

module DPRAM_BE #(parameter numwords_a=1,numwords_b=1,widthad_a=1,widthad_b=1,width_a=8,width_b=8)
 (input [widthad_a-1:0] address_a, input [widthad_b-1:0] address_b,
  input clock0, wren_a, input [width_a/8-1:0] byteena_a,
  input [width_a-1:0] data_a, output [width_b-1:0] q_b);
  logic [width_a-1:0] mem [0:numwords_a-1];
  logic [widthad_b-1:0] rd;
  always @(posedge clock0) begin
    rd <= address_b;
    for (int j=0; j<int'(width_a)/8; j++)
      if (wren_a && byteena_a[j]) mem[address_a][8*j+:8] <= data_a[8*j+:8];
  end
  assign q_b = mem[rd];
endmodule

module SPRAM #(parameter numwords_a=1,widthad_a=1,width_a=1)
 (input [widthad_a-1:0] address_a, input clock0,wren_a,
  input [width_a-1:0] data_a, output [width_a-1:0] q_a);
  DPRAM #(numwords_a,numwords_a,widthad_a,widthad_a,width_a,width_a)
    ram (.clock(clock0),.address_b(address_a),.q_b(q_a),.*);
endmodule

module SPRAM_BE #(parameter numwords_a=1,widthad_a=1,width_a=8)
 (input [widthad_a-1:0] address_a, input clock0,wren_a, input [width_a/8-1:0] byteena_a,
  input [width_a-1:0] data_a, output [width_a-1:0] q_a);
  DPRAM_BE #(numwords_a,numwords_a,widthad_a,widthad_a,width_a,width_a)
    ram (.address_b(address_a),.q_b(q_a),.*);
endmodule

module CCD_SYNC #(parameter WIDTH=1)
 (input reset_in,inclock_in,outclock_in,input [WIDTH-1:0] input_in, output [WIDTH-1:0] output_out);
  logic [WIDTH-1:0] a,b,c;
  always @(posedge outclock_in or negedge reset_in)
    if (!reset_in) {c,b,a} <= '0;
    else {c,b,a} <= {b,a,input_in};
  assign output_out = c;
endmodule

module fp_pipe #(parameter LATENCY=4)
 (input reset_in,clock_in,input [31:0] x1_in,x2_in,input [1:0] op,output [31:0] y_out);
  import "DPI-C" pure function int fp32(input int x,input int y,input int operation);
  logic [31:0] result [0:LATENCY-1];
  always @(posedge clock_in) begin
    result[0] <= fp32(x1_in,x2_in,{30'd0,op});
    for (int i=1; i<LATENCY; i++) result[i] <= result[i-1];
    if (!reset_in) for (int i=0; i<LATENCY; i++) result[i] <= 0;
  end
  assign y_out = result[LATENCY-1];
endmodule

module FP32_MUL #(parameter LATENCY=4)
 (input reset_in,clock_in,input [31:0] x1_in,x2_in,output [31:0] y_out);
  fp_pipe #(LATENCY) mul (.op(2'd2),.*);
endmodule
module FP32_ADDSUB #(parameter LATENCY=4)
 (input reset_in,clock_in,add_sub_in,input [31:0] x1_in,x2_in,output [31:0] y_out);
  fp_pipe #(LATENCY) addsub (.op({1'b0,add_sub_in}),.*);
endmodule
