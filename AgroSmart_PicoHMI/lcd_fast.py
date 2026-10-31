"""
lcd_fast.py - the two inner loops of the parallel display bus, compiled with MicroPython's viper
emitter (roughly 50 to 100 times faster than plain Python).

Both functions take cfg = array('I', [GPIO_OUT_SET address, GPIO_OUT_CLR address,
data-pins-and-WR mask, WR mask]) because viper functions accept at most four arguments.
Every byte is written as: WR low with the data lines cleared, data on the bus (written twice so the
data has settled), WR high - the controller latches on the rising edge of WR.

lcd.py imports this module inside try/except: if viper is not available the plain-Python versions
in lcd.py are used instead, which do exactly the same, slower.
"""

import micropython


@micropython.viper
def write(cfg, lut, buf, n: int):
    """Send n bytes of buf; lut maps each byte value to the GPIO mask of its data pins."""
    c = ptr32(cfg)
    st = ptr32(c[0])
    cl = ptr32(c[1])
    mask = c[2]
    wrm = c[3]
    tab = ptr32(lut)
    b = ptr8(buf)
    i = 0
    while i < n:
        m = tab[b[i]]
        cl[0] = mask
        st[0] = m
        st[0] = m
        st[0] = wrm
        i += 1


@micropython.viper
def fill(cfg, hi: uint, lo: uint, n: int):
    """Send the two-byte pixel (hi, lo masks, already mapped through the lut) n times."""
    c = ptr32(cfg)
    st = ptr32(c[0])
    cl = ptr32(c[1])
    mask = c[2]
    wrm = c[3]
    if hi == lo:  # both bytes the same: put it on the bus once and only strobe WR
        cl[0] = mask
        st[0] = hi
        st[0] = hi
        st[0] = wrm
        i = n * 2 - 1
        while i > 0:
            cl[0] = wrm
            cl[0] = wrm
            st[0] = wrm
            i -= 1
    else:
        while n > 0:
            cl[0] = mask
            st[0] = hi
            st[0] = hi
            st[0] = wrm
            cl[0] = mask
            st[0] = lo
            st[0] = lo
            st[0] = wrm
            n -= 1
