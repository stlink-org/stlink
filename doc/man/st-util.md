% st-util(1) Open source version of the STMicroelectronics STLINK Tools | stlink
%
% Dec 2026

# NAME

st-util - Run GDB server to interact with STM32 device

# SYNOPSIS

*st-util* \[\<ARGS>...]

# DESCRIPTION
Start a GDB server to interact with a STM32 device.

If a port number is not specified using the **\--listen_port** option, the
default **4242** port will be used. The server accepts connections from the
same machine only, unless another address is given with **\--bind**.

The STLink device to use can be specified using the \--serial parameter.

Before writing to flash, the target is reset through SWD and halted at the
reset vector, so that the firmware on the target cannot interfere with the
flash loader. This step is skipped with \--no-reset and \--connect-under-reset.

# OPTIONS

-h, \--help
:   Print this help

-V, \--version
:   Print version information

-v*XX*, \--verbose=*XX*
:   Specify a specific verbosity level (0..99)

-v, \--verbose
:   Specify generally verbose logging

-p *4242*, \--listen_port=1234
:   Set the gdb server listen port. (default port: 4242)

\--bind *address*
:   Set the IPv4 address the gdb server listens on (default: 127.0.0.1). Use
    *0.0.0.0* to listen on all interfaces. A GDB client has full access to the
    target and may enable semihosting, there is no authentication: only do this
    on a trusted network, or use an SSH tunnel instead

-m, \--multi
:   Set gdb server to extended mode. st-util will continue listening for connections after disconnect.

-n, \--no-reset, \--hot-plug
:   Do not reset board on connection.

-u, \--connect-under-reset
:   Connect to the board before executing any instructions.

-F *1800k*, \--freq=1M
:   Set the frequency of the SWD/JTAG interface in kHz, or in MHz with the
    suffix M. Default: 1800 kHz (ST-LINK/V2), 1000 kHz (STLINK-V3)

\--semihosting
:   Enable ARM Semihosting: the file operations of the target are executed on
    the host, its console output (SYS_WRITEC, SYS_WRITE0) is written to stderr.
    The target can only access files in the working directory of st-util and
    below: absolute names and names with *..* are refused. GDB can switch it with
    *monitor semihosting enable* and *disable*

\--serial *serial*
:   Use a specific serial number.

\--remote *host[:port]*
:   Drive an ST-LINK served by st-server on another machine.

# SIGNALS

On Unix, *SIGINT* (Ctrl+C) and *SIGTERM* ask *st-util* to shut down.
It lets the current ST-LINK access finish, tries to resume the core and
closes the ST-LINK. It exits with status 1 for *SIGINT* and 0 for *SIGTERM*.
With \--remote, a blocking read may delay shutdown until data arrives.
*SIGPIPE* is ignored: if GDB closes the connection during a reply, *st-util*
handles it like any other disconnect. It tries to resume the core, then waits
for the next connection with \--multi or in extended mode, or else closes the
ST-LINK and exits.

During flash erase and programming, *st-util* checks for a signal before
each page. The flash may be only partly programmed. If a forced kill or a
crash leaves the ST-LINK unresponsive, unplug it and plug it back in.

# EXAMPLES

Run GDB server on port 4500 and connect to it

    $ st-util -p 4500
    $ gdb
    (gdb) target extended-remote localhost:4500

# SEE ALSO

st-flash(1), st-info(1), st-server(1)

# COPYRIGHT

This work is copyrighted. Stlink contributors.
See *LICENSE* file in the stlink source distribution.
