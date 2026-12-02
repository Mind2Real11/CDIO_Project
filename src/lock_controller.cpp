#include "lock_controller.h"

#include <Arduino.h>
#include <WebServer.h>
#include <WiFi.h>
#include <atomic>
#include <esp_random.h>
#include <mbedtls/md.h>

#if __has_include("lock_secrets.h")
#include "lock_secrets.h"
#else
constexpr char cHotspotPassword[] = "";
constexpr char cLockKey[] = "";
#endif

namespace
{
constexpr int iServoPin = 22;
constexpr int iPwmFrequencyHz = 50;
constexpr int iPwmResolutionBits = 14;
constexpr int iPwmPeriodUs = 1000000 / iPwmFrequencyHz;
constexpr int iPwmPeriodCounts = 1 << iPwmResolutionBits;
constexpr int iTravelTimeMs = 800;
constexpr int iHoldTimeMs = 1000;
// 500–2500 µs 对应 0–180° 的舵机标定。
constexpr int iLockedPulseUs = 1500;    // 90°
constexpr int iUnlockedPulseUs = 2500;  // 180°
constexpr unsigned long challengeLifetimeMs = 10000;
constexpr char cHotspotName[] = "ELF2-Lock";

enum class ServoPhase { Idle, Accepted, Opening, Holding, Resetting, Complete, Fault };
std::atomic<ServoPhase> servoPhase{ServoPhase::Fault};
TaskHandle_t servoTask = nullptr;
WebServer server(80);
bool bNetworkReady = false;
char cChallenge[33] = {};
char cLastEvent[33] = {};
unsigned long challengeIssuedAt = 0;

bool bWritePulse(int iPulseUs)
{
    const int iDuty = (iPulseUs * iPwmPeriodCounts + iPwmPeriodUs / 2) / iPwmPeriodUs;
    return ledcWrite(iServoPin, iDuty);
}

void vRunServo(void *)
{
    for (;;)
    {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (!bWritePulse(iUnlockedPulseUs))
        {
            bWritePulse(iLockedPulseUs);
            servoPhase.store(ServoPhase::Fault);
            continue;
        }

        servoPhase.store(ServoPhase::Opening);
        vTaskDelay(pdMS_TO_TICKS(iTravelTimeMs));
        servoPhase.store(ServoPhase::Holding);
        vTaskDelay(pdMS_TO_TICKS(iHoldTimeMs));
        if (!bWritePulse(iLockedPulseUs))
        {
            servoPhase.store(ServoPhase::Fault);
            continue;
        }
        servoPhase.store(ServoPhase::Resetting);
        vTaskDelay(pdMS_TO_TICKS(iTravelTimeMs));
        servoPhase.store(ServoPhase::Complete);
    }
}

const char *cPhaseName(ServoPhase phase)
{
    switch (phase)
    {
    case ServoPhase::Idle: return "idle";
    case ServoPhase::Accepted: return "accepted";
    case ServoPhase::Opening: return "opening";
    case ServoPhase::Holding: return "holding";
    case ServoPhase::Resetting: return "resetting";
    case ServoPhase::Complete: return "complete";
    case ServoPhase::Fault: return "fault";
    }
    return "fault";
}

void vEncodeHex(const uint8_t *bytes, size_t count, char *output)
{
    constexpr char cHex[] = "0123456789abcdef";
    for (size_t index = 0; index < count; ++index)
    {
        output[2 * index] = cHex[bytes[index] >> 4];
        output[2 * index + 1] = cHex[bytes[index] & 0x0f];
    }
    output[2 * count] = '\0';
}

void vRotateChallenge()
{
    uint8_t randomBytes[16];
    esp_fill_random(randomBytes, sizeof(randomBytes));
    vEncodeHex(randomBytes, sizeof(randomBytes), cChallenge);
    challengeIssuedAt = millis();
}

bool bIsHexId(const String &value)
{
    if (value.length() != 32)
        return false;
    for (const char ch : value)
    {
        if ((ch < '0' || ch > '9') && (ch < 'a' || ch > 'f'))
            return false;
    }
    return true;
}

bool bVerifySignature(const String &challenge, const String &eventId)
{
    const String signature = server.header("X-Lock-Signature");
    char cMessage[66];
    snprintf(cMessage, sizeof(cMessage), "%s\n%s", challenge.c_str(), eventId.c_str());
    uint8_t digest[32];
    const auto *algorithm = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (signature.length() != 64 || !algorithm ||
        mbedtls_md_hmac(algorithm, reinterpret_cast<const uint8_t *>(cLockKey), strlen(cLockKey),
                        reinterpret_cast<const uint8_t *>(cMessage), strlen(cMessage), digest) != 0)
        return false;

    char cExpected[65];
    vEncodeHex(digest, sizeof(digest), cExpected);
    unsigned int difference = 0;
    for (size_t index = 0; index < sizeof(cExpected) - 1; ++index)
        difference |= static_cast<unsigned char>(signature[index] ^ cExpected[index]);
    return difference == 0;
}

void vSendState(int iStatus)
{
    char cJson[160];
    snprintf(cJson, sizeof(cJson), "{\"event_id\":\"%s\",\"phase\":\"%s\",\"challenge\":\"%s\"}",
             cLastEvent, cPhaseName(servoPhase.load()), cChallenge);
    server.sendHeader("Cache-Control", "no-store");
    server.send(iStatus, "application/json", cJson);
}

void vGetStatus()
{
    if (millis() - challengeIssuedAt >= challengeLifetimeMs - 2000)
        vRotateChallenge();
    vSendState(200);
}

void vAcceptUnlock()
{
    const String eventId = server.arg("event_id");
    const String challenge = server.arg("challenge");
    if (!bIsHexId(eventId) || !bIsHexId(challenge))
    {
        server.send(400, "application/json", "{\"error\":\"invalid_request\"}");
        return;
    }
    if (!bVerifySignature(challenge, eventId))
    {
        server.send(403, "application/json", "{\"error\":\"authentication_failed\"}");
        return;
    }
    if (eventId == cLastEvent)
    {
        vSendState(200);
        return;
    }
    if (challenge != cChallenge || millis() - challengeIssuedAt >= challengeLifetimeMs)
    {
        server.send(409, "application/json", "{\"error\":\"expired_challenge\"}");
        return;
    }

    const ServoPhase phase = servoPhase.load();
    if (phase == ServoPhase::Fault)
    {
        server.send(503, "application/json", "{\"error\":\"servo_fault\"}");
        return;
    }
    if (phase != ServoPhase::Idle && phase != ServoPhase::Complete)
    {
        server.send(409, "application/json", "{\"error\":\"servo_busy\"}");
        return;
    }

    memcpy(cLastEvent, eventId.c_str(), sizeof(cLastEvent));
    vRotateChallenge();
    servoPhase.store(ServoPhase::Accepted);
    xTaskNotifyGive(servoTask);
    vSendState(202);
}
}

void vStartLockController()
{
    if (ledcAttach(iServoPin, iPwmFrequencyHz, iPwmResolutionBits) && bWritePulse(iLockedPulseUs) &&
        xTaskCreate(vRunServo, "servo", 2048, nullptr, 2, &servoTask) == pdPASS)
        servoPhase.store(ServoPhase::Idle);
    else
        Serial.println("GPIO22: servo setup failed");

    if (strlen(cHotspotPassword) < 12 || strlen(cLockKey) != 64)
    {
        Serial.println("Lock credentials missing. Hotspot disabled.");
        return;
    }

    const IPAddress address(192, 168, 4, 1);
    if (!WiFi.mode(WIFI_AP) || !WiFi.softAPConfig(address, address, IPAddress(255, 255, 255, 0)) ||
        !WiFi.softAP(cHotspotName, cHotspotPassword, 1, false, 1))
    {
        Serial.println("Lock hotspot setup failed");
        return;
    }

    const char *headerNames[] = {"X-Lock-Signature"};
    server.collectHeaders(headerNames, 1);
    server.on("/api/status", HTTP_GET, vGetStatus);
    server.on("/api/unlock", HTTP_POST, vAcceptUnlock);
    vRotateChallenge();
    server.begin();
    bNetworkReady = true;
    Serial.print("Lock hotspot ready: ");
    Serial.println(WiFi.softAPIP());
}

void vPollLockController()
{
    if (bNetworkReady)
        server.handleClient();
}
