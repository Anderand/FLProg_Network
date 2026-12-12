/*
 * FLProg_Network — public Ethernet umbrella header.
 * Existing generated projects may keep including <flprogEthernet.h>.
 * RT_HW-specific registration and helpers live in flprogRtHwEthernet.h.
 */
#pragma once

#include "flprogNetworkProfile.h"

// The compact ATmega328P profile only exposes the native Wiznet facade.
#if FLPROG_NETWORK_AVR_LITE
#include "flprogNetwork.h"
#else

#ifndef FLPROG_NETWORK_RT_HW_AUTO
#define FLPROG_NETWORK_RT_HW_AUTO 1
#endif

#include <Arduino.h>
// Preserve the established include order: RT_HW_BASE must precede the
// FLProg utility/network headers in FLProg builds.
#ifndef FLPROG_NETWORK_HAS_RT_HW_BASE
# if defined(__has_include)
#  if __has_include(<RT_HW_BASE.h>)
#   define FLPROG_NETWORK_HAS_RT_HW_BASE 1
#  else
#   define FLPROG_NETWORK_HAS_RT_HW_BASE 0
#  endif
# else
#  define FLPROG_NETWORK_HAS_RT_HW_BASE 0
# endif
#endif
#if FLPROG_NETWORK_HAS_RT_HW_BASE
#include <RT_HW_BASE.h>
#endif

#include "flprogUtilites.h"
#include "flprogNetwork.h"
#include "abstract/flprogAbstractTcpInterface.h"
#include "tcp/flprogEthernetClient.h"
#include "tcp/flprogEthernetServer.h"
#include "udp/flprogUdp.h"
#include "udp/flprogDns.h"

// Mark the core API ready before importing the optional RT_HW facade.
// This also lets legacy sketches include flprogRtHwEthernet.h directly.
#define FLPROG_NETWORK_ETHERNET_CORE_READY 1
#include "flprogRtHwEthernet.h"

#endif // FLPROG_NETWORK_AVR_LITE
