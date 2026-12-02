#include "inference.h"
#include "../faceengine.h"
#include "facestore.h"
#include <QBuffer>
#include <QDateTime>
#include <QImageReader>
#include <QJsonArray>
#include <QMutexLocker>
#include <QUuid>
Inference::Inference(Capture*c):capture_(c){}
Inference::~Inference(){shutdown();wait();}
void Inference::shutdown(){stop_=true;}
bool Inference::enroll(const QString&name){if(!FaceStore::validName(name))return false;for(const auto &f:FaceStore::list())if(f.name.compare(name.trimmed(),Qt::CaseInsensitive)==0)return false;QMutexLocker l(&mutex_);if(!available_||!enrollName_.isEmpty())return false;enrollName_=name.trimmed();deadline_=QDateTime::currentMSecsSinceEpoch()+20000;state_={{"message",QStringLiteral("正在录入 %1：请正对摄像头，保持一人入镜").arg(name)},{"faces",QJsonArray()},{"enrolling",true}};return true;}
QString Inference::submitPhoto(const QString&name,const QByteArray&data){if(!FaceStore::validName(name)||data.isEmpty()||data.size()>2*1024*1024)return {};QMutexLocker l(&mutex_);if(!available_||!jobId_.isEmpty())return {};jobId_=QUuid::createUuid().toString(QUuid::WithoutBraces);jobName_=name.trimmed();jobImage_=data;return jobId_;}
QJsonObject Inference::job(const QString&id){QMutexLocker l(&mutex_);if(id==jobId_)return {{"pending",true}};return results_.value(id,QJsonObject{{"ok",false},{"message",QStringLiteral("任务不存在或已过期")}});}
QJsonObject Inference::state(){QMutexLocker l(&mutex_);auto result=state_;if(QDateTime::currentMSecsSinceEpoch()<noticeUntil_)result.insert("notice",notice_);return result;}
bool Inference::available(){QMutexLocker l(&mutex_);return available_;}
void Inference::run(){
 FaceEngine engine;{QMutexLocker l(&mutex_);available_=engine.available();state_={{"message",engine.available()?QStringLiteral("请正对摄像头"):engine.error()},{"faces",QJsonArray()},{"timestamp",double(QDateTime::currentMSecsSinceEpoch())}};}
 quint64 previous=0;while(!stop_){
  QString photoId,photoName,enroll;QByteArray photo;
  {QMutexLocker l(&mutex_);if(!jobId_.isEmpty()&&!jobImage_.isEmpty()){photoId=jobId_;photoName=jobName_;photo=jobImage_;jobImage_.clear();}
   if(!enrollName_.isEmpty()&&QDateTime::currentMSecsSinceEpoch()>deadline_){enrollName_.clear();notice_=QStringLiteral("录入超时，请重新操作");noticeUntil_=QDateTime::currentMSecsSinceEpoch()+5000;state_={{"message",QStringLiteral("录入超时，请重新操作")},{"faces",QJsonArray()},{"timestamp",double(QDateTime::currentMSecsSinceEpoch())}};}
   enroll=enrollName_;}
  if(!photoId.isEmpty()){
   QBuffer buffer(&photo);buffer.open(QIODevice::ReadOnly);QImageReader reader(&buffer);reader.setAutoTransform(true);QSize size=reader.size();QJsonObject r;
   if(!size.isValid()||size.width()>4000||size.height()>4000||qint64(size.width())*size.height()>12000000)r={{"ok",false},{"message",QStringLiteral("图片无效或尺寸过大")}};
   else{QImage image=reader.read();r=image.isNull()?QJsonObject{{"ok",false},{"message",QStringLiteral("无法读取图片")}}:engine.analyze(image,photoName);}
   QMutexLocker l(&mutex_);if(results_.size()>15)results_.clear();r.insert("pending",false);results_.insert(photoId,r);jobId_.clear();jobName_.clear();continue;
  }
  if(!engine.available()){msleep(1000);continue;}auto frame=capture_->latest();if(!frame.sequence||frame.sequence==previous){msleep(80);continue;}previous=frame.sequence;QImage image=QImage::fromData(frame.jpeg,"JPG");if(image.isNull()){msleep(200);continue;}
  QJsonObject r=engine.analyze(image,enroll);r.insert("timestamp",double(QDateTime::currentMSecsSinceEpoch()));
  {QMutexLocker l(&mutex_);if(!enroll.isEmpty()&&r.value("ok").toBool()){enrollName_.clear();notice_=r.value("message").toString();noticeUntil_=QDateTime::currentMSecsSinceEpoch()+5000;r.insert("enroll_result",true);}else if(!enroll.isEmpty())r.insert("enrolling",true);state_=r;}
  msleep(enroll.isEmpty()?350:200);
 }
}
