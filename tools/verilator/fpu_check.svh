// SPDX-License-Identifier: Apache-2.0
// Optional Gen1 simulation checks. All probes are passive. In particular,
// do not infer an idle datapath from the main DP FIFO's empty signal.
// The issue slots and the currently running operation are independent.
`define ZTA_CHIP dut.ztachip_inst
`define ZTA_FPU  `ZTA_CHIP.gen1_fpu_i
`define ZTA_VEC  `ZTA_FPU.falu_vector_i
`define ZTA_DP   `ZTA_CHIP.dp_1_i.dp0_i.dp_fetch_1_i

// Packed results and ordinary bypasses share four clocks from the
// rounded FALU result to writeback. Advance on bubbles too. Start the
// scoreboard before the delay registers, independent of the selected map.
wire [47:0] issue_ctl = {`ZTA_VEC.output_fast, `ZTA_VEC.output_ena,
    `ZTA_VEC.output_opcode, `ZTA_VEC.output_eof, `ZTA_VEC.output_bof,
    `ZTA_VEC.output_job, `ZTA_VEC.output_last, `ZTA_VEC.write_last_be,
    `ZTA_VEC.write_vector, `ZTA_VEC.output_addr, `ZTA_VEC.output_precision};
wire [47:0] result_ctl = {`ZTA_VEC.output_fast_out, `ZTA_VEC.output_ena_out,
    `ZTA_VEC.output_opcode_out, `ZTA_VEC.output_eof_out, `ZTA_VEC.output_bof_out,
    `ZTA_VEC.output_job_out, `ZTA_VEC.output_last_out, `ZTA_VEC.output_last_be_out,
    `ZTA_VEC.output_vector_out, `ZTA_VEC.output_addr_out, `ZTA_VEC.result_tag_d};
logic [47:0] expected_ctl [0:3];
integer dp_queued;
always @(posedge clk) begin
    if (!`ZTA_CHIP.reset_in) begin
        for (int i=0; i<4; i++) expected_ctl[i] <= '0;
        dp_queued <= 0;
    end else begin
        expected_ctl[0] <= issue_ctl;
        for (int i=1; i<4; i++) expected_ctl[i] <= expected_ctl[i-1];
        if ((expected_ctl[3][46] || `ZTA_VEC.output_ena_out) && expected_ctl[3] !== result_ctl)
            $fatal(1, "FPU result and write controls out of phase");
        if (`ZTA_VEC.output_ena_out && `ZTA_VEC.result_tag_d[0] && `ZTA_VEC.output_precision_out != 1)
            $fatal(1, "Mapped MAC did not produce packed bytes");
        if (`ZTA_FPU.spu_we && (|`ZTA_FPU.job_busy || `ZTA_FPU.sram_write ||
            `ZTA_FPU.sram_write_r || |`ZTA_FPU.writebe_r || `ZTA_FPU.fpu_write))
            $fatal(1, "SPU programming overlaps a live result or pending SCRATCH write");
        dp_queued <= dp_queued + int'(`ZTA_DP.wreq) - int'(`ZTA_DP.rdreq);
        if (`ZTA_DP.rdreq && (dp_queued <= 0 || `ZTA_DP.valids == 0))
            $fatal(1, "Empty DP issue slot");
    end
end

`ifdef ZTA_CNN_TRACE
// File output keeps a long replay independent of the GDB console pipe.
// D reports the interval after the previous push, excluding the push
// clocks themselves. J closes one kernel. W includes only accepted beats.
integer fp_log, ticks=0, raw_empty=0, dry=0, quiet=0, active=0;
integer batch_size [0:1];
wire dry_now = `ZTA_DP.dp_fifo_empty && `ZTA_DP.valids == 0 && dp_queued == 0;
wire quiet_now = dry_now && !`ZTA_DP.task_r && !`ZTA_DP.instruction_valid_r &&
    !`ZTA_DP.instruction_valid_rr && !`ZTA_DP.fpu_busy_vm && `ZTA_DP.log_write[45:32] == 0;
`define ZTA_CELL `ZTA_CHIP.core_i.gen_cell_n1_cell_i
initial begin
    fp_log = $fopen("build/cnn.trace","w");
    if (!fp_log) $fatal(1, "Cannot create build/cnn.trace");
    batch_size[0]=0;
    batch_size[1]=0;
end
always @(posedge clk) if (`ZTA_CHIP.reset_in) begin
    ticks <= ticks+1;
    active <= active + int'(|`ZTA_CELL.gen_reg_n1_gen1_pcore_i.mu_opcodes)
                     + int'(|`ZTA_CELL.gen_reg_n2_gen1_pcore_i.mu_opcodes)
                     + int'(|`ZTA_CELL.gen_reg_n3_gen1_pcore_i.mu_opcodes)
                     + int'(|`ZTA_CELL.gen_reg_n4_gen1_pcore_i.mu_opcodes);
    if (`ZTA_DP.wreq) begin
        $fdisplay(fp_log,"D %0d %0d %0d %0d %0d %0d %0d %0d",ticks,
            `ZTA_DP.bus_writedata_r[2:0],`ZTA_DP.data[$high(`ZTA_DP.data)-:16],
            raw_empty,dry,quiet,`ZTA_DP.curr_vm_r,dp_queued);
        raw_empty<=0;
        dry<=0;
        quiet<=0;
    end else begin
        raw_empty <= raw_empty + int'(`ZTA_DP.dp_fifo_empty);
        dry <= dry + int'(dry_now);
        quiet <= quiet + int'(quiet_now);
    end
    if (`ZTA_FPU.cmd_fifo_we) begin
        if (`ZTA_FPU.bus_writedata_in[0]) begin
            $fdisplay(fp_log,"M %0d %0d %0d %0d",ticks,`ZTA_FPU.vm_r,
                batch_size[`ZTA_FPU.vm_r]+1,`ZTA_FPU.bus_writedata_in[19:17]);
            batch_size[`ZTA_FPU.vm_r] <= 0;
        end else batch_size[`ZTA_FPU.vm_r] <= batch_size[`ZTA_FPU.vm_r]+1;
    end
    if (`ZTA_CHIP.axi_wvalid_out && `ZTA_CHIP.axi_wready_in)
        $fdisplay(fp_log,"W %0d %h %h %h",ticks,`ZTA_CHIP.axi_waddr_out,
                  `ZTA_CHIP.axi_wbe_out,`ZTA_CHIP.axi_wdata_out);
    if (`ZTA_DP.wreq2_indication) begin
        $fdisplay(fp_log,"J %0d %0d %0d",ticks,dp_queued,active);
        $fflush(fp_log);
    end
end
`undef ZTA_CELL
`endif
`undef ZTA_DP
`undef ZTA_VEC
`undef ZTA_FPU
`undef ZTA_CHIP
