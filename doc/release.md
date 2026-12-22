Release
=======

This document describes the necessary steps for developers to create a release:

1. Update changelog and release date in `CHANGELOG.md` (the changelogs of the .deb and .rpm packages are derived from it)
2. Update `.version` with semantic version: `x.x.x`
3. Update `README.md` with semantic version `x.x.x` in commits badge
4. Update GitHub security policy (`SECURITY.md`)
5. If `doc/man/*.md` have changed, regenerate the manpages `doc/man/*.1` (requires `pandoc`):
   `cmake -B build/man -DSTLINK_GENERATE_MANPAGES=ON && cmake --build build/man --target manpages && cp build/man/doc/man/man1/*.1 doc/man/`
6. Merge `develop` into `master`
7. Create and push git tag and commits `git tag x.x.x`
8. Create binary packages (.rpm / .deb / .zip) with `make package && sh ./gen_binaries_win.sh`
9. Upload packages to the [release page](https://github.com/stlink-org/stlink/releases) of this project
10. Merge `master` into `develop` and `develop` into `testing`