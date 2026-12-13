# 💾 ee

[![CI](https://github.com/nimaltd/ee/actions/workflows/ci.yml/badge.svg)](https://github.com/nimaltd/ee/actions/workflows/ci.yml)
[![Stars](https://img.shields.io/github/stars/nimaltd/ee?style=social)](https://github.com/nimaltd/ee)
[![License](https://img.shields.io/badge/license-Apache--2.0-blue)](LICENSE.md)

EEPROM emulation in the internal flash of an STM32, safe across a power cut, written in C for the STM32 HAL.

Keep a struct of settings in the chip's own flash, with no EEPROM on the board. `ee_read()` fills it at start up, `ee_write()` saves it, and a power cut at any moment leaves either the old settings or the new ones, never neither. It works on 24 STM32 families, bare metal or with FreeRTOS or ThreadX.

---

## ✨ What you get

- Safe across a power cut. Each save is added as a new copy, and the old one
  is not erased until a newer one is whole. Tested by cutting the power at
  every erase and every write of a long run of saves
- The flash lasts. With 64 bytes of data and 2 KB pages, a page is erased once
  every 56 saves: 560,000 saves for a page rated at 10,000 erases. Saving data
  that has not changed writes nothing
- 24 STM32 families, each erased and written the way its own HAL does it: by
  page, by sector or by address, with one bank or two, swapped or not
- The last two pages of the flash are found at run time, for any size of chip
  and whatever its option bytes say, or you choose where with one setting
- Data that changes size between versions of your firmware keeps what it can
- Half written flash, which a power cut can leave behind, is detected by its
  CRC and by the chip's own ECC, and passed over
- FreeRTOS, through CMSIS-RTOS v1 or v2, and ThreadX, by way of
  [osal](https://github.com/nimaltd/osal)
- Unit tested on every commit against a model of five kinds of flash, and
  built against ST's own headers for every family, with the two pages it picks
  checked against 125 real flash layouts

---

## 🔌 Supported families

| Family | ee erases | ee writes | A double ECC error is | You add |
|---|---|---|---|---|
| F0, F1, F3 | pages, 1 or 2 KB | 8 bytes at a time | not reported | nothing |
| F2, F4, F7 | sectors, 16 KB to 256 KB | 4 bytes, or less below 2.7 V, as [below](#f2-f4-and-f7-the-supply-voltage) | not reported | nothing |
| L0, L1 | pages of 128 or 256 bytes | 4 bytes | not reported | nothing |
| C0 | pages, 2 KB | 8 bytes | not reported | nothing |
| WB0, WL3 | pages, 2 KB | 4 bytes | not reported | nothing |
| G0, G4, L4, L5, U0, U3, WB, WL | pages, 2 to 8 KB | 8 bytes | an NMI | [`ee_nmi()`](#the-nmi-handler) |
| U5, WBA | pages, 4 or 8 KB | 16 bytes, or 8 on a WBA2x | an NMI | [`ee_nmi()`](#the-nmi-handler) |
| H5 | sectors, 8 KB | 16 bytes | an NMI | [`ee_nmi()`](#the-nmi-handler) |
| H7 | sectors, 128 KB, or 8 KB on an H7A3, H7B0 and H7B3 | 32 or 16 bytes | a bus fault, which ee handles itself | nothing |
| H7R/S | sectors, 8 KB | 16 bytes | a bus fault, which ee handles itself | nothing |

Not supported:

- **F750, H730 and H750.** Their flash is only one or two sectors, and ee needs two besides the one your program starts in. `ee_init()` returns `EE_ERR_INVALID`, and nothing is erased
- **C5 and G5.** ST's drivers for these have a new API, without the HAL functions ee calls
- **N6 and the MP families**, which have no internal flash

A family ee does not know stops the build with an `#error` that says so.

---

## 📁 Layout

```
src/    ee.h, ee.c, ee_config.h, ee_version.h
test/   host unit tests, run on a PC
```

Installed into a project, the code keeps its `src/` folder, with the README,
changelog and licence files around it. There is no `test/`: the section below
about the tests refers to this repository, not to an installed copy.

`ee_version.h` is for code that needs to know the version:
`#if EE_VERSION >= EE_VERSION_OF(5, 0, 0)`, or `EE_VERSION_STRING` to print it.

---

## ⚙️ Installing it

[libNIMA](https://github.com/nimaltd/libNIMA) copies the library into your project and adds it to your CMake, STM32CubeIDE, Keil, IAR or Makefile project for you. Your project file is backed up first.

Get it once per machine from [its releases page](https://github.com/nimaltd/libNIMA/releases/latest): the installer for Windows, macOS or Linux, which puts the `libnima` command on your PATH as well.

Then, from the root of your STM32 project:

```bash
libnima nimaltd/ee
```

ee locks through [osal](https://github.com/nimaltd/osal), so libNIMA puts osal in first, and asks for its folder like any library. If another library already brought osal into your project, that copy is kept and nothing is asked.

### From a downloaded zip

Downloaded this repository with **Code**, **Download ZIP**? Give libNIMA the zip in place of `nimaltd/ee`, with no need to unpack it:

```bash
libnima D:/Downloads/ee-main.zip
```

Only the files the library needs are copied into your project, and the zip is left alone. An unpacked folder works the same way. On a machine with no internet, give it the osal zip as well, `libnima D:/Downloads/ee-main.zip D:/Downloads/osal-main.zip`, so it does not try to fetch osal. [libNIMA's README](https://github.com/nimaltd/libNIMA#using-it) has every option, and how to install on a machine with no internet at all.

### Updating, and pinning a version

Run the same command again. The code is replaced, and your settings in `ee_config.h`, between its `USER CODE` lines, are kept. osal is updated only when ee needs a newer one, and your setting in `osal_config.h` is kept the same way.

By default you get the newest code on `main`. To hold a project on one version, add `--ref` with a commit:

```bash
libnima nimaltd/ee --ref 4ea4293
```

### Or copy the files in by hand

1. Copy `src/ee.h`, `src/ee_version.h` and `src/ee_config.h` into your project's `Core/Inc`
2. Copy `src/ee.c` into your project's `Core/Src`
3. Copy every header in the `src` folder of [osal](https://github.com/nimaltd/osal) into `Core/Inc`

### Or add the whole repository to a CMake build

If you keep this repository as a submodule rather than installing it:

```cmake
add_subdirectory(osal)     # ee needs it, and links it for you
add_subdirectory(ee)
target_link_libraries(${CMAKE_PROJECT_NAME} nimaltd::ee)

# ee is a static library, so it does not inherit your application's include
# paths and defines, and ee.h needs main.h and the HAL. A CubeMX project
# keeps them on the stm32cubemx target.
target_link_libraries(ee PRIVATE stm32cubemx)
```

The first `target_link_libraries` has no `PRIVATE` on purpose. CubeMX links your application without one, and CMake refuses to mix the two forms on one target. The settings come from `ee/src/ee_config.h` and `osal/src/osal_config.h`.

`libnima` avoids all of this: it writes an INTERFACE target instead, whose sources compile as part of your own target and inherit everything it has.

---

## 🔧 Configuration

Two settings, in `ee_config.h`, between its `USER CODE` lines:

```c
#define EE_ADDRESS                  0U
#define EE_TIMEOUT_MUTEX_MS         HAL_MAX_DELAY
```

| Setting | Means |
|---|---|
| `EE_ADDRESS` | Where the two pages ee uses start. `0` takes the last two pages of the flash, found at run time for any size of chip. Otherwise the address of the first page, with the second right after it |
| `EE_TIMEOUT_MUTEX_MS` | How long a call waits for another thread to finish with the flash. `HAL_MAX_DELAY` waits as long as it takes |

The RTOS your project runs is set in your `osal_config.h`, where every NimaLTD library that uses osal reads it:

```c
#define OSAL_RTOS           OSAL_RTOS_NONE
```

| Value | For |
|---|---|
| `OSAL_RTOS_NONE` | Bare metal, no RTOS |
| `OSAL_RTOS_CMSIS_V1` | FreeRTOS through CMSIS-RTOS v1, `cmsis_os.h` |
| `OSAL_RTOS_CMSIS_V2` | FreeRTOS through CMSIS-RTOS v2, `cmsis_os2.h` |
| `OSAL_RTOS_THREADX` | ThreadX, `tx_api.h` |

---

## 🗺️ Where the data lives

ee takes two pages of the flash, the last two unless `EE_ADDRESS` says otherwise, and erases them as it needs to. **Your program must not be in them.** A linker script from CubeMX gives the whole flash to the program, and a program that grows into the last two pages is erased by the first save that needs a new page. Keep it out by making the flash region in the `.ld` file two pages shorter. On a G431 with 128 KB and 2 KB pages:

```
FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 124K
```

`ee_capacity()` returns how much data fits, and `ee_init()` refuses anything bigger. It is one page less a few bytes for the headers, and at most 65535 bytes:

| Page | Capacity |
|---|---|
| 128 bytes, an L0 | 112 bytes |
| 2 KB, a G0, G4, L4 or C0 | 2032 bytes |
| 8 KB, an H5 or U5 | 8168 bytes |
| 128 KB, an F4 or H7 | 65535 bytes |

### F2, F4 and F7: big sectors

These erase sectors, not pages, and the last sectors are the biggest. So by default ee takes a large piece of the flash, and on a small chip most of it:

| Chip | Flash | ee takes, by default | Left for your program |
|---|---|---|---|
| F401xC, F411xC | 256 KB | the last 64 KB and 128 KB sectors, 192 KB | 64 KB |
| F401xE, F411xE, F446xE, F722xE | 512 KB | 256 KB | 256 KB |
| F405xG, F407xG | 1 MB | 256 KB | 768 KB |
| F429xI | 2 MB | 256 KB | 1792 KB |
| F746xG, and an F767xG with one bank | 1 MB | 512 KB | 512 KB |

Erasing one takes 1 to 2 s, and while it does, the CPU cannot read the flash, so the whole program stops.

The small sectors near the start are a better fit: on most F4 parts, sectors 1 and 2 are 16 KB each. Set `EE_ADDRESS` to `0x08004000`, and split the flash in the linker script so the vector table stays in sector 0 and the program starts at sector 3. On a 1 MB part:

```
FLASH_VECTORS (rx) : ORIGIN = 0x08000000, LENGTH = 16K
FLASH (rx)         : ORIGIN = 0x0800C000, LENGTH = 1024K - 48K
```

with `.isr_vector` placed in `FLASH_VECTORS` and every other section in `FLASH`. A sector erase is then about 0.3 s, and ee holds up to 16368 bytes. On an F74x to F77x the small sectors are 32 KB, so use `0x08008000` and start the program at `0x08018000`.

### F2, F4 and F7: the supply voltage

How many bytes these can write at once depends on the supply, and the HAL has to be told. ee reads it from `VDD_VALUE` in your `stm32f4xx_hal_conf.h`, or the F2 or F7 one, which CubeMX fills in from **VDD voltage (V)** in the RCC settings, 3.3 V unless you change it. From 2.7 V ee writes 4 bytes at a time, from 2.1 V 2 bytes, and below that 1. If your board runs below 2.7 V, make sure CubeMX knows, or the writes fail.

### Two banks

On a chip with two banks, the last two pages are in bank 2, and ee works out which bank each page is in, so a pair that straddles the two banks is fine too. What the option bytes say is read at run time, so the same code is right for each of these:

- one bank or two, where an option decides: an F42x to F47x with 1 MB, an F76x or F77x, G0B1, G47x, L4, L4+, L5, U3, U5 and WBA6x. On a G47x, L4+ or L5 the pages are twice the size with one bank, and on an F76x or F77x so are the sectors
- banks that have changed places, by the swap option or by a start from bank 2. ee goes by the addresses your program sees, so the last two pages are still the last two
- a smaller G47x or H74x, whose bank 2 does not follow bank 1. On a 256 KB G474 the second 128 KB starts at `0x08040000`, with nothing in between

**Changing one of these options later moves the data out of reach**: the pages are then others, or the same flash is at another address. Set the options first, then save.

If you update firmware by swapping the banks, each bank has its own last two pages. The new firmware looks in the ones that are now at the end, not in the ones the old firmware wrote, so it finds nothing, or the settings from before the last swap. Bring them across yourself if the two firmwares have to share them.

### WB and WL5x: the radio core

The top of a WB's flash belongs to its radio core, and your program can neither erase nor write it. How much is in the SFSA option, which changes with the radio stack you install, so ee reads it at run time and takes the two pages just below. **Install the radio stack before the first save**: a bigger one installed later moves the pages down, and the saved data is no longer found. A WL5x has the same option, and is treated the same way.

ee does not talk to the radio core. While a BLE, Thread or Zigbee stack runs on a WB, ST asks for hardware semaphores around each erase and write (AN5289), so save before you start the stack, or take them around `ee_write()` yourself. On a WBA, WB0 or WL3 the radio shares the one core, and an erase can hold it up for tens of milliseconds, so save when the radio is idle.

---

## 🚀 Getting started

```c
#include "ee.h"

typedef struct
{
    uint16_t volume;
    uint8_t  language;
    float    calibration;
} settings_t;

settings_t settings;

int main(void)
{
    /* ... HAL init ... */

    ee_init(&settings, sizeof(settings));

    if (ee_read() != EE_ERR_NONE)
    {
        /* A new chip, or nothing saved yet: the defaults. */
        settings.volume      = 50;
        settings.language    = 0;
        settings.calibration = 1.0f;
    }

    while (1)
    {
        /* ... when a setting changes ... */
        ee_write();
    }
}
```

`ee_init()` is given the data once, and keeps it where it is: `ee_read()` fills it from the flash, and `ee_write()` saves what it holds now.

Every function returns `EE_ERR_NONE` when it worked, which is 0. So check for it by name: `if (ee_write())` would mean "if it failed".

Saving data that has not changed writes nothing, so calling `ee_write()` more often than needed costs nothing but the compare. Each save that does change something adds a copy, and a full page costs an erase, so save when a value changes, not on a timer.

### The NMI handler

**On a G0, G4, L4, L5, U0, U3, U5, WB, WBA, WL or H5, add this to `NMI_Handler` in `stm32xxxx_it.c`.** Without it, a power cut at the wrong moment can stop your device at every start up.

```c
/* USER CODE BEGIN Includes */
#include "ee.h"
/* USER CODE END Includes */
```

```c
void NMI_Handler(void)
{
  /* USER CODE BEGIN NonMaskableInt_IRQn 0 */

  /* USER CODE END NonMaskableInt_IRQn 0 */
  /* USER CODE BEGIN NonMaskableInt_IRQn 1 */
  if (ee_nmi())
  {
    return;
  }
  while (1)
  {
  }
  /* USER CODE END NonMaskableInt_IRQn 1 */
}
```

The flash of these families keeps an ECC, a few extra bits for every 8 or 16 bytes, written along with them. A power cut while ee writes 8 bytes can leave them half written, with an ECC that does not match. The next time anything reads those bytes, the flash raises an NMI, and CubeMX's `NMI_Handler` waits there for ever. ee reads them once, at the next `ee_init()`, when it looks for the newest copy. `ee_nmi()` sees that the NMI came from ee's own read, clears it, and says true, and ee passes that copy over and uses the one before it.

Any other NMI, such as the clock security system, or an ECC error anywhere else in the flash, is not ee's, so `ee_nmi()` says false and the handler goes on as before. Putting it in the second `USER CODE` block, after CubeMX's own calls such as `HAL_RCC_NMI_IRQHandler()`, lets those see their NMI first.

How likely is it? On a G4, writing 8 bytes takes about 82 microseconds, so a 64 byte copy is written in about 0.75 ms. Saving once a minute, about one random power cut in 80,000 lands in that window. Saving from a power fail interrupt, when the supply starts to drop, is far more likely to: that is exactly the case this is for.

On every other family `ee_nmi()` always says false, so the same code builds everywhere. An H7 raises a bus fault for the same error rather than an NMI, and ee reads its pages in a way that turns that fault into a flag, so nothing needs adding there.

### When the data changes size

A new version of your firmware can add a field to the struct, or take one away. The first `ee_read()` after the change gives what the flash still has:

- **Grown:** the old copy fills the front of the struct, and the new fields keep what they held before `ee_read()`. Set them to their defaults first, then read
- **Shrunk:** the struct is filled from the front of the old copy, and the rest of it is dropped

The first `ee_write()` after that saves the new size. Add new fields at the end, so the old ones keep their places.

### With an RTOS

Set `OSAL_RTOS` in your `osal_config.h`, and `ee_init()` creates a mutex. Two threads can then call ee safely: the second waits for the first, for up to `EE_TIMEOUT_MUTEX_MS`. The data itself is yours: if two threads change it, guard it with a mutex of your own as well.

Start the RTOS first. With one set, call every ee function from a thread, `ee_init()` included, and never from `main()` before the kernel starts: the mutex needs a running RTOS.

```c
void StartDefaultTask(void *argument)
{
    ee_init(&settings, sizeof(settings));
    ee_read();

    for (;;)
    {
        /* ... */
    }
}
```

### What is safe to call from an interrupt

Only `ee_nmi()`, from `NMI_Handler`. Everything else erases or writes the flash, which can take seconds on an F4, and with an RTOS takes a mutex. Hand the save to a task or to the main loop instead, for example with [seq](https://github.com/nimaltd/seq).

---

## 🔍 How it works

Each of the two pages starts with a header: a magic number and the size of the data its copies hold. After it, the copies, one after another:

```
| sequence number | CRC-32 | data | erased up to a whole unit |
```

The sequence number goes up by one with each save, and the CRC-32 covers it and the data. A unit is 8 bytes, or the family's write size where that is bigger, and every copy starts on one. Nothing is ever written twice without an erase in between.

`ee_init()` reads both pages and takes the copy with the highest sequence number whose CRC matches, and notes where the next copy goes: after the last one written. `ee_write()` writes the copy there, sequence number and CRC first, and reads it back. When a page is full, the other page is erased and started, and the copy goes there. The newest copy stays in the full page until then, so whichever moment the power goes:

| The power goes while | What the next `ee_init()` finds |
|---|---|
| a copy is written | a copy whose CRC does not match, or with an ECC error. It is passed over, and the one before it is the newest. Its slot is never written again |
| the other page is erased | the newest copy, in the full page. The half erased page is erased again at the next save |
| the other page's header is written | the same. The page is started again at the next save |

So `ee_read()` after a power cut gives the data from before the save that was cut short, or from after it, if it got far enough. Never a mixture of both, and never nothing.

---

## 🧰 API

| Function | What it does |
|---|---|
| `ee_err_t ee_init(void *data, size_t size)` | Take the data to keep, from 1 byte to `ee_capacity()`, and find the newest copy the flash holds. Call it once |
| `ee_err_t ee_read(void)` | Fill the data from the newest copy |
| `ee_err_t ee_write(void)` | Save the data as it is now. Nothing is written when the newest copy already holds it |
| `ee_err_t ee_format(void)` | Erase both pages, forgetting every copy |
| `size_t ee_capacity(void)` | The most data `ee_init()` takes, in bytes. 0 when the flash has no two pages to use |
| `bool ee_nmi(void)` | Call first in `NMI_Handler`, and return when it says true. See [above](#the-nmi-handler) |

| Error | Means |
|---|---|
| `EE_ERR_NONE` | Done |
| `EE_ERR_INVALID` | A size of 0 or over `ee_capacity()`, an `EE_ADDRESS` that is not the start of a page inside the flash, or no `ee_init()` that worked |
| `EE_ERR_EMPTY` | From `ee_read()`: nothing saved yet. The data was left as it was |
| `EE_ERR_FLASH` | The flash refused an erase or a write, or what was written did not read back. The copy before is still there |
| `EE_ERR_TIMEOUT` | Another thread kept the flash for the whole of `EE_TIMEOUT_MUTEX_MS` |
| `EE_ERR_MUTEX` | The RTOS could not create the mutex, usually a heap that is too small, or refused it, as from an interrupt |

A `NULL` pointer to `ee_init()` is a bug in the calling code, so it is not returned as an error: `assert_param()` stops at it, the way the HAL does. That needs **Enable Full Assert** in CubeMX (Project Manager, Code Generator), which defines `USE_FULL_ASSERT`.

---

## 🧪 Running the tests

The tests run on your PC, not on hardware. The HAL calls land on a model of the flash that keeps the rules the real one does: nothing changes while it is locked, a unit is written only where the flash is erased, and an erase has to name a real page the way that family's HAL names it. The same tests are built seven times: for a model of a G4, an H5, an F4, an L0 and an H7, which between them cover every way ee erases and writes, for an F4 at 1.8 V, and with `ee_config.h` as it ships.

The power cut test writes a long run of saves, cutting the power at each erase and each write in turn, and leaving it half done: each bit that was to change has or has not, and on a family with ECC the unit may be left with a broken one, which raises the NMI or the bus fault the real chip would. After each cut, ee starts again as a reset would, and has to find the old data or the new, and go on saving from there.

A model is only as right as what it was told, so a second test checks ee against the real chips. `test/maps/maps.py` builds ee's own search for its two pages with ST's headers, runs it on your PC for 125 combinations of device, flash size and option bytes, and compares the addresses, sizes, sector numbers and banks with the ones in STM32CubeProgrammer. CI runs it for every family. To run it yourself, fetch ST's headers as [ci.yml](.github/workflows/ci.yml) does, and give it their folders.

You need cmake and any C compiler, nothing else: [Unity](https://github.com/ThrowTheSwitch/Unity) is vendored into `test/unity/`. One command does everything:

```bash
python test/run_tests.py
```

Add `--clean` to start from an empty build folder. If you prefer doing it by hand:

```bash
cmake -S . -B build -DEE_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

On hardware, a NUCLEO-H503RB was reset through its NRST pin 300 times, at random moments, while it saved as fast as it could: about 930,000 saves in all. After every reset the data was whole and no older than the last save the board had reported. In 22 of those starts the reset had left flash half written, and the chip raised 291 ECC NMIs between them, every one taken by `ee_nmi()`.

A NUCLEO-G431RB was reset 140 times the same way, by its NRST pin and by software, with the same result. 5 of those starts found flash half written, and `ee_nmi()` took all 10 ECC NMIs.

A NUCLEO-H743ZI and the H503RB were also run with their banks swapped and not swapped, and reset at random moments while they saved. Each time the data went to the last two sectors, the same sectors of the other bank were left alone, and no start found older data than it should.

---

## ⬆️ Coming from version 4

**The flash is used in a new way, so the first start with version 5 finds nothing saved**: `ee_read()` returns `EE_ERR_EMPTY` and your defaults are used. To carry the settings over, read them with version 4 in one firmware, and write them with version 5 in the next. Version 5 also takes two pages where version 4 took one, so shorten the flash in your linker script by one more page.

| Was | Is now |
|---|---|
| `ee.h`, `ee.c`, `ee_config.h` | `src/ee.h`, `src/ee.c`, `src/ee_config.h`, and osal |
| `bool ee_init(void *data, uint32_t size)` | `ee_err_t ee_init(void *data, size_t size)` |
| `void ee_read(void)` | `ee_err_t ee_read(void)` |
| `bool ee_write(void)`, `bool ee_format(void)` | `ee_err_t ee_write(void)`, `ee_err_t ee_format(void)` |
| `uint32_t ee_capacity(void)` | `size_t ee_capacity(void)` |
| `EE_MANUAL_CONFIG`, `EE_SELECTED_PAGE_SECTOR_NUMBER`, `EE_SELECTED_PAGE_SECTOR_SIZE`, `EE_SELECTED_BANK`, `EE_SELECTED_ADDRESS` | `EE_ADDRESS` alone |
| `ee_handle` | gone |

The one to watch: the functions used to return `true` when they worked, and now return `EE_ERR_NONE`, which is 0. The compiler finds every renamed function for you, but not this:

```c
if (ee_write())                 /* was */
if (ee_write() == EE_ERR_NONE)  /* is now */
if (ee_write())                 /* still compiles, and means "if it failed" */
```

And on the families with an ECC NMI, add [`ee_nmi()`](#the-nmi-handler) to `NMI_Handler`.

---

## 🛠️ Troubleshooting

**`ee_init()` returns `EE_ERR_INVALID`.** The data is bigger than `ee_capacity()`, or `EE_ADDRESS` is not the start of a page with another page after it inside the flash. The very first page is refused too, since your program starts there. On an F750, H730 or H750 there are no two pages to use, and `ee_capacity()` is 0.

**The saved data is gone after changing an option byte.** One bank or two, swapped banks, or on a WB a new radio stack: each can move the last two pages. See [above](#two-banks).

**The program stops working after some saves.** The program has grown into the last two pages, and ee erased part of it. Shorten the flash region in the linker script, as [above](#where-the-data-lives).

**The device stops in `NMI_Handler` after a power cut.** `ee_nmi()` is not in it. See [above](#the-nmi-handler).

**`EE_ERR_FLASH` from the first save after power up.** Error flags left set from before used to cause this, and ee clears them now. If it still happens, the pages may be write protected: check the option bytes with STM32CubeProgrammer. On an F2, F4 or F7 below 2.7 V, check that CubeMX [knows the supply](#f2-f4-and-f7-the-supply-voltage).

**Everything stops for a second or two during a save, on an F4 or F7.** That is a 128 KB sector being erased. Use the small sectors, as [above](#f2-f4-and-f7-big-sectors).

**`EE_ERR_MUTEX` from `ee_init()`.** The RTOS could not create the mutex, which almost always means its heap is full. Make `configTOTAL_HEAP_SIZE` bigger in CubeMX's FreeRTOS settings.

---

## 🤝 Contributing

Bug reports and pull requests are welcome. See [CONTRIBUTING.md](CONTRIBUTING.md) for the style rules and how to run the tests. Nothing to sign, just open a pull request.

---

## 💖 Support

I write these libraries in my own time and give them away, because good tools should be easy to get. If this one saved you an afternoon, there are two things that genuinely help:

**⭐ Star the repo.** It costs you one click, it helps other engineers find the library, and it is the main reason I keep going.

**☕ [Buy me a coffee on Ko-fi](https://ko-fi.com/nimaltd).** Any amount is a real motivation to keep writing, documenting and maintaining this work.

[![GitHub](https://img.shields.io/badge/GitHub-Follow-black?style=for-the-badge&logo=github)](https://github.com/NimaLTD)
[![YouTube](https://img.shields.io/badge/YouTube-Subscribe-red?style=for-the-badge&logo=youtube)](https://youtube.com/@nimaltd)
[![Instagram](https://img.shields.io/badge/Instagram-Follow-purple?style=for-the-badge&logo=instagram)](https://instagram.com/github.nimaltd)
[![LinkedIn](https://img.shields.io/badge/LinkedIn-Connect-blue?style=for-the-badge&logo=linkedin)](https://linkedin.com/in/nimaltd)
[![Email](https://img.shields.io/badge/Email-Contact-red?style=for-the-badge&logo=gmail)](mailto:nima.askari@gmail.com)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-Support-orange?style=for-the-badge&logo=ko-fi)](https://ko-fi.com/nimaltd)

---

## 📜 License

Apache License 2.0. See [LICENSE.md](LICENSE.md).

You are free to use this in commercial and closed source products. What the license asks in return is that you keep the copyright notice and pass along the [NOTICE](NOTICE) file, so the credit travels with the code.

The test folder vendors [Unity](https://github.com/ThrowTheSwitch/Unity) under its own MIT license, kept in [test/unity/LICENSE.txt](test/unity/LICENSE.txt). It is only used for testing and is not part of what you flash to a device.
