#include <Arduino.h>

constexpr uint8_t IO_PIN = 19;  

void setup()
{
    pinMode(IO_PIN, OUTPUT);    // 配置为输出
    digitalWrite(IO_PIN, LOW);  // 初始为低电平
}

void loop()
{
    digitalWrite(IO_PIN, HIGH); // 输出高电平
    delay(500);                // 保持 500 毫秒

    digitalWrite(IO_PIN, LOW);  // 输出低电平
    delay(500);                // 保持 500 毫秒
}