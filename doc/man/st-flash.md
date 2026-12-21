% st-flash(1) Open source version of the STMicroelectronics STLINK Tools | stlink
%
% Feb 2023

# NAME

st-flash - Flash binary files to STM32 device

# SYNOPSIS

*st-flash* \[*OPTIONS*\] \{read|write|erase\} \[*FILE*\] \<ADDR\> \<SIZE\>

# DESCRIPTION

Flash binary files to arbitrary sections of memory, or read arbitrary addresses
of memory out to a binary file.

You can use this instead of st-util(1) if you prefer, but remember to use the
**.bin** image, rather than the **.elf** file.

Use hexadecimal format for the *ADDR* and *SIZE*.

The STLink device to use can be specified using the --serial parameter.

# COMMANDS

write *FILE* *ADDR*
:   Write firmware *FILE* to device starting from *ADDR*

    Before programming, the target is reset through SWD and halted at the reset
    vector, so that the firmware on the target cannot interfere with the flash
    loader. This step is skipped with \--hot-plug and \--connect-under-reset.

    After writing the OTP area or a file into the option bytes, the target is
    reset. Intel HEX data for the OTP area or the option bytes must not leave
    gaps between its data records.

read *FILE* *ADDR* *SIZE*
:   Read firmware from device starting from *ADDR* up to *SIZE* bytes to *FILE*

erase
:   Perform a mass erasing of the device firmware, then reset the target

reset
:   Reset the target

# OPTIONS

\--version
:   Print version information

\--debug
:   TODO

\--reset
:   Reset the target after the command has finished. Not repeated after an
    erase, the reset command or writing the OTP area or a file into the option
    bytes, which reset the target already

\--connect-under-reset
:   Pull reset low while connecting

\--hot-plug
:   Connect without reset

\--opt
:   Enable ignore ending empty bytes optimization (flash and OTP area, not the
    option bytes)

\--mass-erase
:   Mass erase before writing

\--serial *iSerial*
:   Serial number of ST-LINK device to use

\--freq *FREQ*
:   Frequency of JTAG/SWD in kHz, or in MHz with the suffix M.
    Default: 1800 kHz (ST-LINK/V2), 1000 kHz (STLINK-V3)

\--flash=fsize
:   Where fsize is the size in decimal, octal, or hex followed by an optional multiplier 
'k' for KB, or 'm' for MB.
Use a leading "0x" to specify hexadecimal, or a leading zero for octal.

\--format \{binary|ihex\}
:   Format of the file to read or write (default: binary).
    When writing with ihex, specifying *ADDR* is not needed

\--area *AREA*
:   Area to access, one of: main (default), system, otp, option,
    option_boot_add, optcr, optcr1

\--help, -h
:   Show help

# EXAMPLES

Flash `firmware.bin` to device

    $ st-flash write firmware.bin 0x8000000

Read firmware from device (4096 bytes)

    $ st-flash read firmware.bin 0x8000000 0x1000

Erase firmware from device

    $ st-flash erase

# SEE ALSO

st-util(1), st-info(1)

# COPYRIGHT

This work is copyrighted. Stlink contributors.
See *LICENSE* file in the stlink source distribution.
