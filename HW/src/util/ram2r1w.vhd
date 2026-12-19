------------------------------------------------------------------------------
-- Copyright [2014] [Ztachip Technologies Inc]
--
-- Author: Vuong Nguyen
--
-- Licensed under the Apache License, Version 2.0 (the "License");
-- you may not use this file except in compliance with the License.
-- You may obtain a copy of the License at
--
-- http://www.apache.org/licenses/LICENSE-2.0
--
-- Unless required by applicable law or agreed to in writing, software
-- distributed under the License is distributed on an "AS IS" BASIS,
-- WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
-- See the License for the specific language governing permissions and
-- limitations under the License.
------------------------------------------------------------------------------
--
-- This module implements memory block with 2 read port and 1 write port
-- This is implemented by doubling the clock of a dual-port RAM
--
--
--                phase2          clock_x2
--                   |             |                clock
--                   V             V                  |
--                 +---+    +--------------+          V 1
-- read_addr1 ---->|0  |    |              |      +-------+
--                 |Mux|--->|              |--+---| Latch |--->read_data1
-- read_addr2 ---->|1  |    |              |  |   +-------+
--                 +---+    |   Dual-Port  |  +--------------->read_data2
--                          |    RAM       |
-- registered byte mask -->|              |
-- phase2 (write enable) ->|              |
--                          |              |
-- write_addr ------------->|              |
-- write_data ------------->|              |
--                          +--------------+
--
------------------------------------------------------------------------------

library std;
use std.standard.all;
LIBRARY ieee;
USE ieee.std_logic_1164.all;
use IEEE.numeric_std.all;
use work.ztachip_pkg.all;

ENTITY ram2r1w IS
   GENERIC (
        numwords_a                      : NATURAL;
        numwords_b                      : NATURAL;
        widthad_a                       : NATURAL;
        widthad_b                       : NATURAL;
        width_a                         : NATURAL;
        width_b                         : NATURAL
    );
    PORT (
        clock      : IN STD_LOGIC;
        clock_x2   : IN STD_LOGIC;
        address_a  : IN STD_LOGIC_VECTOR (widthad_a-1 DOWNTO 0);
        byteena_a  : IN STD_LOGIC_VECTOR (width_a/8-1 DOWNTO 0);
        data_a     : IN STD_LOGIC_VECTOR (width_a-1 DOWNTO 0);
        wren_a     : IN STD_LOGIC;
        address1_b : IN STD_LOGIC_VECTOR (widthad_b-1 DOWNTO 0);
        q1_b       : OUT STD_LOGIC_VECTOR (width_b-1 DOWNTO 0);
        address2_b : IN STD_LOGIC_VECTOR (widthad_b-1 DOWNTO 0);
        q2_b       : OUT STD_LOGIC_VECTOR (width_b-1 DOWNTO 0)
    );
END ram2r1w;

architecture ram2r1w_behaviour of ram2r1w is
-- The 1x rising edge coincides with every other 2x rising edge.
-- The toggle changes just after that shared edge. Its 2x copy catches
-- up on the intervening edge, so phase2 is asserted only for slot 2.
SIGNAL toggle_1x : STD_LOGIC := '0';
SIGNAL toggle_2x : STD_LOGIC := '0';
SIGNAL phase2 : STD_LOGIC;
SIGNAL address2_r:STD_LOGIC_VECTOR (widthad_b-1 DOWNTO 0);
SIGNAL address:STD_LOGIC_VECTOR (widthad_b-1 DOWNTO 0);
SIGNAL q_b:STD_LOGIC_VECTOR (width_b-1 DOWNTO 0);
SIGNAL q_latch:STD_LOGIC_VECTOR (width_b-1 DOWNTO 0);
SIGNAL address_a_r:STD_LOGIC_VECTOR (widthad_a-1 DOWNTO 0);
SIGNAL byteena_a_r:STD_LOGIC_VECTOR (width_a/8-1 DOWNTO 0) := (others=>'0');
SIGNAL data_a_r:STD_LOGIC_VECTOR (width_a-1 DOWNTO 0);

begin

q1_b <= q_latch;
q2_b <= q_b;
-- Keep the clock on clock / latch-enable pins, off the BRAM data mux.
process(clock_x2)
begin
   if rising_edge(clock_x2) then
      toggle_2x <= toggle_1x;
   end if;
end process;

phase2 <= toggle_1x xor toggle_2x;
-- Send the slot qualifier to the memory's common write enable. The
-- registered mask already includes wren_a. Keep the phase XOR out of
-- the per-byte logic and keep both address slots synchronized as before.
address <= address1_b when phase2='0' else address2_r;

process(clock)
BEGIN
   if clock'event and clock='1' then
      toggle_1x <= not toggle_1x;
      address2_r <= address2_b;
      address_a_r <= address_a;
      if wren_a='1' then
         byteena_a_r <= byteena_a;
      else
         byteena_a_r <= (others=>'0');
      end if;
      data_a_r <= data_a;
   end if;
end process;

sync_latch_i: SYNC_LATCH
   generic map
   (
      DATA_WIDTH=>width_b
   )
   port map
   (
      enable_in=>clock,
      data_in=>q_b,
      data_out=>q_latch
   );

ram2_i : DPRAM_BE
    GENERIC MAP (
        numwords_a=>numwords_a,
        numwords_b=>numwords_b,
        widthad_a=>widthad_a,
        widthad_b=>widthad_b,
        width_a=>width_a,
        width_b=>width_b
    )
    PORT MAP (
        address_a => address_a_r,
        byteena_a => byteena_a_r,
        clock0 => clock_x2,
        data_a => data_a_r,
        wren_a => phase2,
        address_b => address,
        q_b => q_b
    );

end ram2r1w_behaviour;
