#include <Arduino.h>
#include "lock_controller.h"

void setup()
{
    Serial.begin(115200);
    vStartLockController();
}

void loop()
{
    vPollLockController();
    delay(2);
}
