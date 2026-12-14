/* libwiiupdate is written for libogc2. Makefile.wii force-includes this header (-include) when it builds the
 * library against libogc, so the vendored sources stay as they are:
 *  - the library uses strcasestr, which newlib declares only under _GNU_SOURCE;
 *  - libogc2's if_config takes four arguments; libogc's takes a fifth, the number of attempts. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#if defined(__has_include)
#if __has_include(<network.h>)
#include <network.h>
#define if_config(ip, mask, gw, dhcp) if_config(ip, mask, gw, dhcp, 20)
#endif
#endif
