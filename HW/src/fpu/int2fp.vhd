library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

-- Input -> combinational stage 1 -> rising-edge register -> stage 2 -> output.
-- ena_in='1': signed INT32 to float32, truncating toward zero.
-- ena_in='0': preserve all 32 input bits through both processing stages.
-- Enable and sign are captured with data. No input or output registers.
-- The middle register bank uses an active-low asynchronous reset.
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
    signal zero_q    : std_logic;
    signal bytes_q   : unsigned(1 downto 0);

    -- Test abs(value) < 2**bits directly on the signed representation.
    -- For a negative input the high bits must be ones and the low field
    -- must be nonzero. The latter excludes exactly -2**bits.
    function fits_magnitude(value:std_logic_vector(31 downto 0); bits:positive)
        return std_logic is
    begin
        if value(31)='0' then
            if unsigned(value(31 downto bits))=0 then
                return '1';
            end if;
        elsif value(31 downto bits)=(31 downto bits=>'1') and
              unsigned(value(bits-1 downto 0))/=0 then
            return '1';
        end if;
        return '0';
    end function;
    signal small8,small16,small24 : std_logic;
begin
    -- Stage 1: conditional absolute value; disabled means exact passthrough.
    -- Gating the negate bit avoids a separate 32-bit stage-1 bypass mux.
    negate_s1 <= input_in(31) and ena_in;
    data_s1 <= (unsigned(input_in) xor
                unsigned'(31 downto 0 => negate_s1))
               + unsigned'(0 downto 0 => negate_s1);

    -- Compute the whole-byte shift in parallel with the absolute value.
    -- This leaves only the within-byte normalization after the register.
    small8  <= fits_magnitude(input_in,8);
    small16 <= fits_magnitude(input_in,16);
    small24 <= fits_magnitude(input_in,24);

    process(clock_in,reset_in)
    begin
        if(reset_in='0') then
            data_q <= (others => '0');
            sign_q <= '0';
            ena_q <= '0';
            zero_q <= '1';
            bytes_q <= (others=>'0');
        else
            if clock_in'event and clock_in='1' then
                data_q <= data_s1;
                sign_q <= input_in(31);
                ena_q <= ena_in;
                if unsigned(input_in)=0 then
                    zero_q <= '1';
                else
                    zero_q <= '0';
                end if;
                bytes_q(1) <= small16;
                bytes_q(0) <= small8 or (small24 and not small16);
            end if;
        end if;
    end process;

    -- Stage 2 preserves the exact bypass and truncation behavior.
    process(data_q, sign_q, ena_q, zero_q, bytes_q)
        variable v        : unsigned(31 downto 0);
        variable distance : unsigned(4 downto 0);
    begin
        output_out <= std_logic_vector(data_q);
        if ena_q = '1' then
            distance := bytes_q & "000";
            case bytes_q is
                when "11" => v := data_q(7 downto 0) & x"000000";
                when "10" => v := data_q(15 downto 0) & x"0000";
                when "01" => v := data_q(23 downto 0) & x"00";
                when others => v := data_q;
            end case;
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
            if zero_q = '0' then
                output_out <= sign_q &
                    std_logic_vector(to_unsigned(158, 8) - resize(distance, 8)) &
                    std_logic_vector(v(30 downto 8));
            end if;
        end if;
    end process;
end architecture rtl;
