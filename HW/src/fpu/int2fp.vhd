library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

-- Input -> combinational stage 1 -> rising-edge register -> stage 2 -> output.
-- ena_in='1': signed INT32 to float32, truncating toward zero.
-- ena_in='0': preserve all 32 input bits through both processing stages.
-- Enable and sign are captured with data. No input or output registers.
-- reset_in is active-high synchronous; clears the middle register bank.
entity int2fp is
    port (
        clock_in   : in  std_logic;
        reset_in   : in  std_logic;
        ena_in     : in  std_logic;
        input_in   : in  std_logic_vector(31 downto 0);
        output_out : out std_logic_vector(31 downto 0)
    );
end entity int2fp;

architecture rtl of int2fp is
    signal negate_s1 : std_logic;
    signal data_s1   : unsigned(31 downto 0);
    signal data_q    : unsigned(31 downto 0);
    signal sign_q    : std_logic;
    signal ena_q     : std_logic;
begin
    -- Stage 1: conditional absolute value; disabled means exact passthrough.
    -- Gating the negate bit avoids a separate 32-bit stage-1 bypass mux.
    negate_s1 <= input_in(31) and ena_in;
    data_s1 <= (unsigned(input_in) xor
                unsigned'(31 downto 0 => negate_s1))
               + unsigned'(0 downto 0 => negate_s1);

    -- Single middle register bank; ena_in selects conversion, not clock enable.
    process(clock_in,reset_in)
    begin
        if(reset_in='0') then
            data_q <= (others => '0');
            sign_q <= '0';
            ena_q <= '0';
        else
            if clock_in'event and clock_in='1' then
                data_q <= data_s1;
                sign_q <= input_in(31);
                ena_q <= ena_in;
            end if;
        end if;
    end process;

    -- Stage 2: combined leading-one detection/normalization, or passthrough.
    process(data_q, sign_q, ena_q)
        variable v        : unsigned(31 downto 0);
        variable distance : unsigned(4 downto 0);
    begin
        v := data_q;
        distance := (others => '0');
        output_out <= std_logic_vector(data_q);
        if ena_q = '1' then
            if v(31 downto 16) = 0 then
                v := v(15 downto 0) & x"0000";
                distance(4) := '1';
            end if;
            if v(31 downto 24) = 0 then
                v := v(23 downto 0) & x"00";
                distance(3) := '1';
            end if;
            if v(31 downto 28) = 0 then
                v := v(27 downto 0) & "0000";
                distance(2) := '1';
            end if;
            if v(31 downto 30) = 0 then
                v := v(29 downto 0) & "00";
                distance(1) := '1';
            end if;
            if v(31) = '0' then
                v := v(30 downto 0) & '0';
                distance(0) := '1';
            end if;

            output_out <= (others => '0');
            if v(31) = '1' then
                output_out <= sign_q &
                    std_logic_vector(to_unsigned(158, 8) - resize(distance, 8)) &
                    std_logic_vector(v(30 downto 8));
            end if;
        end if;
    end process;
end architecture rtl;
