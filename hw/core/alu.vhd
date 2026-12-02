-- =============================================================================
-- alu.vhd -- ALU 32-bit untuk RV32I(M)
-- Operasi RV32I   : add sub sll slt sltu xor srl sra or and
-- Operasi Ekstensi M (Langkah 7) : mul mulh mulhsu mulhu div divu rem remu
-- Referensi: Harris & Harris RISC-V Ed., Bagian 5.2.4, Tabel 7.3, dan Bab 6
--            (RV32M -- perkalian/pembagian perangkat keras)
-- =============================================================================
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.rv_pkg.all;

entity alu is
  port (
    a      : in  std_logic_vector(31 downto 0);
    b      : in  std_logic_vector(31 downto 0);
    op     : in  alu_op_t;
    result : out std_logic_vector(31 downto 0)
  );
end entity alu;

architecture rtl of alu is
begin
  process (a, b, op)
    variable sh      : integer range 0 to 31;
    -- [PENGEMBANGAN] Ekstensi M: operand diperlebar 1 bit (33 bit) sebelum
    -- dikalikan, supaya versi sign-extend dan zero-extend bisa dipakai
    -- bergantian lewat operator perkalian signed yang sama (lihat Harris &
    -- Harris Bab 6, atau implementasi picorv32/serv untuk trik yang sama).
    variable a_ext, b_ext : signed(32 downto 0);
    variable prod         : signed(65 downto 0);
  begin
    sh := to_integer(unsigned(b(4 downto 0)));
    case op is
      when ALU_ADD  => result <= std_logic_vector(unsigned(a) + unsigned(b));
      when ALU_SUB  => result <= std_logic_vector(unsigned(a) - unsigned(b));
      when ALU_SLL  => result <= std_logic_vector(shift_left(unsigned(a), sh));
      when ALU_SLT  =>
        if signed(a) < signed(b) then result <= x"00000001"; else result <= x"00000000"; end if;
      when ALU_SLTU =>
        if unsigned(a) < unsigned(b) then result <= x"00000001"; else result <= x"00000000"; end if;
      when ALU_XOR  => result <= a xor b;
      when ALU_SRL  => result <= std_logic_vector(shift_right(unsigned(a), sh));
      when ALU_SRA  => result <= std_logic_vector(shift_right(signed(a), sh));
      when ALU_OR   => result <= a or b;
      when ALU_AND  => result <= a and b;

      -- [PENGEMBANGAN] Ekstensi M (Langkah 7) -- diisi -----------------------
      when ALU_MUL =>                                   -- 32 bit rendah, tanda tak relevan
        prod := resize(signed(a), 33) * resize(signed(b), 33);
        result <= std_logic_vector(prod(31 downto 0));

      when ALU_MULH =>                                  -- a signed x b signed, 32 bit tinggi
        prod := resize(signed(a), 33) * resize(signed(b), 33);
        result <= std_logic_vector(prod(63 downto 32));

      when ALU_MULHSU =>                                -- a signed x b unsigned
        a_ext := resize(signed(a), 33);
        b_ext := signed('0' & b);                       -- bit 32 = 0 -> b tetap non-negatif
        prod  := a_ext * b_ext;
        result <= std_logic_vector(prod(63 downto 32));

      when ALU_MULHU =>                                 -- a unsigned x b unsigned
        a_ext := signed('0' & a);
        b_ext := signed('0' & b);
        prod  := a_ext * b_ext;
        result <= std_logic_vector(prod(63 downto 32));

      when ALU_DIV =>                                    -- pembagian bulat bertanda
        if b = x"00000000" then
          result <= (others => '1');                     -- bagi nol -> -1 (spesifikasi RV32M)
        elsif a = x"80000000" and b = x"FFFFFFFF" then
          result <= a;                                    -- overflow (INT_MIN / -1) -> INT_MIN
        else
          result <= std_logic_vector(signed(a) / signed(b));
        end if;

      when ALU_DIVU =>                                   -- pembagian bulat tak bertanda
        if b = x"00000000" then
          result <= (others => '1');                     -- bagi nol -> 0xFFFFFFFF
        else
          result <= std_logic_vector(unsigned(a) / unsigned(b));
        end if;

      when ALU_REM =>                                    -- sisa bagi bertanda (tanda = tanda a)
        if b = x"00000000" then
          result <= a;                                    -- bagi nol -> kembalikan a
        elsif a = x"80000000" and b = x"FFFFFFFF" then
          result <= (others => '0');                      -- overflow -> 0
        else
          result <= std_logic_vector(signed(a) rem signed(b));
        end if;

      when ALU_REMU =>                                   -- sisa bagi tak bertanda
        if b = x"00000000" then
          result <= a;                                    -- bagi nol -> kembalikan a
        else
          result <= std_logic_vector(unsigned(a) rem unsigned(b));
        end if;

      when others   => result <= (others => '0');
    end case;
  end process;
end architecture rtl;
