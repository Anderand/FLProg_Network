#ifndef FLPROG_MQTT_NTP_FAILOVER_RUNTIME_H
#define FLPROG_MQTT_NTP_FAILOVER_RUNTIME_H

#include <flprogNetwork.h>
#include <service/flprogNetworkMqttClient.h>
#include <service/flprogNetworkNtp.h>
#include "MqttNtpFailoverPolicy.h"

// Binds the two outgoing services to exactly one interface at a time.
// Call update() after pooling both network interfaces on each loop.
class MqttNtpFailoverRuntime {
public:
    MqttNtpFailoverRuntime(FLProgWiznetInterface &wired,
                           FLProgOnBoardWifiInterface &wifiSta,
                           FLProgNetworkMqttClient &mqtt,
                           FLProgNetworkNtp &ntp,
                           uint32_t lossConfirmMs = 600U,
                           uint32_t wiredReturnMs = 3000U,
                           uint32_t bindRetryMs = 5000U)
        : wired_(wired), wifiSta_(wifiSta), mqtt_(mqtt), ntp_(ntp),
          policy_(lossConfirmMs, wiredReturnMs), retryGate_(bindRetryMs),
          lastBindOk_(true) {}

    // Rebind only after the selector changes path. A stable path does not
    // call end()/begin() again, even while the MQTT client is retrying.
    bool update(uint32_t now) {
        const bool w5500Up = wired_.wiznetHardware().chipCode() == FLPROG_WIZNET_CHIP_W5500 &&
            wired_.wiznetIsReady() &&
            wired_.linkStatus() == FLPROG_WIZNET_LINK_ON;
        const bool staUp = wifiSta_.wifiIsReady();
        if (policy_.update(now, w5500Up, staUp)) {
            attemptBind(now);
            return true;
        }
        if (policy_.active() != MqttNtpFailoverPolicy::NONE && retryGate_.due(now)) {
            attemptBind(now);
            return true;
        }
        return false;
    }

    MqttNtpFailoverPolicy::Path activePath() const { return policy_.active(); }
    bool lastBindOk() const { return lastBindOk_; }

private:
    FLProgWiznetInterface &wired_;
    FLProgOnBoardWifiInterface &wifiSta_;
    FLProgNetworkMqttClient &mqtt_;
    FLProgNetworkNtp &ntp_;
    MqttNtpFailoverPolicy policy_;
    MqttNtpBindRetryGate retryGate_;
    bool lastBindOk_;

    void attemptBind(uint32_t now) {
        lastBindOk_ = bind(policy_.active());
        retryGate_.recordAttempt(now, lastBindOk_);
    }

    bool bind(MqttNtpFailoverPolicy::Path path) {
        mqtt_.end();
        ntp_.end();
        FLProgNetworkInterface *selected = 0;
        if (path == MqttNtpFailoverPolicy::W5500) selected = &wired_;
        else if (path == MqttNtpFailoverPolicy::WIFI_STA) selected = &wifiSta_;
        if (selected == 0) return true;
        if (!mqtt_.begin(*selected)) return false;
        if (!ntp_.begin(*selected)) {
            mqtt_.end();
            return false;
        }
        if (!mqtt_.connect() || !ntp_.syncNow()) {
            mqtt_.end();
            ntp_.end();
            return false;
        }
        return true;
    }
};

#endif
