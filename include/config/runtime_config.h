#pragma once

#ifndef KCAN_WIFI_SSID
#if defined(__has_include)
#if __has_include("local_config.h")
#include "local_config.h"
#endif
#endif
#endif

#ifndef KCAN_WIFI_SSID
#define KCAN_WIFI_SSID "YourNetworkName"
#endif

#ifndef KCAN_WIFI_PASSWORD
#define KCAN_WIFI_PASSWORD "YourNetworkPassword"
#endif

#ifndef KCAN_KRPC_HOST
#define KCAN_KRPC_HOST "192.168.1.100"
#endif

#ifndef KCAN_KRPC_PORT
#define KCAN_KRPC_PORT 50000
#endif
