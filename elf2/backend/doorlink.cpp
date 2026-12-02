#include "doorlink.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QJsonDocument>
#include <QMessageAuthenticationCode>
#include <QNetworkInterface>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QStringList>
#include <QUuid>

namespace {
constexpr int iPollMs = 750;
constexpr int iRequestTimeoutMs = 900;
constexpr int iFeedbackTimeoutMs = 7000;
constexpr int iFreshnessMs = 1200;
constexpr int iMaxEvents = 24;

const QStringList servoPhases = {
    "idle", "accepted", "opening", "holding", "resetting", "complete", "fault"
};

bool bIsHex(const QString &value, int iSize)
{
    static const QRegularExpression hex(QStringLiteral("^[0-9a-f]+$"));
    return value.size() == iSize && hex.match(value).hasMatch();
}
}

DoorLink::DoorLink()
{
    endpoint_ = QUrl(qEnvironmentVariable("SMART_LOCK_DEVICE_URL", QStringLiteral("http://192.168.4.1")));
    QFile keyFile(qEnvironmentVariable("SMART_LOCK_DEVICE_KEY_FILE",
        QDir::homePath() + QStringLiteral("/.config/smart-lock/wifi-lock.key")));
    if (keyFile.open(QIODevice::ReadOnly))
        key_ = keyFile.read(128).trimmed();
    if (!endpoint_.isValid() || endpoint_.scheme() != QStringLiteral("http") ||
        QHostAddress(endpoint_.host()).protocol() != QAbstractSocket::IPv4Protocol ||
        !endpoint_.userInfo().isEmpty() || endpoint_.hasQuery() || endpoint_.hasFragment() ||
        !bIsHex(QString::fromLatin1(key_), 64))
        return;

    network_.setProxy(QNetworkProxy::NoProxy);
    connectivity_ = QStringLiteral("offline");
    connect(&pollTimer_, &QTimer::timeout, this, [this] { poll(); });
    pollTimer_.start(iPollMs);
    poll();
}

bool DoorLink::deviceNetworkReady() const
{
    const QHostAddress target(endpoint_.host());
    if (target.isLoopback())
        return true;

    // Without a directly attached WLAN subnet, Linux would try eth0's default route.
    const auto wifi = QNetworkInterface::interfaceFromName(QStringLiteral("wlan0"));
    if (!wifi.flags().testFlag(QNetworkInterface::IsRunning))
        return false;
    for (const auto &address : wifi.addressEntries()) {
        if (address.ip().protocol() == QAbstractSocket::IPv4Protocol && address.prefixLength() > 0 &&
            target.isInSubnet(address.ip(), address.prefixLength()))
            return true;
    }
    return false;
}

void DoorLink::observe(const QJsonObject &recognition, bool cameraFresh)
{
    const auto stamp = static_cast<qint64>(recognition.value("timestamp").toDouble());
    const auto age = QDateTime::currentMSecsSinceEpoch() - stamp;
    if (!cameraFresh || stamp <= 0 || age < 0 || age > iFreshnessMs ||
        recognition.value("enrolling").toBool() || recognition.value("enroll_result").toBool()) {
        discardQueued("stale");
        bArmed_ = false;
        iCandidateFrames_ = iEmptyFrames_ = 0;
        return;
    }
    if (stamp == lastStamp_)
        return;
    lastStamp_ = stamp;

    const auto faces = recognition.value("faces").toArray();
    if (faces.isEmpty()) {
        discardQueued("stale");
        iCandidateFrames_ = 0;
        if (iEmptyFrames_ < 2 && ++iEmptyFrames_ == 2) {
            bArmed_ = true;
            bReportedNonMatch_ = false;
        }
        return;
    }
    iEmptyFrames_ = 0;
    if (!bArmed_ && queuedId_.isEmpty())
        return;

    const auto face = faces.at(0).toObject();
    const bool bMatched = faces.size() == 1 && face.value("matched").toBool() &&
        !face.value("name").toString().isEmpty();
    const auto name = bMatched ? face.value("name").toString() : QString();
    if (!bArmed_) {
        if (bMatched && name == candidate_)
            queueAge_.restart();
        else
            discardQueued("stale");
        return;
    }
    if (candidate_ != name) {
        candidate_ = name;
        iCandidateFrames_ = 0;
    }
    if (iCandidateFrames_ < 2)
        ++iCandidateFrames_;
    if (iCandidateFrames_ < 2)
        return;
    if (!bMatched) {
        if (!bReportedNonMatch_) {
            addEvent({}, false, "no_match");
            bReportedNonMatch_ = true;
        }
        return;
    }

    bArmed_ = false;
    queuedId_ = addEvent(name, true, "sending");
    queueAge_.restart();
    sendQueued();
}

void DoorLink::poll()
{
    if (!pendingId_.isEmpty() && pendingAge_.elapsed() >= iFeedbackTimeoutMs) {
        updateEvent(pendingId_, "timeout");
        pendingId_.clear();
    }
    if (!deviceNetworkReady()) {
        markOffline();
        discardQueued("offline");
        return;
    }
    if (!bRequestInProgress_)
        request(false);
}

void DoorLink::sendQueued()
{
    if (queuedId_.isEmpty() || bRequestInProgress_)
        return;
    if (queueAge_.elapsed() >= iFreshnessMs) {
        discardQueued("stale");
    } else if (connectivity_ == QStringLiteral("unconfigured")) {
        discardQueued("unconfigured");
    } else if (!deviceNetworkReady() || connectivity_ != QStringLiteral("online") ||
               !statusAge_.isValid() || statusAge_.elapsed() >= 2000 || challenge_.isEmpty()) {
        discardQueued("offline");
    } else if (devicePhase_ == QStringLiteral("fault")) {
        discardQueued("fault");
    } else if (!pendingId_.isEmpty() ||
               (devicePhase_ != QStringLiteral("idle") && devicePhase_ != QStringLiteral("complete"))) {
        updateEvent(queuedId_, "waiting_for_reset");
    } else {
        pendingId_ = queuedId_;
        queuedId_.clear();
        updateEvent(pendingId_, "sending");
        pendingAge_.restart();
        request(true, pendingId_);
    }
}

void DoorLink::request(bool unlock, const QString &eventId)
{
    auto url = endpoint_;
    url.setPath(unlock ? QStringLiteral("/api/unlock") : QStringLiteral("/api/status"));
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    QNetworkReply *reply;
    if (unlock) {
        const auto id = eventId.toLatin1();
        const auto message = challenge_ + '\n' + id;
        request.setRawHeader("X-Lock-Signature",
            QMessageAuthenticationCode::hash(message, key_, QCryptographicHash::Sha256).toHex());
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
        reply = network_.post(request, "challenge=" + challenge_ + "&event_id=" + id);
        challenge_.clear();
    } else {
        reply = network_.get(request);
    }
    reply->setReadBufferSize(2048);
    bRequestInProgress_ = true;
    QTimer::singleShot(iRequestTimeoutMs, reply, [reply] { if (!reply->isFinished()) reply->abort(); });
    connect(reply, &QNetworkReply::finished, this, [this, reply, unlock, eventId] {
        bRequestInProgress_ = false;
        const auto data = QJsonDocument::fromJson(reply->readAll()).object();
        const int iHttpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if ((iHttpCode == 200 || iHttpCode == 202) && reply->error() == QNetworkReply::NoError &&
            bIsHex(data.value("challenge").toString(), 32) &&
            servoPhases.contains(data.value("phase").toString())) {
            applyDeviceState(data);
        } else if (unlock && pendingId_ == eventId &&
                   ((iHttpCode >= 400 && iHttpCode < 500) || data.value("error") == QStringLiteral("servo_fault"))) {
            const auto reason = data.value("error").toString();
            updateEvent(eventId, reason == QStringLiteral("servo_fault") ? "fault" :
                reason == QStringLiteral("servo_busy") ? "busy" :
                reason == QStringLiteral("authentication_failed") ? "authentication_failed" : "rejected");
            pendingId_.clear();
        } else {
            markOffline();
        }
        reply->deleteLater();
        sendQueued();
    });
}

void DoorLink::applyDeviceState(const QJsonObject &state)
{
    connectivity_ = QStringLiteral("online");
    devicePhase_ = state.value("phase").toString();
    challenge_ = state.value("challenge").toString().toLatin1();
    statusAge_.restart();
    if (pendingId_.isEmpty() || state.value("event_id").toString() != pendingId_ ||
        devicePhase_ == QStringLiteral("idle"))
        return;

    updateEvent(pendingId_, devicePhase_);
    if (devicePhase_ == QStringLiteral("complete") || devicePhase_ == QStringLiteral("fault"))
        pendingId_.clear();
}

void DoorLink::markOffline()
{
    connectivity_ = QStringLiteral("offline");
    devicePhase_.clear();
    challenge_.clear();
}

QString DoorLink::addEvent(const QString &name, bool matched, const QString &result)
{
    const QString id = QString::fromLatin1(QUuid::createUuid().toRfc4122().toHex());
    events_.prepend(QJsonObject{{"id", id}, {"name", name}, {"matched", matched},
        {"result", result}, {"time", double(QDateTime::currentMSecsSinceEpoch())}});
    if (events_.size() > iMaxEvents)
        events_.removeLast();
    return id;
}

void DoorLink::updateEvent(const QString &id, const QString &result)
{
    for (int index = 0; index < events_.size(); ++index) {
        auto event = events_.at(index).toObject();
        if (event.value("id").toString() == id) {
            event.insert("result", result);
            events_[index] = event;
            return;
        }
    }
}

void DoorLink::discardQueued(const QString &result)
{
    if (queuedId_.isEmpty())
        return;
    updateEvent(queuedId_, result);
    queuedId_.clear();
}

QJsonObject DoorLink::state() const
{
    return QJsonObject{{"connection", connectivity_}, {"device_phase", devicePhase_}, {"events", events_}};
}
