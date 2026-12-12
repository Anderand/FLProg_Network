#ifndef FLPROG_MQTT_NTP_FAILOVER_POLICY_H
#define FLPROG_MQTT_NTP_FAILOVER_POLICY_H

#include <stdint.h>

// Decision-only selector. Network state is supplied by the caller; a state
// transition is reported once so service end()/begin() does not churn per scan.
class MqttNtpFailoverPolicy {
public:
    enum Path : uint8_t { NONE = 0, W5500 = 1, WIFI_STA = 2 };

    explicit MqttNtpFailoverPolicy(uint32_t lossConfirmMs = 600U,
                                   uint32_t wiredReturnMs = 3000U)
        : lossConfirmMs_(lossConfirmMs), wiredReturnMs_(wiredReturnMs),
          active_(NONE), wiredLossTiming_(false), staLossTiming_(false),
          wiredReturnTiming_(false), wiredLossSince_(0), staLossSince_(0),
          wiredReturnSince_(0) {}

    Path active() const { return active_; }

    // wiredReady means both interface readiness and physical W5500 LINK_ON.
    // wifiStaReady must be FLProgNetworkInterface::wifiIsReady(), never isReady()
    // (which also includes an access point).
    bool update(uint32_t now, bool wiredReady, bool wifiStaReady) {
        const Path before = active_;
        if (active_ == W5500) {
            wiredReturnTiming_ = false;
            if (wiredReady) {
                wiredLossTiming_ = false;
            } else if (!wiredLossTiming_) {
                wiredLossTiming_ = true;
                wiredLossSince_ = now;
            } else if (elapsed(now, wiredLossSince_, lossConfirmMs_)) {
                switchTo(wifiStaReady ? WIFI_STA : NONE);
            }
        } else if (active_ == WIFI_STA) {
            wiredLossTiming_ = false;
            // Track loss of the active STA independently from wired recovery.
            // A W5500 link that appears and disappears must not postpone the
            // active-path loss decision forever.
            if (!wifiStaReady) {
                wiredReturnTiming_ = false;
                if (!staLossTiming_) {
                    staLossTiming_ = true;
                    staLossSince_ = now;
                } else if (elapsed(now, staLossSince_, lossConfirmMs_)) {
                    switchTo(wiredReady ? W5500 : NONE);
                }
            } else {
                staLossTiming_ = false;
                if (wiredReady) {
                    if (!wiredReturnTiming_) {
                    wiredReturnTiming_ = true;
                    wiredReturnSince_ = now;
                    } else if (elapsed(now, wiredReturnSince_, wiredReturnMs_)) {
                        switchTo(W5500);
                    }
                } else {
                    wiredReturnTiming_ = false;
                }
            }
        } else { // NONE: prefer a recovered wired path immediately; otherwise debounce loss.
            wiredReturnTiming_ = false;
            staLossTiming_ = false;
            if (wiredReady) {
                wiredLossTiming_ = false;
                switchTo(W5500);
            } else {
                if (!wiredLossTiming_) {
                    wiredLossTiming_ = true;
                    wiredLossSince_ = now;
                }
                if (elapsed(now, wiredLossSince_, lossConfirmMs_) && wifiStaReady) {
                    switchTo(WIFI_STA);
                }
            }
        }
        return active_ != before;
    }

private:
    uint32_t lossConfirmMs_;
    uint32_t wiredReturnMs_;
    Path active_;
    bool wiredLossTiming_;
    bool staLossTiming_;
    bool wiredReturnTiming_;
    uint32_t wiredLossSince_;
    uint32_t staLossSince_;
    uint32_t wiredReturnSince_;

    static bool elapsed(uint32_t now, uint32_t since, uint32_t interval) {
        return static_cast<uint32_t>(now - since) >= interval;
    }
    void switchTo(Path value) {
        if (active_ == value) return;
        active_ = value;
        wiredLossTiming_ = false;
        staLossTiming_ = false;
        wiredReturnTiming_ = false;
    }
};

// Bounded retry for a failed service bind. A successful bind never schedules
// another begin()/connect()/syncNow() by itself.
class MqttNtpBindRetryGate {
public:
    explicit MqttNtpBindRetryGate(uint32_t retryMs = 5000U)
        : retryMs_(retryMs), lastAttempt_(0), retryNeeded_(false) {}
    void recordAttempt(uint32_t now, bool accepted) {
        lastAttempt_ = now;
        retryNeeded_ = !accepted;
    }
    bool due(uint32_t now) const {
        return retryNeeded_ && static_cast<uint32_t>(now - lastAttempt_) >= retryMs_;
    }
    bool retryNeeded() const { return retryNeeded_; }
private:
    uint32_t retryMs_;
    uint32_t lastAttempt_;
    bool retryNeeded_;
};

#endif
