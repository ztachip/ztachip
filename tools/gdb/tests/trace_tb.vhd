-- SPDX-License-Identifier: Apache-2.0
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.ztachip_pkg.all;

entity trace_tb is end;
architecture test of trace_tb is
    subtype word is std_logic_vector(31 downto 0);
    signal clk, fast, rst, wr, rd, blocked, valid, launch, fexe, vm, fvm : std_logic := '0';
    signal addr, waddr, raddr : std_logic_vector(io_depth_c-1 downto 0) := (others=>'0');
    signal bwr, brd, bvalid, awready, wready, readwait : std_logic;
    signal wdata, rdata : word;
    signal din, dout, gen1, gen2, event, injected : word := (others=>'0');
    signal v1, v2, ev, inject : std_logic := '0';
    signal completed : dp_counters_t(1 downto 0) := (others=>(others=>'0'));
    signal pcompleted : dp_counters_t(1 downto 0) := (others=>(others=>'0'));
    signal pending : std_logic;
    signal pbusy, fbusy, iv, ready : std_logic_vector(1 downto 0) := "00";
    signal ins, pre : dp_instruction_t;
    signal stall_task : std_logic := '0';
begin
    clk <= not clk after 5 ns;
    fast <= not fast after 2500 ps;
    ev <= v1 or inject;
    event <= injected when inject='1' else gen1;
    -- Exercise the actual byte-addressed AXI-Lite bridge and its write queues.
    bridge: entity work.axilite port map (
        clock_in=>clk, reset_in=>rst,
        axilite_araddr_in=>addr, axilite_arvalid_in=>rd, axilite_rready_in=>'1',
        axilite_rvalid_out=>valid, axilite_rdata_out=>dout,
        axilite_awaddr_in=>addr, axilite_awvalid_in=>wr, axilite_wvalid_in=>wr,
        axilite_awready_out=>awready, axilite_wready_out=>wready,
        axilite_wdata_in=>din, axilite_bready_in=>'1',
        bus_waddr_out=>waddr, bus_raddr_out=>raddr, bus_write_out=>bwr, bus_read_out=>brd,
        bus_writedata_out=>wdata, bus_readdata_in=>rdata, bus_readdatavalid_in=>bvalid,
        bus_writewait_in=>blocked, bus_readwait_in=>readwait);
    dut: entity work.dp_fetch generic map (0, NUM_DP_SRC_PORT, NUM_DP_DST_PORT)
    port map (
        clock_in=>clk, clock_x2_in=>fast, reset_in=>rst,
        bus_waddr_in=>waddr(register_addr_t'length+1 downto 2),
        bus_raddr_in=>raddr(register_addr_t'length+1 downto 2),
        bus_write_in=>bwr, bus_read_in=>brd, bus_readwait_out=>readwait,
        bus_writedata_in=>wdata, bus_readdata_out=>rdata, bus_readdatavalid_out=>bvalid,
        bus_writewait_out=>blocked, ready_in=>ready, instruction_valid_out=>iv,
        instruction_out=>ins, pre_instruction_out=>pre,
        pcore_sink_counter_in=>pcompleted, sram_sink_counter_in=>completed,
        ddr_sink_counter_in=>(others=>'0'), task_busy_in=>pbusy, task_ready_in=>not stall_task,
        task_out=>launch, task_pending_out=>pending, task_vm_out=>vm, log1_in=>event, log1_valid_in=>ev,
        log2_in=>gen2, log2_valid_in=>v2,
        pcore_read_pending_p0_in=>"000", sram_read_pending_p0_in=>"000", ddr_read_pending_p0_in=>"000",
        pcore_read_pending_p1_in=>"000", sram_read_pending_p1_in=>"000", ddr_read_pending_p1_in=>"000",
        fpu_busy_vm_in=>fbusy, fpu_running_vm_in=>fbusy,
        fpu_exe_out=>fexe, fpu_exe_vm_out=>fvm, ddr_tx_busy_in=>'0');
    engines: entity work.dp_gen_core port map (
        clock_in=>clk, reset_in=>rst, ready_out=>ready, instruction_valid_in=>iv,
        instruction_in=>ins, pre_instruction_in=>pre, wr_maxburstlen_in=>(others=>(others=>'1')),
        full_in=>"000", waitreq_in=>"000", bar_in=>(others=>(others=>'0')),
        log1_out=>gen1, log1_valid_out=>v1, log2_out=>gen2, log2_valid_out=>v2);

    timeout: process
    begin
        wait for 200 us;
        assert false report "Timed out waiting for accelerator event" severity failure;
    end process;

    stim: process
        procedure tick(n : positive := 1) is
        begin
            for i in 1 to n loop wait until falling_edge(clk); end loop;
        end;
        procedure put(reg, value : natural; sub : natural := 0) is
        begin
            addr <= std_logic_vector(to_unsigned(reg*512+sub*4, addr'length));
            din <= std_logic_vector(to_unsigned(value, 32));
            wr <= '1';
            wait until rising_edge(clk);
            assert awready='1' and wready='1' report "AXI write queue full" severity failure;
            tick;
            wr <= '0';
            tick;
        end;
        procedure run(opcode : natural; tag : natural := 0) is
        begin
            put(5, opcode, (tag/128)*4096 + (tag mod 128));
        end;
        procedure get(reg, sub : natural; variable value : out word) is
        begin
            addr <= std_logic_vector(to_unsigned(reg*512+sub*4, addr'length));
            rd <= '1'; tick; rd <= '0'; tick;
            assert valid='1' report "Missing register response" severity failure;
            value := dout;
        end;
        procedure recording(active : std_logic) is
            variable flags : word;
        begin
            for n in 1 to 200 loop
                get(14,1,flags);
                assert flags(31 downto 16)=x"5A33" and flags(9)='1' severity failure;
                if flags(8)=active then return; end if;
            end loop;
            assert false report "LOG command never took effect" severity failure;
        end;
        procedure clear_history is
            variable status : word;
        begin
            put(14,16#5a330001#,3); tick(6);
            get(14,1,status);
            assert status(8 downto 0)="100000000" report "Clear changed enable or left stale data" severity failure;
        end;
        procedure inject_range(first, last : natural) is
        begin
            inject <= '1';
            for n in first to last loop
                injected <= std_logic_vector(to_unsigned(n*4+1,32)); tick;
            end loop;
            inject <= '0';
        end;
        procedure verify_snapshot(newest : natural) is
            variable value : word;
        begin
            for age in 127 downto 1 loop
                get(2,age,value);
                assert unsigned(value)=(newest+1-age)*4+1
                    report "Torn snapshot at age " & integer'image(age) severity failure;
            end loop;
        end;
        variable flags, w, t, x, p, f, saved : word;
        variable has_transfer, has_exec, has_fpu, ended_p, ended_f : boolean := false;
        variable count, retained : natural;
        variable first_write : natural;
        variable marked : boolean := false;
        variable epoch : time;
    begin
        tick(4); rst <= '1'; epoch := now; tick(10);
        -- Reset alone must start logging. A barrier toggles the DP FIFO
        -- level without generating any accelerator event.
        recording('1');
        run(16#78#); tick(40);
        get(14,1,flags);
        assert flags(7 downto 0)=x"00" report "Unexpected FIFO status event" severity failure;
        get(14,2,flags); get(2,1,w);
        assert unsigned(w)=0 report "Empty snapshot exposed stale RAM" severity failure;
        -- One genuine DDR -> SRAM transfer through the command queue and dp_gen.
        put(8,1,8); put(8,3,5); put(8,3,12); put(8,4,26);
        put(8,16#fc87f#,19); tick(4);
        put(8,16#fd07d#,19); tick(4);
        run(1,6693);
        -- Two accepted writes. Only the first increment should be logged.
        tick(35); wait until rising_edge(clk);
        first_write := (now-epoch)/(10 ns);
        completed(0) <= to_unsigned(4,dp_counter_t'length);
        wait until rising_edge(clk);
        completed(0) <= to_unsigned(8,dp_counter_t'length); tick(10);
        stall_task <= '1';
        run(4,6694);
        tick(24);
        assert launch='0' severity failure;
        stall_task <= '0';
        wait until rising_edge(clk) and launch='1';
        assert vm='0' severity failure;
        pbusy <= "01"; tick(4);
        put(9,0);
        run(5,6657);
        wait until rising_edge(clk) and fexe='1';
        assert fvm='1' severity failure;
        fbusy <= "10"; tick(5);
        pbusy <= "00"; fbusy <= "00"; tick(8);
        get(14,2,flags);
        assert flags(8)='1' and flags(7)='0' severity failure;
        assert flags(14)='1' and flags(11)='0' report "Wrong first-write capability" severity failure;
        retained := to_integer(unsigned(flags(6 downto 0)));
        get(2,retained+1,w); assert unsigned(w)=0 severity failure;
        -- Interrupt a firmware read between its first and second word.
        get(2,0,w); get(3,0,saved);
        for age in retained downto 1 loop
            get(2,age,w);
            get(3,4,t); get(3,5,x); get(3,6,p); get(3,7,f);
            assert t(14)='0' report "DP FIFO alarm must be absent" severity failure;
            if w(25 downto 21)/="00000" then
                assert not marked and w(25 downto 21)="00100" report "Incorrect first-write stream" severity failure;
                assert unsigned(t(31 downto 15))=first_write+4 report "Incorrect LOG pipeline delay" severity failure;
                marked := true;
            end if;
            report "TRACE " & to_hstring(w) & " " & to_hstring(t) & " " &
                   to_hstring(x) & " " & to_hstring(p) & " " & to_hstring(f);
            if w(1 downto 0)="01" then
                assert unsigned(x)=6693 report "Transfer tag" severity failure;
                has_transfer := true;
            end if;
            if t(0)='1' then
                assert unsigned(p(15 downto 0))=6694 report "PCORE launch tag" severity failure;
                has_exec := true;
            elsif has_exec then
                assert unsigned(p(15 downto 0))=6694 report "PCORE end tag" severity failure;
                ended_p := true;
            end if;
            if t(13)='1' then
                assert unsigned(f(31 downto 16))=6657 report "FPU launch tag" severity failure;
                has_fpu := true;
            elsif has_fpu then
                assert unsigned(f(31 downto 16))=6657 report "FPU end tag" severity failure;
                ended_f := true;
            end if;
        end loop;
        get(3,0,t); assert t=saved report "Overwrote firmware latch" severity failure;
        get(14,1,x); assert x=flags report "Reader changed live history" severity failure;
        get(2,0,w); assert unsigned(w)/=0 report "Lost firmware read cursor" severity failure;
        clear_history;
        assert marked report "Missing scratch VM0 first write" severity failure;
        assert has_exec and has_fpu and has_transfer and ended_p and ended_f
            report "Missing transfer or engine transition" severity failure;

        -- Block the VM1 head on its FPU, then allow a VM0 transfer to
        -- bypass it. The actual dp_gen events must have tags in reverse order.
        fbusy <= "10"; tick(5);
        run(1,16#ffff#);
        put(9,0);
        run(1,16#1281#);
        tick(50);
        completed(0) <= to_unsigned(16,dp_counter_t'length);
        fbusy <= "00"; tick(40);
        completed(1) <= to_unsigned(8,dp_counter_t'length);
        tick(6); run(16#7b#); recording('0');
        count := 0;
        loop
            get(2,0,w); exit when unsigned(w)=0;
            get(3,1,x);
            if w(1 downto 0)="01" then
                if count=0 then
                    assert w(20)='0' and x=x"00001281" report "Incorrect bypass tag" severity failure;
                else
                    assert w(20)='1' and x=x"0000FFFF" report "Incorrect stalled tag" severity failure;
                end if;
                count := count+1;
            end if;
        end loop;
        assert count=2 report "Expected two out-of-order transfers" severity failure;

        -- A PCORE VM can accept another task before it becomes idle.
        -- The last two executions repeat the same site. No tag change
        -- or busy edge distinguishes them, so an explicit pulse is required.
        for i in 0 to 1 loop
            if i=1 then put(9,0); end if;
            run(16#7a#); recording('1');
            for n in 1 to 3 loop
                if n=1 then run(4,6698); else run(4,6699); end if;
                wait until rising_edge(clk) and launch='1';
                assert ((i=0 and vm='0') or (i=1 and vm='1')) report "Wrong launch VM" severity failure;
                pbusy(i) <= '1'; stall_task <= '1'; tick(15); stall_task <= '0'; tick(6);
            end loop;
            pbusy <= "00"; tick(8);
            -- Check the high bits of a PRINT parameter survive the launch format.
            put(23,16#30001234#); put(24,16#12345678#); run(7); tick(20);
            run(16#7b#); recording('0');
            count := 0; retained := 0;
            loop
                get(2,0,w); exit when unsigned(w)=0;
                get(3,0,t); get(3,2,p);
                if w(1 downto 0)="10" then
                    assert w=x"C00048D2" and t=x"12345678" report "PRINT corrupted" severity failure;
                    retained := retained+1;
                else
                    assert w(31-i)='0' report "Other VM launched" severity failure;
                    if w(30+i)='1' then
                        count := count+1;
                        assert t(i)='1' report "Expected busy" severity failure;
                        if count=1 then
                            assert unsigned(p(16*i+15 downto 16*i))=6698 severity failure;
                        else
                            assert unsigned(p(16*i+15 downto 16*i))=6699 severity failure;
                        end if;
                    end if;
                end if;
            end loop;
            assert count=3 and retained=1 report "Missing launch or PRINT" severity failure;
        end loop;

        -- Confirm direct debugger controls never generate DP FIFO events.
        put(14,16#5a330002#,3); recording('1'); clear_history;
        put(14,16#5a330003#,3); recording('0');
        inject_range(1,8);
        get(14,1,flags); assert flags(8 downto 0)="000000000" severity failure;
        put(14,16#5a330002#,3); recording('1');

        -- Reset to align the first write to slot zero. Freeze snapshots
        -- just before and after page changes, with a write every clock.
        for phase in 0 to 3 loop
            rst <= '0'; tick(4); rst <= '1'; epoch := now; tick(10); recording('1');
            -- Capturing via the two-cycle bus includes the first write
            -- during get(), and excludes the one on the capture edge.
            count := 253+phase;
            inject_range(1,count);
            inject <= '1';
            injected <= std_logic_vector(to_unsigned((count+1)*4+1,32));
            get(14,2,flags);
            assert flags(8 downto 0)="111111111" report "Expected active wrapped ring" severity failure;
            inject_range(count+2,count+701);
            verify_snapshot(count+1);
            verify_snapshot(count+1);
            -- The new snapshot must include writes made during inspection.
            get(14,2,flags);
            verify_snapshot(count+701);
            -- Firmware reads still work and do not consume the debugger view.
            for i in 1 to 127 loop
                get(2,0,w);
                assert unsigned(w)=(count+701-127+i)*4+1 severity failure;
            end loop;
            get(2,0,w); assert unsigned(w)=0 severity failure;
            get(14,2,flags); verify_snapshot(count+701);
            clear_history;
        end loop;
        -- An exact fill is not an overwrite. The next entry is.
        inject_range(1,127);
        get(14,2,flags); assert flags(7 downto 0)=x"7F" severity failure;
        inject_range(128,128);
        get(14,1,flags); assert flags(7 downto 0)=x"FF" severity failure;
        verify_snapshot(127);
        get(14,2,flags); verify_snapshot(128);
        report "PASS reset capture, AXI, 16-bit IDs, launch, bypass, PRINT, no FIFO alarms, concurrent wraps, repeat reads and clear";

        -- Queue EXEC behind an eight-element DDR -> PCORE transfer. Drive
        -- the acceptance counter as the top level does, with EXEC already
        -- waiting. Check both the scatter hazard and ordinary launch latency.
        for i in 0 to 1 loop
            for sc in 0 to 1 loop
                rst <= '0'; pcompleted <= (others=>(others=>'0')); tick(4);
                rst <= '1'; tick(10);
                if i=1 then put(9,0); end if;
                -- Destination stride in elements, count minus one, burst limit, total.
                put(8,1+7*sc,8); put(8,7,5); put(8,7,12); put(8,8,26);
                put(8,16#fc07f#+sc*2**10,19); tick(4); -- PCORE, scatter bit 10
                put(8,1,8); put(8,16#fd07d#,19); tick(4); -- contiguous DDR
                run(1); run(4);
                wait until falling_edge(clk) and pending='1';
                tick(8);
                assert pending='1' and launch='0' report "EXEC before acceptance" severity failure;
                pcompleted(i) <= to_unsigned(8,dp_counter_t'length);
                for n in 1 to 2+2*sc loop
                    assert launch='0' report "EXEC before register write is safe" severity failure;
                    tick;
                end loop;
                assert launch='1' and ((i=0 and vm='0') or (i=1 and vm='1'))
                    report "Late EXEC or wrong VM" severity failure;
                tick;
                assert launch='0' and pending='0' report "Repeated EXEC" severity failure;
            end loop;
        end loop;
        report "PASS PCORE launch after plain and scatter writes on both VMs";
        std.env.finish;
    end process;
end;
