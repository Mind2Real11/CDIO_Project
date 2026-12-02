#ifndef INFERENCE_H
#define INFERENCE_H
#include "capture.h"
#include <QHash>
#include <QJsonObject>
#include <QMutex>
#include <QThread>
#include <atomic>
class Inference:public QThread {
public:
 explicit Inference(Capture*);~Inference() override;
 void shutdown();bool enroll(const QString &name);QString submitPhoto(const QString &name,const QByteArray &data);QJsonObject job(const QString&id);QJsonObject state();bool available();
protected:void run() override;
private:
 Capture*capture_;QMutex mutex_;QJsonObject state_;bool available_=false;std::atomic<bool> stop_{false};
 QString enrollName_,notice_;qint64 deadline_=0,noticeUntil_=0;QString jobId_,jobName_;QByteArray jobImage_;QHash<QString,QJsonObject> results_;
};
#endif
