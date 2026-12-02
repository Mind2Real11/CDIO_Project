#include "auth.h"
#include "facestore.h"
#include "capture.h"
#include "inference.h"
#include "doorlink.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QHash>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QtEndian>
#include <cstdio>
class Server:public QObject {
public:
 Server(){
  capture_.start();inference_.start();
  connect(&control_,&QTcpServer::newConnection,this,[this]{while(control_.hasPendingConnections()){auto *s=control_.nextPendingConnection();s->setSocketOption(QAbstractSocket::LowDelayOption,1);authenticated_[s]=false;connect(s,&QTcpSocket::readyRead,this,[this,s]{readCommands(s);});connect(s,&QTcpSocket::disconnected,this,[this,s]{authenticated_.remove(s);authUntil_.remove(s);s->deleteLater();});}});
  connect(&video_,&QTcpServer::newConnection,this,[this]{while(video_.hasPendingConnections()){auto *s=video_.nextPendingConnection();s->setSocketOption(QAbstractSocket::LowDelayOption,1);viewers_.append(s);connect(s,&QTcpSocket::disconnected,this,[this,s]{viewers_.removeAll(s);s->deleteLater();});}});
  connect(&timer_,&QTimer::timeout,this,[this]{broadcast();});timer_.setTimerType(Qt::PreciseTimer);timer_.start(10);
  connect(&recognitionTimer_, &QTimer::timeout, this, [this] {
      const auto frame = capture_.latest();
      const auto age = QDateTime::currentMSecsSinceEpoch() - frame.timestamp;
      door_.observe(inference_.state(), frame.timestamp > 0 && age >= 0 && age <= 1000);
  });
  recognitionTimer_.start(125);
 }
 bool listen(){
  bool ok1=false,ok2=false;int c=qEnvironmentVariableIntValue("SMART_LOCK_CONTROL_PORT",&ok1),v=qEnvironmentVariableIntValue("SMART_LOCK_VIDEO_PORT",&ok2);
  return control_.listen(QHostAddress::LocalHost,ok1?c:19481)&&video_.listen(QHostAddress::LocalHost,ok2?v:19482);
 }
 ~Server(){inference_.shutdown();capture_.shutdown();inference_.wait();capture_.wait();}
private:
 void reply(QTcpSocket*s,const QJsonObject &o){s->write(QJsonDocument(o).toJson(QJsonDocument::Compact)+'\n');}
 void readCommands(QTcpSocket*s){
  if(s->bytesAvailable()>3*1024*1024){s->disconnectFromHost();return;}
  while(s->canReadLine()){
   auto doc=QJsonDocument::fromJson(s->readLine(3*1024*1024));if(!doc.isObject()){s->disconnectFromHost();return;}
   auto q=doc.object();auto op=q.value("op").toString();QJsonObject r={{"op",op},{"id",q.value("id")},{"ok",false}};
   const qint64 now=QDateTime::currentMSecsSinceEpoch();
   if(op=="state"){
    auto f=capture_.latest();auto recognition=inference_.state();r.insert("ok",true);r.insert("configured",Auth::ready());r.insert("config_exists",Auth::exists());r.insert("frame_seq",double(f.sequence));r.insert("frame_age_ms",f.timestamp?double(now-f.timestamp):-1);r.insert("camera_error",capture_.error());r.insert("face_status",recognition.value("message"));r.insert("recognition",recognition);r.insert("face_available",inference_.available());r.insert("locked_seconds",int(qMax<qint64>(0,(lockedUntil_-now+999)/1000)));r.insert("door",door_.state());
    const auto recognitionStamp = recognition.value("timestamp").toDouble();
    r.insert("recognition_age_ms", recognitionStamp > 0 ? double(now) - recognitionStamp : -1);
   }else if(op=="setup"){
    r.insert("ok",Auth::initialize(q.value("admin").toString(),q.value("password").toString()));
   }else if(op=="unlock" || op=="login" || op=="web_login"){
    if(now<lockedUntil_)r.insert("error",QStringLiteral("尝试次数过多，请稍后再试"));
    else if(!Auth::ready())r.insert("error",QStringLiteral("请先设置密码或检查配置"));
    else if(Auth::verify(q.value("password").toString(),op=="unlock"?"unlock":"admin")){failed_=0;r.insert("ok",true);if(op=="login"||op=="web_login"){authenticated_[s]=true;authUntil_[s]=now+(op=="web_login"?600000:300000);}}
    else{authenticated_[s]=false;if(++failed_>=5){lockedUntil_=now+30000;failed_=0;}r.insert("error",QStringLiteral("密码错误"));}
   }else if(op=="change"){
    if(authenticated_.value(s)&&now<authUntil_.value(s)){r.insert("ok",Auth::change(q.value("password").toString()));authenticated_[s]=false;}
    else r.insert("error",QStringLiteral("需要管理员登录"));
   }else if(op=="enroll"){
    if(!authenticated_.value(s)){r.insert("error_code","auth_required");r.insert("error",QStringLiteral("管理员会话已断开，请重新登录"));}
    else if(now>=authUntil_.value(s)){authenticated_[s]=false;r.insert("error_code","auth_expired");r.insert("error",QStringLiteral("管理员登录已过期，请重新登录"));}
    else if(!inference_.available()){r.insert("error_code","engine_unavailable");r.insert("error",QStringLiteral("人脸识别引擎未启用，请检查板端服务"));}
    else {r.insert("ok",inference_.enroll(q.value("name").toString()));if(!r.value("ok").toBool()){r.insert("error_code","enrollment_unavailable");r.insert("error",QStringLiteral("姓名无效或重复，或已有录入正在进行"));}authenticated_[s]=false;}
   }else if(op=="faces" || op=="rename_face" || op=="remove_face" || op=="photo_add" || op=="photo_job"){
    if(!authenticated_.value(s)||now>=authUntil_.value(s))r.insert("error",QStringLiteral("管理员会话已过期，请重新登录"));
    else if(op=="faces"){r.insert("ok",true);r.insert("faces",FaceStore::summary());}
    else if(op=="rename_face"){r.insert("ok",FaceStore::rename(q.value("face_id").toString(),q.value("name").toString()));if(!r.value("ok").toBool())r.insert("error",QStringLiteral("重命名失败：姓名重复或记录不存在"));}
    else if(op=="remove_face"){r.insert("ok",FaceStore::remove(q.value("face_id").toString()));if(!r.value("ok").toBool())r.insert("error",QStringLiteral("删除失败：记录不存在"));}
    else if(op=="photo_add"){
     QByteArray encoded=q.value("image").toString().toLatin1();QByteArray bytes=QByteArray::fromBase64(encoded);
     QString job=inference_.submitPhoto(q.value("name").toString(),bytes);r.insert("ok",!job.isEmpty());r.insert("job_id",job);if(job.isEmpty())r.insert("error",QStringLiteral("姓名无效、图片过大或识别引擎忙碌"));
    }else {auto job=inference_.job(q.value("job_id").toString());r.insert("ok",true);r.insert("result",job);}
   }else if(op=="logout"){authenticated_[s]=false;r.insert("ok",true);}
   else r.insert("error",QStringLiteral("不支持的请求"));
   reply(s,r);
  }
 }
 void broadcast(){auto f=capture_.latest();if(f.sequence==lastSent_||f.jpeg.isEmpty())return;lastSent_=f.sequence;QByteArray packet(4,0);qToBigEndian<quint32>(quint32(f.jpeg.size()),reinterpret_cast<uchar*>(packet.data()));packet+=f.jpeg;for(auto *s:viewers_)if(s->state()==QAbstractSocket::ConnectedState&&s->bytesToWrite()<128*1024)s->write(packet);}
 Capture capture_;Inference inference_{&capture_};QTcpServer control_,video_;QList<QTcpSocket*> viewers_;QHash<QTcpSocket*,bool>authenticated_;QHash<QTcpSocket*,qint64>authUntil_;QTimer timer_;quint64 lastSent_=0;int failed_=0;qint64 lockedUntil_=0;
  DoorLink door_;
  QTimer recognitionTimer_;
};
int main(int argc,char**argv){QCoreApplication a(argc,argv);QCoreApplication::setApplicationName("smart_clock");Server server;if(!server.listen()){fprintf(stderr,"Cannot bind backend ports 19481/19482\n");return 1;}return a.exec();}
