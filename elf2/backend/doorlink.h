#pragma once

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QUrl>

class DoorLink : public QObject
{
public:
    DoorLink();
    void observe(const QJsonObject &recognition, bool cameraFresh);
    QJsonObject state() const;

private:
    void poll();
    bool deviceNetworkReady() const;
    void request(bool unlock, const QString &eventId = {});
    void sendQueued();
    void applyDeviceState(const QJsonObject &state);
    void markOffline();
    QString addEvent(const QString &name, bool matched, const QString &result);
    void updateEvent(const QString &id, const QString &result);
    void discardQueued(const QString &result);

    QUrl endpoint_;
    QByteArray key_;
    QByteArray challenge_;
    QNetworkAccessManager network_;
    QTimer pollTimer_;
    QElapsedTimer statusAge_, queueAge_, pendingAge_;
    QString connectivity_ = QStringLiteral("unconfigured");
    QString devicePhase_;
    QString queuedId_, pendingId_;
    QJsonArray events_;
    qint64 lastStamp_ = 0;
    QString candidate_;
    int iCandidateFrames_ = 0, iEmptyFrames_ = 0;
    bool bArmed_ = false, bReportedNonMatch_ = false, bRequestInProgress_ = false;
};
