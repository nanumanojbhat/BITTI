// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// dnsshim.h - force-included into every Android translation unit. Android has no /etc/resolv.conf for a static binary, so name
// resolution is done by BITTI itself over UDP against the servers the app passes in BITTI_DNS (the phone's own DNS servers).
#pragma once
#include <netdb.h>
#include <sys/socket.h>
int bitti_getaddrinfo(const char* node, const char* service, const struct addrinfo* hints, struct addrinfo** res);
void bitti_freeaddrinfo(struct addrinfo* ai);
#define getaddrinfo bitti_getaddrinfo
#define freeaddrinfo bitti_freeaddrinfo
