% st-trace(1) Open source version of the STMicroelectronics STLINK Tools | stlink
%
% Dec 2026

# NAME

st-trace - Print the SWO trace output of a STM32 device

# SYNOPSIS

*st-trace* \[*OPTIONS*\]

# DESCRIPTION

Configure the STM32 device and the STLink for serial wire output (SWO) tracing
and print the characters, which the firmware sends through port 0 of the
Instrumentation Trace Macrocell (ITM), to stdout. The trace runs until the
program is terminated (e.g. with Ctrl+C).

The trace frequency has to be derived from the core clock of the device: the
firmware sets the prescaler of the trace port itself, or the core frequency is
given with \--clock.

The ST-LINK/V2 supports tracing from firmware J13 with up to 2 MHz, the
STLINK-V3 with up to 24 MHz.

# OPTIONS

-h, \--help
:   Print this help

-V, \--version
:   Print version information

-v*XX*, \--verbose=*XX*
:   Specify a specific verbosity level (0..99)

-v, \--verbose
:   Specify generally verbose logging

-c *XX*, \--clock=*XX*
:   Specify the core frequency in Hz, optionally followed by k (kHz), m (MHz)
    or g (GHz), e.g. \--clock=180m

-t *XX*, \--trace=*XX*
:   Specify the trace frequency in Hz, optionally followed by k (kHz), m (MHz)
    or g (GHz), e.g. \--trace=2m. Default: 2 MHz

-n, \--no-reset
:   Do not reset board on connection.

-s *serial*, \--serial=*serial*
:   Use a specific serial number.

\--remote=*host[:port]*
:   Drive an ST-LINK served by st-server on another machine (best effort, for
    low latency links).

-f, \--force
:   Ignore most initialization errors

# EXAMPLES

Print the trace output of a device with a core clock of 180 MHz, sent at 2 MHz

    $ st-trace --clock=180m --trace=2m

# SEE ALSO

st-flash(1), st-info(1), st-util(1), st-server(1)

# COPYRIGHT

This work is copyrighted. Stlink contributors.
See *LICENSE* file in the stlink source distribution.
