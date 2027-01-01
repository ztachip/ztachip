-- SPDX-License-Identifier: Apache-2.0
-- Build helper only. Have GHDL evaluate the same constant as the SoC,
-- including VHDL expressions and digit separators.
use std.textio.all;
use work.config.all;

entity sim_clock is
end entity;

architecture export_clock of sim_clock is
begin
    process
        variable header : line;
    begin
        write(header, string'("#define ZTA_RTL_CLOCK_HZ "));
        write(header, main_clock_c);
        writeline(output, header);
        wait;
    end process;
end architecture;
