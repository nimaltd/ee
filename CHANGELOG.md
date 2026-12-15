# Changelog

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project follows [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [5.0.0] - 2026-12-13

Written again from the start. The way the flash is used is new, so a chip
written by version 4 reads as empty the first time: see below.

### Changed

- **A power cut no longer loses the data.** Version 4 erased its page and then
  wrote the data into it, so a power cut in between, 20 ms on an F1 and up to
  2 s for a 128 KB sector of an F4, lost everything (issue 11). Version 5 uses
  two pages and adds each save as a new copy, with a sequence number and a
  CRC-32, after the last one. A page is erased only when it is full, and only
  the page without the newest copy, so the newest copy is always whole
  somewhere. A power cut at any moment leaves the data before the save or
  after it, never neither.
- **The flash lasts far longer.** Version 4 erased on every save, so a page
  rated for 10,000 erases was worn out after 10,000 saves: about a week at one
  save a minute. With 64 bytes of data and 2 KB pages, version 5 erases a page
  once every 56 saves, which is 560,000 saves, more than a year at one a
  minute. Saving data that has not changed writes nothing at all.
- **Every name and return type changed.** Code written for version 4 will not
  compile, or will compile and mean the opposite, until it is updated:

  | Was | Is now |
  |---|---|
  | `ee.h`, `ee.c`, `ee_config.h` at the top of the repository | `src/ee.h`, `src/ee.c`, `src/ee_config.h` |
  | `bool ee_init(void *data, uint32_t size)` | `ee_err_t ee_init(void *data, size_t size)` |
  | `void ee_read(void)` | `ee_err_t ee_read(void)` |
  | `bool ee_write(void)` | `ee_err_t ee_write(void)` |
  | `bool ee_format(void)` | `ee_err_t ee_format(void)` |
  | `uint32_t ee_capacity(void)` | `size_t ee_capacity(void)` |
  | `EE_MANUAL_CONFIG` and the four `EE_SELECTED_` settings | `EE_ADDRESS` alone. The page, sector and bank are worked out from it |
  | the global `ee_handle` | gone |

  Success is now `EE_ERR_NONE`, which is 0. So `if (ee_write())` becomes
  `if (ee_write() == EE_ERR_NONE)`. A plain rename still compiles and means
  "if it failed", so check every call.
- **It takes two pages rather than one**: the last two of the flash, or the two
  at `EE_ADDRESS`. Keep your code out of both, as the README says.
- **`ee_read()` with nothing written leaves your data alone** and returns
  `EE_ERR_EMPTY`. Version 4 copied the erased flash into it, so the data came
  back as all 0xFF bytes. Set your defaults when it says `EE_ERR_EMPTY`.
- `ee_capacity()` is one page less one unit and 8 bytes, up to 65535 bytes:
  2032 bytes with 2 KB pages. Version 4 gave the whole page.
- The RTOS is reached through [osal](https://github.com/nimaltd/osal), which the
  installer puts in with ee, and is set once in `osal_config.h` for every library
  that uses osal. With an RTOS, every call has to come from a thread once the
  RTOS runs, `ee_init()` included.
- Installed with [libNIMA](https://github.com/nimaltd/libNIMA).
  `ee_config.h` is replaced on every update, and the settings between its
  `USER CODE` lines are kept.
- Licence changed from GPLv2 or commercial to Apache-2.0.
- **The `CMakeLists.txt` at the top is for your project only**, an INTERFACE
  target like the one libnima writes, so `add_subdirectory()` and one
  `target_link_libraries()` are enough. Delete the
  `target_link_libraries(ee PRIVATE stm32cubemx)` line the README asked for
  before. The host tests moved to a CMake project of their own, in `test/`.

### Added

- 24 STM32 families: C0, F0, F1, F2, F3, F4, F7, G0, G4, H5, H7, H7R/S, L0, L1,
  L4, L5, U0, U3, U5, WB, WB0, WBA, WL and WL3. H7, U3 and U5 were asked for in
  issues 19, 20, 24 and 39. Each one is erased and written the way its own HAL
  does it, and CI builds ee against ST's own headers for every one.
- `ee_nmi()`, for the families whose flash raises an NMI on a double ECC error:
  G0, G4, L4, L5, U0, U3, U5, WB, WBA, WL and H5. A power cut in the middle of
  a save can leave a unit half written, and reading it raises that NMI. Called
  first in `NMI_Handler`, it ends the NMI when ee caused it, and ee passes the
  half written copy over. On an H7 the same error is a bus fault, which ee
  handles by itself.
- Data that changes size between versions of your firmware: a copy from before
  it grew fills the front of it, and one from before it shrank gives what still
  fits.
- Error values that say what went wrong: `EE_ERR_INVALID`, `EE_ERR_EMPTY`,
  `EE_ERR_FLASH`, `EE_ERR_TIMEOUT` and `EE_ERR_MUTEX`.
- A real mutex with an RTOS, through osal.
- The option bytes that change the flash, read at run time: one bank or two on
  an F42x to F47x, F76x, F77x, G0B1, G47x, L4, L4+, L5, U3, U5 and WBA6x, and
  banks that have changed places. The gap between the banks of a smaller G47x or
  H74x is known too.
- The top of a WB's flash, which belongs to its radio core, is left alone: the
  two pages are the last below it.
- F2, F4 and F7 below 2.7 V, which write 2 bytes or 1 at a time, from the supply
  set in CubeMX.
- A chip with only one or two sectors, an F750, H730 or H750, is refused, rather
  than losing the program in them.
- Every save is read back, and one that does not read back is reported.
- Host unit tests, run with `python test/run_tests.py` against a model of five
  kinds of flash. The power is cut at every erase and write of a long run of
  saves, leaving each half done, and ee has to find the old data or the new
  every time.
- `test/maps/maps.py`, which builds ee with ST's headers and checks the two pages
  it picks against 125 real flash layouts.
- CMake build, and a `libnima.yml` for installing with libNIMA, from GitHub or
  from a downloaded zip.
- `ee_version.h`, with `EE_VERSION` for `#if` and `EE_VERSION_STRING` to print.
  The version is written once, in `libnima.yml`, and the files carry no
  `@version` line.

### Fixed

- `doubleWord` misspelled, which broke every family that writes double words
  (issue 43).
- The bank held in a `uint8_t`, which turned bank 2 of a G0B1 into 0 (issue 44).
- A HardFault on an H5 or U5 reading the flash size with the instruction cache
  on (issue 38). ee turns the cache off while it reads its pages and the flash
  size, and on again after.
- The flash error flags left from before, such as OPTVERR after power up on an
  L4 or G4, made the first save fail. They are cleared first now.

## [4.0.0]

The last version with one page, erased on every save. Tagged as `v4.0.0`.
