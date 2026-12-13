/**
 * @file        stubs.c
 * @brief       What ee.c calls besides its search for the two pages, for the flash map test.
 * @version     5.0.0
 *
 * @author      Nima Askari (NimaLTD)
 * @website     https://nimaltd.com
 * @email       nima.askari@gmail.com
 * @github      https://www.github.com/nimaltd
 * @linkedin    https://www.linkedin.com/in/nimaltd
 * @youtube     https://www.youtube.com/@nimaltd
 * @instagram   https://instagram.com/github.nimaltd
 *
 * @copyright   (c) 2026 Nima Askari (NimaLTD)
 *              SPDX-License-Identifier: Apache-2.0
 *              See LICENSE.md in the project root for the full license text.
 *
 * @note        Never run, only linked, so none of it needs the types the HAL
 *              gives it.
 */

#define STUB(name) int name(void); int name(void) { return 0; }

STUB(HAL_FLASH_Program)
STUB(HAL_FLASH_Unlock)
STUB(HAL_FLASH_Lock)
STUB(HAL_FLASHEx_Erase)
STUB(HAL_GetTick)
STUB(osal_mutex_create)
STUB(osal_mutex_lock)
STUB(osal_mutex_unlock)
STUB(assert_failed)
