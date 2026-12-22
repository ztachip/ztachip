-- SPDX-License-Identifier: Apache-2.0
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.ztachip_pkg.all;

entity inspect_tb is end;
architecture test of inspect_tb is
    subtype word is std_logic_vector(31 downto 0);
    -- Align rising edges for the two read slots of ram2r1w.
    signal fast : std_logic := '1';
    signal clk, rst, wr, rd, valid, awready, wready, srd, sv, srdy : std_logic := '0';
    signal addr : std_logic_vector(io_depth_c-1 downto 0) := (others=>'0');
    signal din, dout, sa, sd : word := (others=>'0');
begin
    clk <= not clk after 5 ns;
    fast <= not fast after 2500 ps;
    dut: entity work.ztachip generic map(true) port map (
        clock_in=>clk, clock_x2_in=>fast, reset_in=>rst, debug_in=>"0000",
        axi_rvalid_in=>'0', axi_rlast_in=>'0', axi_rdata_in=>(others=>'0'),
        axi_arready_in=>'1', axi_awready_in=>'1', axi_wready_in=>'1', axi_bresp_in=>'0',
        axilite_araddr_in=>addr, axilite_arvalid_in=>rd, axilite_rready_in=>'1',
        axilite_rvalid_out=>valid, axilite_rdata_out=>dout,
        axilite_awaddr_in=>addr, axilite_awvalid_in=>wr, axilite_wvalid_in=>wr,
        axilite_awready_out=>awready, axilite_wready_out=>wready,
        axilite_wdata_in=>din, axilite_bready_in=>'1',
        axislave_araddr_in=>sa, axislave_arburst_in=>"01", axislave_arlen_in=>x"00",
        axislave_arsize_in=>"010", axislave_arvalid_in=>srd, axislave_arready_out=>srdy,
        axislave_rready_in=>'1', axislave_rvalid_out=>sv, axislave_rdata_out=>sd);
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
        procedure fill(bar, mode, count, value: natural) is
        begin
            put(8,1,8); put(8,count-1,5); put(8,count-1,12);
            put(8,bar,4); put(8,count,26); put(8,mode,19);
            put(8,value,28); put(8,16#fc87d#,19); run(1); tick(95);
        end;
        procedure peek(request: natural; expected: word) is
            variable v : word;
        begin
            put(14,16#5a000000#+request,4); tick(62);
            get(14,4,v);
            assert unsigned(v)=16#5a510432#+8*(request/16#800000#) report "PCORE status " & to_hstring(v) severity failure;
            for i in 8 to 11 loop
                get(14,i,v);
                assert v=expected report "PCORE word " & integer'image(i) & " got " & to_hstring(v) severity failure;
            end loop;
        end;
        procedure scratch(offset: natural; expected: word) is
        begin
            sa<=std_logic_vector(to_unsigned(16#40000000#+offset,32));
            srd<='1'; tick; srd<='0';
            for i in 1 to 30 loop
                tick;
                if sv='1' then
                    assert sd=expected report "SRAM got " & to_hstring(sd) severity failure;
                    return;
                end if;
            end loop;
            assert false report "SRAM timeout" severity failure;
        end;
        -- Generated PCORE image. Private a and b are vectors at 0 and 8.
        -- seed: _VMASK=-1, _A=a*b, _B=a*a, _C=b*b. resume: _A+=a*b, a=LO(_A), b=HI(_A).
        type image_t is array(natural range <>) of std_logic_vector(15 downto 0);
        -- I0..3 = tid+3, 128, 1234, -785. P0..3 = shared vector
        -- tid+3, private vector 3, shared scalar 263, private scalar 49.
        -- Resume increments I0 and each pointer, then subtracts 3 from I3.
        constant image : image_t := (
            x"1200",x"0200",x"0000",x"0000",x"0d5c",x"0000",x"0000",x"7ffc",
            x"1300",x"6600",x"0113",x"0130",x"0d5a",x"0009",x"0000",x"800c",
            x"1300",x"6600",x"0013",x"0130",x"0d5b",x"0019",x"0000",x"441c",
            x"1300",x"6600",x"0113",x"1130",x"0d5b",x"0029",x"0000",x"80c4",
            x"1200",x"0200",x"0000",x"0000",x"0e58",x"0000",x"0000",x"000c",
            x"1200",x"0200",x"0000",x"0000",x"0d58",x"0000",x"0000",x"8200",
            x"1200",x"0200",x"0000",x"0000",x"0d59",x"0000",x"0000",x"1348",
            x"1200",x"0200",x"0000",x"0000",x"0d59",x"0000",x"0000",x"f3bc",
            x"1200",x"0200",x"0000",x"0000",x"0d82",x"0000",x"0800",x"4000",
            x"1300",x"ce00",x"0113",x"0130",x"0b5b",x"0009",x"0000",x"0004",
            x"1202",x"8a00",x"2015",x"0140",x"0bdb",x"0009",x"0000",x"8004",
            x"1202",x"2a00",x"2015",x"0140",x"11d9",x"0019",x"0000",x"800c",
            x"1200",x"0200",x"0000",x"0000",x"0858",x"0000",x"0000",x"0004",
            x"1200",x"0200",x"0000",x"0000",x"0a5a",x"0000",x"0000",x"0004",
            x"1200",x"0200",x"0000",x"0000",x"0ada",x"0000",x"0800",x"8004");
        procedure program is
        begin
            for i in image'range loop
                fill(16#400#+i,16#fc87f#,1,to_integer(unsigned(image(i))));
            end loop;
            for i in 0 to image'length/4-1 loop
                put(8,1,8); put(8,3,5); put(8,3,12);
                put(8,16#180000#+4*i,4); put(8,4,26); put(8,16#fc07f#,19);
                put(8,1,8); put(8,3,5); put(8,3,12);
                put(8,16#400#+4*i,4); put(8,16#fc87d#,19);
                run(1); tick(80);
            end loop;
        end;
        procedure check_x(vm,pid,tid,slot: natural; start,step : integer) is
            variable v : word;
            variable req : natural;
        begin
            for lane in 0 to 7 loop
                get(14,4,v);
                req := 16#5a100000# + vm*16#200000# + pid*4096 + (slot*16+tid)*8 + lane;
                if v(3)='0' then req:=req+16#800000#; end if;
                put(14,req,4); tick(50); get(14,4,v);
                assert unsigned(v)=16#5a510432#+8*((req/16#800000#) mod 2)
                    report "XREG status " & to_hstring(v) severity failure;
                get(14,12,v);
                assert signed(v)=start+lane*step
                    report "XREG lane " & integer'image(lane) & " got " & to_hstring(v) &
                           " expected " & integer'image(start+lane*step) severity failure;
            end loop;
        end;
        procedure check_imu(vm,pid,tid,delta : natural) is
            variable req : natural;
            variable v : word;
            type expected_t is array(0 to 7) of natural;
            constant expected : expected_t := (tid+3+delta, 128, 1234, 8192-785-3*delta,
                4096+tid+3+delta, 3+delta, 4096+263+delta, 49+delta);
        begin
            for slot in expected'range loop
                get(14,4,v);
                req := 16#5a140000# + vm*16#200000# + pid*4096 + slot*128 + tid*8;
                if v(3)='0' then req:=req+16#800000#; end if;
                put(14,req,4); tick(50); get(14,4,v);
                assert unsigned(v)=16#5a510432#+8*((req/16#800000#) mod 2)
                    report "IMU status " & to_hstring(v) severity failure;
                get(14,12,v);
                assert unsigned(v)=expected(slot) report "IMU slot " & integer'image(slot) &
                    " got " & to_hstring(v) & " expected " & integer'image(expected(slot)) severity failure;
            end loop;
        end;
        variable flags, later, v: word;
    begin
        tick(10); rst<='1'; tick(64);
        get(14,4,v);
        assert v=x"5a510430" report "Capability " & to_hstring(v) severity failure;
        get(14,1,v); assert v(8)='1' report "Recording disabled" severity failure;
        fill(0,16#fc87f#,8,16#beef#);
        scratch(0,x"beefbeef");
        fill(0,16#fc07f#,8,16#cafe#);
        get(14,1,flags);
        peek(0,x"cafecafe");
        get(14,1,later);
        assert flags=later report "Trace changed" severity failure;
        -- Write distinct data to a second core, a nonzero thread, shared
        -- memory, and an 8-thread private allocation. Use the DP's encoding.
        fill(16#3f78#,16#fc07f#,8,16#8796#);
        fill(16#81010#,16#fc07f#,8,16#5678#);
        fill(16#27f8#,16#fc17f#,8,16#2345#);
        peek(16#803f78#,x"87968796");
        peek(16#81010#,x"56785678");
        peek(16#c027f8#,x"23452345");
        put(9,0); tick(8); -- VM1
        fill(0,16#fc07f#,8,16#4321#);
        peek(16#200000#,x"43214321");
        peek(16#800000#,x"cafecafe");
        put(9,0); tick(8);
        -- Normal PCORE to SRAM transfer after debugger reads.
        put(8,1,8); put(8,7,5); put(8,7,12); put(8,16#1800#,4);
        put(8,8,26); put(8,16#fc87f#,19);
        put(8,1,8); put(8,7,5); put(8,7,12); put(8,16#3f78#,4);
        put(8,16#fc07d#,19); run(1); tick(120);
        scratch(16#3000#,x"87968796");
        -- Distinct values verify vector order and nonzero lanes.
        for i in 0 to 7 loop
            fill(16#1018#+i,16#fc07f#,1,16#4000#+i);
        end loop;
        put(14,16#5a801018#,4); tick(64); get(14,4,v);
        assert v=x"5a51043a" severity failure;
        for i in 0 to 3 loop
            get(14,8+i,v);
            assert unsigned(v)=16#40014000#+i*16#20002#
                report "Unexpected lane order " & to_hstring(v) severity failure;
        end loop;
        -- Both halves of the physical scratch address range.
        fill(16#3ff8#,16#fc87f#,8,16#aabb#);
        scratch(16#7ffc#,x"aabbaabb");
        -- Invalid core index is refused.
        put(14,16#5a004000#,4); tick(12); get(14,4,v);
        assert v=x"5a510433" severity failure;
        get(14,0,v); assert unsigned(v)=127 severity failure;
        report "PCORE and SRAM checks passed";
        program;
        for i in 0 to 7 loop
            fill(i,16#fc07f#,1,1000+17*i);
        end loop;
        fill(8,16#fc07f#,8,16#fec0#); -- -320
        fill(16#3f00#,16#fc07f#,8,32000);
        fill(16#3f08#,16#fc07f#,8,1000);
        -- Force a task to arrive during a scan. Normal execution takes
        -- priority, the in-flight debug value must never be reported ready.
        put(14,16#5a900000#,4); tick(6);
        get(14,4,v); assert v(2 downto 0)="001" severity failure;
        run(16#3c8c0004#); tick(360);
        get(14,4,v); assert v(2 downto 0)="011" report "Lost busy race" severity failure;
        put(14,16#5a104000#,4); tick(12);
        get(14,4,v); assert v=x"5a510433" report "Invalid core accepted" severity failure;
        get(14,1,flags);
        check_x(0,0,0,0,-320000,-5440);
        check_x(0,0,0,2,102400,0);
        check_x(0,3,15,0,32000000,0);
        check_imu(0,0,0,0);
        check_imu(0,3,15,0);
        check_x(0,3,15,1,1024000000,0);
        check_x(0,3,15,2,1000000,0);
        get(14,1,later); assert flags=later severity failure;
        -- Same PCORE and thread in the other VM must be independent.
        put(9,0); tick(8);
        fill(0,16#fc07f#,8,100);
        fill(8,16#fc07f#,8,321);
        run(16#3c8c0004#); tick(360);
        check_x(1,0,0,0,32100,0);
        check_x(1,0,0,1,10000,0);
        check_x(1,0,0,2,103041,0);
        check_imu(1,0,0,0);
        check_x(0,0,0,0,-320000,-5440);
        put(9,0); tick(8);
        -- Resume immediately after a probe. The second MAC doubles _A.
        put(14,16#5a9433f8#,4); tick(6);
        get(14,4,v); assert v(2 downto 0)="001" severity failure;
        run(16#3c8c0904#); tick(360);
        get(14,4,v); assert v(2 downto 0)="011" report "IMU scan not aborted" severity failure;
        check_imu(0,3,15,1);
        check_imu(0,0,0,1);
        check_imu(1,0,0,0);
        report "Integer and pointer checks passed";
        check_x(0,3,15,0,64000000,0);
        check_x(0,0,0,0,-640000,-10880);
        check_x(1,0,0,0,32100,0);
        peek(16#3f00#,x"90009000");
        peek(16#803f08#,x"03d003d0");
        report "XREGISTER checks passed";
        std.env.finish;
    end process;
end;
