/**
 * @file        ee_version.h
 * @brief       The version of ee, written by libNIMA from libnima.yml.
 *
 * Change version: in libnima.yml, not this file. libNIMA writes it again on every
 * install, and its editor whenever it saves libnima.yml.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef EE_VERSION_H
#define EE_VERSION_H

#define EE_VERSION_MAJOR      5
#define EE_VERSION_MINOR      0
#define EE_VERSION_PATCH      0

/** The version as one number, for #if EE_VERSION >= EE_VERSION_OF(1, 2, 0). */
#define EE_VERSION_OF(major, minor, patch)  ((major) * 65536UL + (minor) * 256UL + (patch))
#define EE_VERSION            EE_VERSION_OF(EE_VERSION_MAJOR, EE_VERSION_MINOR, EE_VERSION_PATCH)

/** The version as text, such as "1.2.0", made from the three numbers. */
#define EE_VERSION_STRING     EE_VERSION_TEXT(EE_VERSION_MAJOR) "." \
                              EE_VERSION_TEXT(EE_VERSION_MINOR) "." \
                              EE_VERSION_TEXT(EE_VERSION_PATCH)
#define EE_VERSION_TEXT(x)    EE_VERSION_TEXT_(x)
#define EE_VERSION_TEXT_(x)   #x

#endif /* EE_VERSION_H */
