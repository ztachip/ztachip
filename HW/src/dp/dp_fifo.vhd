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

--------
-- This module is accepting DP instructions from mcore
-- Instructions are stored in a primary fifo and then forwarded to a secondary fifo
-- when specified conditions are met
-- There is a secondary fifo for each bus controlled by DP.
--------

library std;
use std.standard.all;
LIBRARY ieee;
USE ieee.std_logic_1164.all;
use IEEE.numeric_std.all;
use work.ztachip_pkg.all;
use work.config.all;

ENTITY dp_fifo IS
    port(
         -- Signal from Avalon bus...
         SIGNAL clock_in                 : IN STD_LOGIC;
         SIGNAL reset_in                 : IN STD_LOGIC;    

         SIGNAL writedata_in             : IN STD_LOGIC_VECTOR(dp_instruction_width_c-1 downto 0);
         SIGNAL wreq_in                  : IN STD_LOGIC;
         SIGNAL readdata1_out            : OUT STD_LOGIC_VECTOR(dp_instruction_width_c-1 downto 0);
         SIGNAL readdata2_out            : OUT STD_LOGIC_VECTOR(dp_instruction_width_c-1 downto 0);
         SIGNAL pre_readdata1_out        : OUT STD_LOGIC_VECTOR(dp_instruction_width_c-1 downto 0);
         SIGNAL pre_readdata2_out        : OUT STD_LOGIC_VECTOR(dp_instruction_width_c-1 downto 0);
         SIGNAL rdreq1_in                : IN STD_LOGIC;
         SIGNAL rdreq2_in                : IN STD_LOGIC;
         SIGNAL valid1_out               : OUT STD_LOGIC;
         SIGNAL valid2_out               : OUT STD_LOGIC;
         SIGNAL full_out                 : OUT STD_LOGIC;
         SIGNAL empty_out                : OUT STD_LOGIC;
         SIGNAL fifo_avail_out           : OUT std_logic_vector(dp_fifo_depth_c-1 DOWNTO 0)
    );
END dp_fifo;

ARCHITECTURE dp_fifo_behaviour of dp_fifo is

SIGNAL fifo_avail_r : std_logic_vector(dp_fifo_depth_c-1 DOWNTO 0);
SIGNAL wrusedw : std_logic_vector(dp_fifo_depth_c-1 DOWNTO 0);
SIGNAL full_r:std_logic;
SIGNAL empty:std_logic;
SIGNAL empty_normal:std_logic;
SIGNAL readdata:STD_LOGIC_VECTOR(dp_instruction_width_c-1 downto 0);
SIGNAL readdata_normal:STD_LOGIC_VECTOR(dp_instruction_width_c-1 downto 0);
SIGNAL wreq_normal:std_logic;
SIGNAL rdreq:std_logic;
SIGNAL rdreq_normal:std_logic;
SIGNAL valid1:std_logic;
SIGNAL valid2:std_logic;
SIGNAL readdata1:STD_LOGIC_VECTOR(dp_instruction_width_c-1 downto 0);
SIGNAL readdata2:STD_LOGIC_VECTOR(dp_instruction_width_c-1 downto 0);
SIGNAL valid1_r:std_logic;
SIGNAL valid2_r:std_logic;
SIGNAL readdata1_r:STD_LOGIC_VECTOR(dp_instruction_width_c-1 downto 0);
SIGNAL readdata2_r:STD_LOGIC_VECTOR(dp_instruction_width_c-1 downto 0);
SIGNAL rdreq1_r:STD_LOGIC;
-- Decide which data to copy on the same edge that registers the requests.
-- Only the two registered selects drive the wide instruction multiplexers.
SIGNAL promote_r, refill_r : std_logic;
attribute max_fanout : integer;
attribute max_fanout of promote_r, refill_r : signal is 64;
SIGNAL writeready:STD_LOGIC;
SIGNAL pause:STD_LOGIC;
SIGNAL readdata1_valid_r:STD_LOGIC;
SIGNAL readdata2_valid_r:STD_LOGIC;

BEGIN

fifo_avail_out <= fifo_avail_r;

full_out <= full_r or (not writeready);

empty_out <= empty_normal;

GEN1: IF (2**dp_fifo_depth_c) <= (min_mem_depth_c/2) GENERATE

fifo_i:scfifow
   generic map 
   (
        DATA_WIDTH=>dp_instruction_width_c,
        FIFO_DEPTH=>dp_fifo_depth_c
   )
   port map 
   (
        clock_in=>clock_in,
        reset_in=>reset_in,
        data_in=>writedata_in,
        write_in=>wreq_normal,
        writeready_out=>writeready,
        read_in=>rdreq_normal,
        q_out=>readdata_normal,
        wused_out=>wrusedw,
        empty_out=>empty_normal
   );

END GENERATE GEN1;

GEN2: IF (2**dp_fifo_depth_c) > (min_mem_depth_c/2) GENERATE

fifo_i:scfifo
   generic map 
   (
        DATA_WIDTH=>dp_instruction_width_c,
        FIFO_DEPTH=>dp_fifo_depth_c,
        LOOKAHEAD=>TRUE
   )
   port map 
   (
        clock_in=>clock_in,
        reset_in=>reset_in,
        data_in=>writedata_in,
        write_in=>wreq_normal,
        read_in=>rdreq_normal,
        q_out=>readdata_normal,
        ravail_out=>open,
        wused_out=>wrusedw,
        empty_out=>empty_normal,
        full_out=>open,
        almost_full_out=>open
   );
   writeready <= '1';

END GENERATE GEN2;

readdata1_out <= readdata1_r;

pre_readdata1_out <= readdata1;

valid1_out <= readdata1_valid_r;

readdata2_out <= readdata2_r;

pre_readdata2_out <= readdata2;

valid2_out <= readdata2_valid_r;

wreq_normal <= wreq_in;

rdreq_normal <= '1' when rdreq='1' and empty_normal='0' else '0';

empty <= empty_normal;

readdata <= readdata_normal; 

pause <= rdreq1_in or rdreq2_in;

process(clock_in,reset_in)
begin
    if reset_in='0' then
       valid1_r <= '0';
       valid2_r <= '0';
       readdata1_r <= (others=>'0');
       readdata2_r <= (others=>'0');
       rdreq1_r <= '0';
       promote_r <= '0';
       refill_r <= '1';
       readdata1_valid_r <= '0';
       readdata2_valid_r <= '0';
    else
        if clock_in'event and clock_in='1' then
           valid1_r <= valid1;
           valid2_r <= valid2;
           readdata1_r <= readdata1;
           readdata2_r <= readdata2;
           rdreq1_r <= rdreq1_in;
           -- Use the incoming valid bits here, alongside the assignments
           -- to valid1_r/valid2_r. An out-of-order read leaves slot 1 alone.
           promote_r <= valid2 and ((valid1 and rdreq1_in) or
                                    (not valid1 and not rdreq2_in));
           refill_r <= (not valid1) or (not valid2) or pause;
           readdata1_valid_r <= valid1 and (not pause) and (not((not valid1) and valid2));
           readdata2_valid_r <= valid2 and (not pause) and (not((not valid1) and valid2));
        end if;
    end if;
end process;

----------------------------------------------------------------------------------------
-- Fetch instructions from instruction FIFO
-- There are 2 instructions being fetched. Current instruction and next instruction
-- This allows instruction to be executed out of order. For example if current instruction
-- is currently cannot be executed, then next instruction will be executed ahead out of order
-- There can only be 1 instruction executed out of order
-----------------------------------------------------------------------------------------

-- Slot 1 holds its word until slot 2 moves up. Slot 2 can keep its
-- word only if both slots were full and neither was read. Preserve
-- lookahead data even when a slot is invalid.
readdata1 <= readdata2_r when promote_r='1' else readdata1_r;
readdata2 <= readdata when refill_r='1' else readdata2_r;
valid1 <= (valid1_r and not rdreq1_r) or promote_r;
valid2 <= (not empty) when refill_r='1' else valid2_r;
rdreq <= refill_r and not empty;

process(reset_in,clock_in)
begin
    if reset_in='0' then
        fifo_avail_r <= (others=>'0');
        full_r <= '0';
    else
        if clock_in'event and clock_in='1' then
            fifo_avail_r <= (not wrusedw);
            if(unsigned(not wrusedw) < to_unsigned(4,dp_fifo_depth_c)) then
               full_r <= '1';
            else
               full_r <= '0';
            end if;
        end if;
    end if;
end process;
end dp_fifo_behaviour;
