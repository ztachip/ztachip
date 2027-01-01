module sim_top (
  input clk,clk2,reset_n,
  input [3:0] buttons, input serial_rx, output serial_tx,
  input SDRAM_arready, SDRAM_awready, SDRAM_wready, SDRAM_bvalid, SDRAM_rvalid, SDRAM_rlast,
  input [127:0] SDRAM_rdata,
  output [31:0] SDRAM_araddr,SDRAM_awaddr,
  output [1:0] SDRAM_arburst,SDRAM_awburst,
  output [7:0] SDRAM_arlen,SDRAM_awlen,
  output [2:0] SDRAM_arsize,SDRAM_awsize,
  output SDRAM_arvalid,SDRAM_awvalid,SDRAM_wvalid,SDRAM_wlast,SDRAM_bready,SDRAM_rready,
  output [127:0] SDRAM_wdata, output [15:0] SDRAM_wstrb,
  output [3:0] led,
  input dbg_valid,dbg_write,input [7:0] dbg_addr,input [31:0] dbg_data,
  output dbg_ready,output [31:0] dbg_rsp,
  input [7:0] bp_enable,input [31:0] bp_addr [0:7],
  output [31:0] gpr [0:31],output [31:0] pc,output halted,busy,trapped
);
  soc_base dut (
    .clk_main(clk), .clk_x2_main(clk2), .clk_reset(reset_n),
    .SDRAM_clk(clk), .SDRAM_reset(reset_n), .SDRAM_rresp(2'b0), .SDRAM_bresp(2'b0),
    .clk_camera(1'b0),.clk_vga(1'b0),.pushbutton(buttons),.UART_RXD(serial_rx),
    .APB_PREADY_IN(1'b0),.APB_PRDATA_IN('0),.APB_PSLVERROR_IN(1'b0),
    .CAMERA_VS(1'b0),.CAMERA_PCLK(1'b0),.CAMERA_RS(1'b0),.CAMERA_D('0),
    .APB_PADDR_OUT(),.APB_PENABLE_OUT(),.APB_PWRITE_OUT(),.APB_PWDATA_OUT(),
    .UART_TXD(serial_tx),.VGA_HS_O(),.VGA_VS_O(),.VGA_R(),.VGA_B(),.VGA_G(),
    .CAMERA_SCL(),.CAMERA_RESET(),.CAMERA_SDR(),.CAMERA_MCLK(),.CAMERA_PWDN(),.*
  );

  import "DPI-C" function int tcm_word(input int index);
  initial for (int i=0; i<4096; i++)
    dut.tcm_i.ram_i.ram2_i.mem[i] = tcm_word(i);

  assign dbg_ready = dut.cpu_inst.system_cpu_debug_bus_cmd_ready;
  assign dbg_rsp = dut.cpu_inst.system_cpu_debug_bus_rsp_data;
  assign halted = dut.cpu_inst.system_cpu.DebugPlugin_haltIt;
  assign busy = dut.cpu_inst.system_cpu.DebugPlugin_isPipBusy;
  assign trapped = dut.cpu_inst.system_cpu.DebugPlugin_haltedByBreak;
  assign pc = dut.cpu_inst.system_cpu.decode_PC;
  for (genvar i=0; i<32; i++) assign gpr[i] = dut.cpu_inst.system_cpu.RegFilePlugin_regFile[i];
  logic stop_here;
  always_comb begin
    stop_here = 0;
    for (int i=0; i<8; i++) if (bp_enable[i] && pc==bp_addr[i]) stop_here = 1;
  end
`ifdef ZTA_CHECK_FPU
  `include "fpu_check.svh"
`endif
endmodule
