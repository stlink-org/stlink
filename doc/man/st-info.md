% st-info(1) Open source version of the STMicroelectronics STLINK Tools | stlink
%
% Dec 2026

# NAME

st-info - Provides information about connected STLink and STM32 devices

# SYNOPSIS

*st-info* *COMMAND* \[*OPTIONS*\]

# DESCRIPTION

Provides information about connected STLink programmers and STM32 devices:
Serial code, flash, page size, sram, chipid, description, target voltage.

One command is given. \--probe lists all connected programmers, the other
commands use the first programmer found.

# COMMANDS

\--version
:   Print version information

\--probe
:   Display the summarized information of the connected programmers and devices

\--serial
:   Display the serial code of the programmer

\--flash
:   Display amount of flash memory available in the device (hexadecimal,
    in bytes)

\--pagesize
:   Display the page size of the device (hexadecimal, in bytes)

\--sram
:   Display amount of sram memory available in device (hexadecimal, in bytes)

\--chipid
:   Display the chip ID of the device

\--descr
:   Display textual description of the device

\--voltage
:   Display the target voltage in mV (ST-LINK/V2 from firmware J13, STLINK-V3)

# OPTIONS

The value of an option can also be given as \--option=*VALUE*.

\--connect-under-reset
:   Pull reset low while connecting

\--hot-plug
:   Connect without reset

\--freq *FREQ*
:   Frequency of JTAG/SWD in kHz, or in MHz with the suffix M.
    Default: 1800 kHz (ST-LINK/V2), 1000 kHz (STLINK-V3)

\--remote *host\[:port\]*
:   Use the ST-LINK served by st-server(1) on another machine
    (default port: 4500)

# EXAMPLES

Display information about connected programmers and devices

    $ st-info --probe
    Found 1 stlink programmers
      version:    V2J45S7
      serial:     57FF72067265575742132067
      flash:      131072 (pagesize: 128)
      sram:       20480
      chipid:     0x447
      dev-type:   STM32L0xxx_Cat_5
      voltage:    3270 mV

# SEE ALSO

st-util(1), st-flash(1), st-server(1)

# COPYRIGHT

This work is copyrighted. Stlink contributors.
See *LICENSE* file in the stlink source distribution.
