# Third-party software

| Part | Used for | Licence | Where |
|---|---|---|---|
| Mbed TLS 3.6.x | HTTPS in the Android engine, and TLS/DTLS for browser peers on both | Apache-2.0 OR GPL-2.0-or-later | https://github.com/Mbed-TLS/mbedtls |
| GNU C library (static) | Android engine runtime | LGPL-2.1-or-later | https://www.gnu.org/software/libc/ |
| GNU libstdc++ / libgcc (static, runtime exception) | C++ runtime | GPL-3.0-or-later with GCC Runtime Library Exception | https://gcc.gnu.org |
| libdatachannel, libjuice | WebRTC data channels and WebSocket for browser peers | MPL-2.0; the exact source is fetched by `tools/build_rtc.sh`, which also holds our one-line change | https://github.com/paullouisageneau/libdatachannel |
| usrsctp | SCTP inside WebRTC | BSD-3-Clause | https://github.com/sctplab/usrsctp |
| plog, JSON for Modern C++ | Parts of libdatachannel | MIT | https://github.com/SergiusTheBest/plog, https://github.com/nlohmann/json |
| Fluent UI System Icons (shapes) | Icons of the Windows app | MIT, Copyright (c) 2020 Microsoft Corporation | https://github.com/microsoft/fluentui-system-icons |
| Schibsted Grotesk | Font of the project page only | OFL-1.1, text in docs/fonts/OFL.txt | https://github.com/schibsted/schibsted-grotesk |
| mingw-w64 runtime | Windows build | ZPL-2.1 / public domain headers | https://www.mingw-w64.org |

Apache-2.0 notice for Mbed TLS: Copyright The Mbed TLS Contributors. Licensed under the Apache License 2.0; see LICENSES/Apache-2.0.txt.
