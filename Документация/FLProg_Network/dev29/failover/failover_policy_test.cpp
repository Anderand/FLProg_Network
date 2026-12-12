#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include "FailoverCompileOnly/MqttNtpFailoverPolicy.h"

int main() {
    const uint32_t failMs=600U, returnMs=3000U;
    MqttNtpFailoverPolicy policy(failMs,returnMs);
    unsigned int serviceRebinds=0;
    uint32_t t=0xFFFFFF00UL;
    bool changed=policy.update(t,true,true); assert(changed&&policy.active()==MqttNtpFailoverPolicy::W5500); if(changed)++serviceRebinds;

    // A short physical LINK dropout crossing millis() wrap must not rebind.
    changed=policy.update((uint32_t)(t+100U),false,true); assert(!changed);
    changed=policy.update((uint32_t)(t+450U),true,true); assert(!changed&&policy.active()==MqttNtpFailoverPolicy::W5500);
    assert(serviceRebinds==1);

    // A sustained W5500 LINK loss starts the hold timer; STA takes over once.
    t=(uint32_t)(t+700U);
    changed=policy.update(t,false,true); assert(!changed);
    changed=policy.update((uint32_t)(t+599U),false,true); assert(!changed);
    changed=policy.update((uint32_t)(t+600U),false,true); assert(changed&&policy.active()==MqttNtpFailoverPolicy::WIFI_STA); if(changed)++serviceRebinds;
    for(uint32_t i=1;i<50;i++){changed=policy.update((uint32_t)(t+600U+i*20U),false,true);assert(!changed);}
    assert(serviceRebinds==2);

    // A brief recovered LINK does not pull MQTT/NTP back to W5500.
    uint32_t recovered=(uint32_t)(t+1700U);
    changed=policy.update(recovered,true,true); assert(!changed);
    changed=policy.update((uint32_t)(recovered+returnMs-1U),true,true); assert(!changed&&policy.active()==MqttNtpFailoverPolicy::WIFI_STA);
    changed=policy.update((uint32_t)(recovered+returnMs),true,true); assert(changed&&policy.active()==MqttNtpFailoverPolicy::W5500); if(changed)++serviceRebinds;
    assert(serviceRebinds==3);
    changed=policy.update((uint32_t)(recovered+returnMs+5000U),true,true); assert(!changed&&serviceRebinds==3);

    // Physical link UNKNOWN is not treated as ready even with a static-IP-ready interface.
    uint32_t unknownAt=(uint32_t)(recovered+returnMs+5001U);
    changed=policy.update(unknownAt,false,true); assert(!changed);
    changed=policy.update((uint32_t)(unknownAt+failMs),false,true); assert(changed&&policy.active()==MqttNtpFailoverPolicy::WIFI_STA); if(changed)++serviceRebinds;

    // Loss of the active STA is not masked by a flapping returning W5500 link.
    uint32_t staLost=(uint32_t)(unknownAt+failMs+100U);
    changed=policy.update(staLost,true,false); assert(!changed);
    changed=policy.update((uint32_t)(staLost+300U),false,false); assert(!changed);
    changed=policy.update((uint32_t)(staLost+599U),true,false); assert(!changed);
    changed=policy.update((uint32_t)(staLost+600U),true,false); assert(changed&&policy.active()==MqttNtpFailoverPolicy::W5500); if(changed)++serviceRebinds;

    // If STA and W5500 are both down when the active STA loss settles, go NONE.
    uint32_t staAgain=(uint32_t)(staLost+700U);
    changed=policy.update(staAgain,false,true); assert(!changed);
    changed=policy.update((uint32_t)(staAgain+failMs),false,true); assert(changed&&policy.active()==MqttNtpFailoverPolicy::WIFI_STA); if(changed)++serviceRebinds;
    // No fallback STA means loss settles to NONE; recovered primary wins promptly.
    uint32_t down=(uint32_t)(staAgain+failMs+1U);
    changed=policy.update(down,false,false); assert(!changed);
    changed=policy.update((uint32_t)(down+failMs),false,false); assert(changed&&policy.active()==MqttNtpFailoverPolicy::NONE); if(changed)++serviceRebinds;
    changed=policy.update((uint32_t)(down+failMs+1U),true,true); assert(changed&&policy.active()==MqttNtpFailoverPolicy::W5500); if(changed)++serviceRebinds;

    // A failed MQTT/NTP bind is retried after a bounded delay across millis wrap.
    MqttNtpBindRetryGate retry(5000U);
    const uint32_t bindAt=0xFFFFFF00UL;
    retry.recordAttempt(bindAt,false); assert(retry.retryNeeded());
    assert(!retry.due((uint32_t)(bindAt+4999U)));
    assert(retry.due((uint32_t)(bindAt+5000U)));
    const uint32_t retryAt=(uint32_t)(bindAt+5000U);
    retry.recordAttempt(retryAt,true); assert(!retry.retryNeeded());
    assert(!retry.due((uint32_t)(retryAt+60000U))); // healthy bind: no periodic reconnect

    retry.recordAttempt((uint32_t)(retryAt+70000U),false);
    const uint32_t failedAgain=(uint32_t)(retryAt+70000U);
    assert(!retry.due((uint32_t)(failedAgain+4999U)));
    assert(retry.due((uint32_t)(failedAgain+5000U)));
    retry.recordAttempt((uint32_t)(failedAgain+5000U),false); // failed retry moves deadline
    assert(!retry.due((uint32_t)(failedAgain+9999U)));
    assert(retry.due((uint32_t)(failedAgain+10000U)));

    printf("PASS deterministic failover: transitions=%u, short-flap-filter=%lu ms, return-hold=%lu ms, bind-retry=5000 ms, millis-wrap, UNKNOWN-link, no-fallback, stable no-churn\n",serviceRebinds,(unsigned long)failMs,(unsigned long)returnMs);
    return 0;
}

