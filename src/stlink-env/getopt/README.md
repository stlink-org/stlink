getopt_port
===========

[Kim Gräsman](http://grundlig.wordpress.com)
[@kimgr](http://twitter.com/kimgr)

An original implementation of `getopt` and `getopt_long` with limited GNU extensions.
Provided under the BSD license, to allow non-GPL projects to use `getopt`-style command-line parsing.

So far only built with Visual C++, but has no inherently non-portable constructs.

Intended to be embedded into your code tree -- `getopt.h` and `getopt.c` are self-contained and should work in any context.

Comes with a reasonable unit test suite.

See also:

 * [Full Win32 getopt port](http://www.codeproject.com/Articles/157001/Full-getopt-Port-for-Unicode-and-Multibyte-Microso) -- LGPL licensed.
 * [XGetOpt](http://www.codeproject.com/Articles/1940/XGetopt-A-Unix-compatible-getopt-for-MFC-and-Win32) -- No `getopt_long` support.
 * [Free Getopt](https://sourceforge.net/projects/freegetopt/) -- No `getopt_long` support.

For license terms, see LICENSE.txt.

Origin in stlink
----------------

Source: https://github.com/kimgr/getopt_port, commit c04a30e (2012-08-09). Imported in stlink commit 79d91786 (#602) under `src/getopt/`; only `getopt.c`, `getopt.h`, `LICENSE.txt` and `README.md` were taken over.

`LICENSE.txt` is the license file of that commit (converted to UTF-8, title line added), with the copyright years 2012-2023 of the upstream license file of commits 1515ad2 and 9d3d387, the later changes taken over (see below; upstream updated the years in commit ae4fe97, 2023-06-24).

The stlink copy has been modified since the import (`no_argument`, `required_argument` and `optional_argument` as macros, fixed-width integer types, code style).

Later upstream changes taken over into `getopt.c`:

- commit 1515ad2 (2023-06-24): in `getopt_long()` an exact match of a long option name takes precedence over abbreviations, so that an option whose name is a prefix of another option name can be given (test: `tests/getopt.c`)
- commit 9d3d387 (2024-03-03): explicit conversion of the option index for `longindex`; likewise the length of the option name is converted explicitly to the local fixed-width type

The other upstream changes after commit c04a30e are not included.
