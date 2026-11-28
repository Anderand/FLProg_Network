// Regression fixture: keep Modbus first to reproduce link order failure.
#include <flprogModbusTCP.h>
#include <flprogEthernet.h>

FLProgWiznetInterface wiznet(10, 0);
ModbusSlaveTCP slave(&wiznet);

void setup() {
  slave.setSlaveAddress(1);
  slave.configDataTable(FLPROG_HOLDING_REGISTR, 2);
  slave.configDataTable(FLPROG_INPUT_REGISTR, 2);
}

void loop() {
  wiznet.pool();
  slave.pool();
  slave.saveInteger(slave.readInteger(FLPROG_HOLDING_REGISTR, 0), FLPROG_INPUT_REGISTR, 0);
}
