% st-flash(1) Open source version of the STMicroelectronics STLINK Tools | stlink
%
% Dec 2026

# NAME

st-flash - Flash binary files to STM32 device

# SYNOPSIS

*st-flash* \[*OPTIONS*\] read \[*FILE*\] \[*ADDR*\] \[*SIZE*\]

*st-flash* \[*OPTIONS*\] write *FILE* \[*ADDR*\]

*st-flash* \[*OPTIONS*\] write *VALUE*

*st-flash* \[*OPTIONS*\] erase \[*ADDR* *SIZE*\]

*st-flash* \[*OPTIONS*\] reset

# DESCRIPTION

Flash binary files to arbitrary sections of memory, or read arbitrary addresses
of memory out to a binary file.

You can use this instead of st-util(1) if you prefer, but remember to use the
**.bin** image, rather than the **.elf** file.

*ADDR*, *SIZE* and *VALUE* are decimal numbers, hexadecimal numbers with the
prefix 0x, octal numbers with a leading 0 or binary numbers with the prefix 0b.
The suffix k or M multiplies the number by 1024 or 1024 x 1024.

The STLink device to use can be specified using the \--serial parameter.

Ctrl+C and *SIGTERM* do not interrupt an erase, a write or a read that has
begun: st-flash completes it, closes the STLink device and ends with an error.
A second Ctrl+C ends st-flash at once, the STLink device may have to be plugged
in again then.

# COMMANDS

write *FILE* *ADDR*
:   Write firmware *FILE* to device starting from *ADDR*. The address selects
    the memory to write: flash, SRAM, option bytes or, with \--area otp, the
    OTP area

    Before programming, the target is reset through SWD and halted at the reset
    vector, so that the firmware on the target cannot interfere with the flash
    loader. This step is skipped with \--hot-plug and \--connect-under-reset.

    After writing the OTP area or a file into the option bytes, the target is
    reset. Intel HEX data for the OTP area or the option bytes must not leave
    gaps between its data records.

write *VALUE*
:   Write the 32 bit *VALUE* to the area given with \--area: option,
    option_boot_add, optcr, optcr1 or optcr2

read *FILE* *ADDR* *SIZE*
:   Read firmware from device starting from *ADDR* up to *SIZE* bytes to *FILE*

read \[*FILE*\]
:   Read the area given with \--area. The OTP area (otp) is read to *FILE*.
    The 32 bit value of option is printed or, with *FILE*, written to the
    file. The 32 bit value of option_boot_add, optcr, optcr1 or optcr2 is
    printed

erase
:   Perform a mass erasing of the device firmware, then reset the target

erase *ADDR* *SIZE*
:   Erase the flash pages from *ADDR* to *ADDR* + *SIZE*, which both have to be
    page boundaries, then reset the target

reset
:   Reset the target

# OPTIONS

The value of an option can also be given as \--option=*VALUE*.

\--version
:   Print version information

\--debug
:   Output extra debug information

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

\--remote *host\[:port\]*
:   Drive an ST-LINK served by st-server(1) on another machine
    (default port: 4500)

\--freq *FREQ*
:   Frequency of JTAG/SWD in kHz, or in MHz with the suffix M.
    Default: 1800 kHz (ST-LINK/V2), 1000 kHz (STLINK-V3)

\--flash *SIZE*
:   Size of the flash memory, instead of the size read from the device,
    e.g. 128k or 1M

\--format \{binary|ihex\}
:   Format of the file to read or write (default: binary).
    When writing with ihex, *ADDR* is not given

\--area *AREA*
:   Area to access, one of: main (default), system, otp, option,
    option_boot_add, optcr, optcr1, optcr2.
    Experimental: optcr1 on STM32F4 and optcr2. On STM32F7 option can only be
    read; the option bytes are written with optcr and optcr1

\--help, -h
:   Show help

# EXAMPLES

Flash `firmware.bin` to device

    $ st-flash write firmware.bin 0x8000000

Read firmware from device (4096 bytes)

    $ st-flash read firmware.bin 0x8000000 0x1000

Erase firmware from device

    $ st-flash erase

Read the option bytes

    $ st-flash --area=option read

# SEE ALSO

st-util(1), st-info(1), st-server(1)

# COPYRIGHT

This work is copyrighted. Stlink contributors.
See *LICENSE* file in the stlink source distribution.
