/**
 * @file        maps.c
 * @brief       Runs ee's own search for its two pages on a PC, built with ST's real headers.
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
 * @note        maps.py builds it once per device and gives it the flash size and
 *              the options to play. The registers ee reads are real memory here,
 *              put at the addresses the chip has them at.
 */

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include <stdio.h>
#include <stdlib.h>

#if defined(_WIN32)
__declspec(dllimport) void *__stdcall VirtualAlloc(void *address, size_t size, unsigned long type, unsigned long access);
#else
#include <sys/mman.h>
#endif

#include "main.h"

/* Instructions a PC does not have. ee's search for its pages uses none. */
#undef __DSB
#undef __ISB
#undef __get_FAULTMASK
#undef __set_FAULTMASK
#undef __DCACHE_PRESENT
#undef HAL_ICACHE_MODULE_ENABLED
#define __DSB()                 ((void)0)
#define __ISB()                 ((void)0)
#define __get_FAULTMASK()       (0U)
#define __set_FAULTMASK(x)      ((void)(x))

#include "../../src/ee.c"

/*
 * ****************************************************************************************************
 * Macros
 * ****************************************************************************************************
*/

#define SET(reg, bit, on)       do { if (on) { (reg) |= (bit); } else { (reg) &= ~(bit); } } while (0)

#if defined(FLASH_BANK_2)
#define BANK_NAME(page)         (((page).bank == 0U) ? 0 : (((page).bank == FLASH_BANK_2) ? 2 : 1))
#else
#define BANK_NAME(page)         (((page).bank == 0U) ? 0 : 1)
#endif

/* Put 64 KB of memory where a register is. Asked for twice, the first stays. */
static void map(uintptr_t address)
{
    static uintptr_t have[16];
    static int       count = 0;
    int              i     = 0;

    address &= ~(uintptr_t)0xFFFFU;

    while ((i < count) && (have[i] != address))
    {
        i++;
    }

    if (i == count)
    {
        have[count++] = address;
#if defined(_WIN32)
        (void)VirtualAlloc((void *)address, 0x10000U, 0x3000U, 4U);
#else
        (void)mmap((void *)address, 0x10000U, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
#endif
    }
}

/* maps <KB> <two banks asked for, 0 or 1> <banks swapped, 0 or 1> <first page of the radio core, 0 for none> */
int main(int argc, char **argv)
{
    unsigned long kb    = strtoul(argv[1], NULL, 0);
    int           two   = atoi(argv[2]);
    int           swap  = atoi(argv[3]);
    unsigned long radio = strtoul(argv[4], NULL, 0);
    ee_page_t     page[2];
    int           found;

    (void)argc;
    (void)two;
    (void)swap;
    (void)radio;

    /* An H7R or H7S has 64 KB, always, and nothing to read it from. */
#if defined(FLASHSIZE_BASE)
    uintptr_t size_at = (uintptr_t)(FLASHSIZE_BASE);
#elif defined(FLASH_SIZE_DATA_REGISTER)
    uintptr_t size_at = (uintptr_t)(FLASH_SIZE_DATA_REGISTER);
#else
    static uint32_t unread;
    uintptr_t       size_at = (uintptr_t)&unread;
#endif

#if defined(FLASHSIZE_BASE) || defined(FLASH_SIZE_DATA_REGISTER)
    map(size_at);
#endif
    map((uintptr_t)FLASH);
#if defined(SYSCFG)
    map((uintptr_t)SYSCFG);
#endif
#if defined(STM32WB0) || defined(STM32WL3)
    /* Words, less one. */
    *(volatile uint32_t *)size_at = (uint32_t)((kb * 256U) - 1U);
#else
    *(volatile uint16_t *)size_at = (uint16_t)kb;
#endif

#if defined(FLASH_OPTCR_DB1M)
    SET(FLASH->OPTCR, FLASH_OPTCR_DB1M, two);
#endif
#if defined(FLASH_OPTCR_nDBANK)
    SET(FLASH->OPTCR, FLASH_OPTCR_nDBANK, !two);
#endif
#if defined(FLASH_OPTR_DBANK)
    SET(FLASH->OPTR, FLASH_OPTR_DBANK, two);
#endif
#if defined(FLASH_OPTR_DB1M)
    SET(FLASH->OPTR, FLASH_OPTR_DB1M, two);
#endif
#if defined(FLASH_OPTR_DB256K)
    SET(FLASH->OPTR, FLASH_OPTR_DB256K, two);
#endif
#if defined(FLASH_OPTR_DUALBANK)
    SET(FLASH->OPTR, FLASH_OPTR_DUALBANK, two);
#endif
#if defined(FLASH_OPTR_DUAL_BANK)
    SET(FLASH->OPTR, FLASH_OPTR_DUAL_BANK, two);
#endif
#if defined(FLASH_SALES_TYPE)
    /* A G0B1's HAL tells one bank from two by the package as well. */
    map((uintptr_t)PACKAGE_BASE);
    *(volatile uint32_t *)(uintptr_t)PACKAGE_BASE = (kb <= 128U) ? 0U : ((kb == 256U) ? FLASH_SALES_TYPE_0
                                                                                      : FLASH_SALES_TYPE_1);
#endif

#if defined(FLASH_OPTR_nSWAP_BANK)
    SET(FLASH->OPTR, FLASH_OPTR_nSWAP_BANK, !swap);
#elif defined(FLASH_OPTR_SWAP_BANK)
    SET(FLASH->OPTR, FLASH_OPTR_SWAP_BANK, swap);
#elif defined(STM32H5)
    SET(FLASH->OPTSR_CUR, FLASH_OPTSR_SWAP_BANK, swap);
#elif defined(SYSCFG_MEMRMP_FB_MODE)
    SET(SYSCFG->MEMRMP, SYSCFG_MEMRMP_FB_MODE, swap);
#elif defined(SYSCFG_MEMRMP_UFB_MODE)
    SET(SYSCFG->MEMRMP, SYSCFG_MEMRMP_UFB_MODE, swap);
#elif defined(SYSCFG_MEMRMP_SWP_FB)
    SET(SYSCFG->MEMRMP, SYSCFG_MEMRMP_SWP_FB, swap);
#endif

#if defined(FLASH_SFR_SFSA)
    FLASH->SFR = (radio != 0U) ? (uint32_t)(radio << FLASH_SFR_SFSA_Pos) : FLASH_SFR_FSD;
#endif

    found = (int)ee_locate(page);

    for (int i = 0; i < 2; i++)
    {
        printf("%d %lu %lu %lu %d\n", found, (unsigned long)page[i].address, (unsigned long)page[i].size,
               (unsigned long)page[i].number, BANK_NAME(page[i]));
    }

    return 0;
}
