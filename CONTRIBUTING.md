# Contributing

Thanks for wanting to help. Bug reports, fixes and new features are all welcome.
There is no contributor agreement to sign: under section 5 of the Apache Licence
2.0, anything you submit for inclusion is covered by the project's own licence.

## Reporting a bug

Open an issue and include the exact STM32 part number, its flash size, your
`EE_ADDRESS` and the size you pass to `ee_init()`, the RTOS set in your
`osal_config.h`, the error value you got back, and the smallest piece of code
that shows the problem. A failing test is even better, see below.

## Making a change

1. Add or update a test in `test/test_ee.c` that fails before your change and
   passes after it. The HAL calls land on a model of the flash, in the same
   file, which can cut the power at any erase or write and give a unit a
   broken ECC. `test/stub/main.h` stands in for the HAL of five families, and
   the file is built once for each. osal is a fake in `test/fake/osal.h`,
   implemented in the same file, so a test can hold or refuse the mutex. If a
   change cannot be covered by a test, say why in the pull request.
2. Run the tests:

   ```bash
   python test/run_tests.py
   ```

   This builds and runs the suite, once for each kind of flash the stub
   models, once more for an F4 at 1.8 V, and once with `ee_config.h` as it
   ships. ee reaches the RTOS only through osal, and osal's own tests cover
   each RTOS.

3. Match the existing code style. The short version: 4 spaces and no tabs, Allman
   braces, `snake_case`, every file scope name prefixed with `ee_`, a Doxygen
   block on every public function, section banners at 103 columns, and comments
   in plain 7-bit ASCII with no em dashes. A `.clang-format` in the project root
   handles the mechanical parts:

   ```bash
   clang-format -i src/ee.c src/ee.h
   ```

4. Keep vendor code out of the library. `src/ee.h` includes only the standard
   headers, `main.h` for the HAL, and `osal.h` for the mutex. Nothing RTOS
   specific belongs in ee: it goes in osal. That is what lets the tests replace
   all of them on a PC.
5. A new family goes in the block at the top of `src/ee.c`, spelled the way
   its own HAL spells it, in the matrix of `.github/workflows/ci.yml`, so CI
   builds it against ST's headers, and in the table of `test/maps/maps.py`, one
   line for each size and option that moves its last two pages. Take the
   addresses from the reference manual or STM32CubeProgrammer, not from what ee
   answers.

## What CI checks

Every pull request runs two jobs, and both must be green:

- the full test suite on Ubuntu, with `-Wall -Wextra -Wpedantic -Werror`
- for every STM32 family, the flash maps of `test/maps/maps.py`, and a cross
  compile of `src/ee.c` against ST's own HAL and CMSIS headers and the real
  osal, with the same warning settings, and once for each RTOS setting

Warnings are errors, so a build that warns will not merge.

## Questions

Open an issue, or reach me at nima.askari@gmail.com.
