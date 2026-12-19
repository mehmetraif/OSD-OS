# openhi2txt in OSD/OS

[openhi2txt](https://github.com/inigomonyota/openhi2txt) reads MAME's high score files with hi2txt's game definitions. The High Scores module (`src/modules/highscores`) uses it as a library.

- **Version**: 0.6.0, commit `6ce7847`, with its submodule libchdr ([inigomonyota/libchdr](https://github.com/inigomonyota/libchdr), a fork of [rtissera/libchdr](https://github.com/rtissera/libchdr)) at commit `54895a8`, whose files are in `thirdparty/libchdr`.
- **Licence**: GPL-3.0, in `LICENSE.txt`, as OSD/OS's own. Its parts from others (RapidXML, zlib and minizip's headers, libchdr and the decoders in it) are listed in `THIRD_PARTY_NOTICES.md`; Settings → System → About shows libchdr's (`assets/licenses/libchdr.txt`).
- **Left out**: the prebuilt static zlib and minizip libraries for Windows builds (`thirdparty/zlib-static/lib`), the staging archive of game definitions the library doesn't read (`staging/hi2txt.identity.zip`), and the repository's `.github`, `.gitignore`, `.gitattributes` and `.gitmodules`, with libchdr's `.github` and `.gitignore`.
- **Changed**: `CMakeLists.txt` has an option of OSD/OS's, `OPENHI2TXT_SYSTEM_ZLIB`, which links the zlib and minizip CMake finds on Windows too (vcpkg's) in place of the left-out static ones, and leaves out what goes with those (`ZLIB_STATIC`, `/NODEFAULTLIB:zlib.lib`). Nothing else is changed.

OSD/OS builds the library alone (`OPENHI2TXT_BUILD_CLI` and `BUILD_TESTING` off), linked with the system's zlib and minizip (`libminizip-dev` on Debian and Raspberry Pi OS, Homebrew's `minizip` on a Mac), minizip's static library where it is there, and libchdr built in statically as openhi2txt's `CMakeLists.txt` sets it up: without its CD-ROM support, with its own Zstandard and LZMA decoders, which `cmake/openhi2txt.cmake` keeps out of the app's dynamic symbol table. Without minizip the app is built without High Scores' tables (`cmake/openhi2txt.cmake`).

To update it, copy a newer checkout over this folder, with its libchdr submodule's files in `thirdparty/libchdr`, leaving out the same files; apply the change above again, and note the commits above.
