"""Start the i.MX25 at the clock speeds the console's bootloader would set.

The emulator loads the firmware directly, so the bootloader never runs and the
chip stays at its reset clocks (IPG 33 MHz). The firmware's timers assume
66.5 MHz, so console time (meters, timeouts) ran at half speed.
"""
import os
import pathlib

Q = pathlib.Path(os.environ.get("QEMU_DIR", "/root/qemu"))
p = Q / "hw/misc/imx25_ccm.c"
s = p.read_text()

old = """    /* 
     * The value below gives:
     * CPU = 133 MHz, AHB = 66,5 MHz, IPG = 33 MHz. 
     */
    s->reg[IMX25_CCM_CCTL_REG]  = 0xd0030000;
"""

new = """    /*
     * X32: CPU = 266 MHz, AHB = 133 MHz, IPG = 66.5 MHz, as left by the
     * bootloader, which direct kernel loading skips.
     */
    s->reg[IMX25_CCM_CCTL_REG]  = 0x50030000;
"""

if new in s:
    print("clock patch: already applied")
elif s.count(old) == 1:
    p.write_text(s.replace(old, new))
    print("clock patch: applied")
else:
    raise SystemExit("clock patch: unexpected imx25_ccm.c contents")
