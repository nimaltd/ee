/**
 * @file        ee_config.h
 * @brief       Build time configuration for the ee library.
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
 * @note        Your settings go between the USER CODE markers. The installer
 *              replaces the rest of this file on every update and keeps what
 *              is between them, so a setting you changed is never lost.
 */

#ifndef EE_CONFIG_H
#define EE_CONFIG_H

/*
 * ****************************************************************************************************
 * Configuration
 * ****************************************************************************************************
*/

/* USER CODE BEGIN EE_CONFIGURATION */

/* Where the two pages ee uses start. 0 takes the last two pages of the flash,
   the usual place, found at run time for any size of chip. Otherwise the
   address of the first of the two, at the start of a page, with the second
   page right after it. Keep your code out of both: see the README. */
#define EE_ADDRESS                  0U

/* Waiting for another thread to finish with the flash. HAL_MAX_DELAY waits as
   long as it takes. */
#define EE_TIMEOUT_MUTEX_MS         HAL_MAX_DELAY

/* USER CODE END EE_CONFIGURATION */

#endif /* EE_CONFIG_H */
