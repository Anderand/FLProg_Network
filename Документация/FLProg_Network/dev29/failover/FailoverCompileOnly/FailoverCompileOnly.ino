// Compile-only example: do not upload or execute as a device test.
// Provides one translation unit with the independent failover selector, MQTT,
// NTP, W5500, STA and the standalone RMII interface API references.
#include <flprogNetwork.h>
#include "MqttNtpFailoverRuntime.h"

FLProgWiznetInterface W5500Network(5); // Set the actual board CS before use.
FLProgOnBoardWifiInterface StaNetwork;
FLProgRmiiInterface RmiiCompileOnlyNetwork;
FLProgNetworkMqttClient MqttClient;
FLProgNetworkNtp NtpClient;
MqttNtpFailoverRuntime Failover(W5500Network, StaNetwork, MqttClient, NtpClient, 600U, 3000U);
volatile bool runCompileOnlyReferences = false;

// This function exists only so the ESP compile-only target checks the public
// APIs. setup()/loop() below intentionally never invoke it.
static void compileOnlyStartInterfaces()
{
    W5500Network.setDhcp();
    W5500Network.begin();
    StaNetwork.setClientSsid(String("test-ssid"));
    StaNetwork.setClientPassword(String("test-password"));
    StaNetwork.clientOn(); // STA only; no SoftAP is configured or started.
    MqttClient.setBroker("broker.invalid");
    MqttClient.setPort(1883);
    MqttClient.setClientId("flprog-failover-compile");
    MqttClient.setAutoReconnect(true);
    NtpClient.setServer("time.invalid");

    // Match examples/RMII_Standalone_Network/RMII_Standalone_Network.ino.
    RmiiCompileOnlyNetwork.setPhyAddress(0);
    RmiiCompileOnlyNetwork.setMdcPin(23);
    RmiiCompileOnlyNetwork.setMdioPin(18);
    RmiiCompileOnlyNetwork.setPowerPin(-1);
    RmiiCompileOnlyNetwork.setResetPin(-1);
    RmiiCompileOnlyNetwork.setClockMode(FLPROG_RMII_CLOCK_GPIO0_IN);
    RmiiCompileOnlyNetwork.setHostname("flprog-rmii-compile");
    RmiiCompileOnlyNetwork.setDhcp();
    flprogNetworkDevices.registerDevice(9, RmiiCompileOnlyNetwork);
}

void setup()
{
    // Compile/link the references but keep their run flag false. Do not upload
    // this compile-only test as a hardware fixture.
    if (runCompileOnlyReferences) compileOnlyStartInterfaces();
}

void loop()
{
    if (runCompileOnlyReferences) {
        W5500Network.pool();
        StaNetwork.pool();
        RmiiCompileOnlyNetwork.pool();
        (void)Failover.update(millis());
    }
}
