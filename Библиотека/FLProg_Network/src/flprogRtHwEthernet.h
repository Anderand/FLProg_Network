/*
 * FLProg_Network — optional RT_HW Ethernet facade.
 * Included by flprogEthernet.h on full profiles; a direct include remains
 * supported for sketches generated against the older facade header.
 */
#pragma once

#ifndef FLPROG_NETWORK_ETHERNET_CORE_READY
#include "flprogEthernet.h"
#endif

#if !FLPROG_NETWORK_AVR_LITE

// Explicit RT_HW bind for applications which choose a backend themselves.
inline uint8_t ethBindRtHw(uint8_t num, FLProgWiznetInterface &net, FLProgSpiBackend &backend)
{
    if (net.networkMode() != FLPROG_NETWORK_MODE_ETHERNET || !net.wiznetMode() || net.rmiiMode()
        || backend.kind() != FLPROG_SPI_BACKEND_RT_HW) { return 0; }
    if (net.wiznetHardware().isInit()) { return 0; }
    auto result = flprogNetworkDevices.registerDevice(num, net);
    if (result != FLPROG_NETWORK_DEVICE_OK && result != FLPROG_NETWORK_DEVICE_ALREADY_REGISTERED) { return 0; }
    if (net.wiznetHardware().spiBackend() != &backend) { net.setWiznetSpiBackend(&backend); }
    return 1;
}

// Runtime SPI controls apply only to a dedicated SPI Wiznet device. Call from
// the regular loop, between pool() calls; these helpers are not ISR/DMA-safe.
inline uint8_t ethSetSpiSpeed(uint8_t num, uint32_t hz)
{
    auto *net = flprogNetworkDevices.getDevice(num);
    if (!net || net->networkMode() != FLPROG_NETWORK_MODE_ETHERNET || !net->wiznetMode() || net->rmiiMode()) { return 0; }
    return net->wiznetHardware().setSpiSpeedRuntime(hz);
}

inline uint8_t ethSetStartupDelay(uint8_t num, uint32_t ms)
{
    auto *net = flprogNetworkDevices.getDevice(num);
    if (!net || net->networkMode() != FLPROG_NETWORK_MODE_ETHERNET || !net->wiznetMode() || net->rmiiMode()) { return 0; }
    return net->wiznetHardware().setStartupDelayMs(ms);
}

#if FLPROG_NETWORK_HAS_RT_HW_BASE
// RESET GPIO bridge uses the RT_HW pin API; 255 denotes no pin.
inline uint8_t ethRtHwResetWrite(uint8_t pin, uint8_t level)
{
    if (pin == 255 || !RT_HW_Base.checkPinDOT(pin)) { return 0; }
    RT_HW_PIN_DIR_ID id{};
    id.mode = 'N';
    RT_HW_Base.pinDigitalWrite(id, pin, level);
    return id.dir >= 1 && id.dir <= 4;
}

inline uint8_t ethSetReset(uint8_t num, uint8_t mode, uint8_t pin = 255,
                           uint8_t activeLevel = 0, uint32_t holdUs = 2000)
{
    auto *net = flprogNetworkDevices.getDevice(num);
    if (!net || net->networkMode() != FLPROG_NETWORK_MODE_ETHERNET || !net->wiznetMode() || net->rmiiMode()) { return 0; }
    if (mode == FLPROG_ETH_RESET_MANAGED && (pin == 255 || !RT_HW_Base.checkPinDOT(pin))) { return 0; }
    return net->wiznetHardware().setResetMode(mode, pin, activeLevel, holdUs,
        mode == FLPROG_ETH_RESET_MANAGED ? ethRtHwResetWrite : nullptr);
}
#endif // FLPROG_NETWORK_HAS_RT_HW_BASE

// Keep legacy generated sketches working: registration still happens during
// static initialization; backend allocation and hardware access wait for pool().
#if FLPROG_NETWORK_COMPILE_WIRED && !FLPROG_NETWORK_PROFILE_WIFI_ONLY && FLPROG_NETWORK_RT_HW_AUTO && FLPROG_NETWORK_HAS_RT_HW_BASE
#include <new>

inline FLProgSpiBackend *flprogRtHwBackendForPool()
{
    using Backend = FLProgRtHwSpiBackend<decltype(RT_HW_Base), RT_HW_STRUCT_SPI_DEV>;
    alignas(Backend) static uint8_t memory[FLPROG_NETWORK_MAX_DEVICES][sizeof(Backend)];
    static uint8_t used = 0;
    if (used >= FLPROG_NETWORK_MAX_DEVICES) { return nullptr; }
    auto *backend = new (memory[used]) Backend(RT_HW_Base);
    ++used;
    return backend;
}

inline uint8_t flprogRtHwRegisterPoolFactory()
{
    return FLProgNetworkInterface::setWiznetPoolFactory(flprogRtHwBackendForPool, ethRtHwResetWrite);
}

namespace {
    const uint8_t flprogRtHwPoolFactoryRegistered = flprogRtHwRegisterPoolFactory();
}
#endif // RT_HW pool factory

#endif // !FLPROG_NETWORK_AVR_LITE
