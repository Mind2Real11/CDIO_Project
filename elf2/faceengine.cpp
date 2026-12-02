#include "faceengine.h"
#include "backend/facestore.h"
#include <QDir>
#include <QFile>
#include <QJsonArray>
#ifdef HAVE_INSPIREFACE
#include <inspireface.h>
#include <cstring>
#include <cmath>
#endif
struct FaceEngine::Impl { QString error;
#ifdef HAVE_INSPIREFACE
 HFSession session=nullptr;
#endif
};
FaceEngine::FaceEngine():impl_(new Impl){
#ifdef HAVE_INSPIREFACE
 QString model=qEnvironmentVariable("SMART_LOCK_FACE_MODEL");if(model.isEmpty())model=QDir::homePath()+QStringLiteral("/smart_lock/vendor/codex-Gundam_RK3588");QByteArray path=QFile::encodeName(model);
 if(HFLaunchInspireFace(path.constData())!=0){impl_->error=QStringLiteral("人脸模型加载失败");return;}
 if(HFSwitchImageProcessingBackend(HF_IMAGE_PROCESSING_CPU)!=0||HFCreateInspireFaceSessionOptional(HF_ENABLE_FACE_RECOGNITION,HF_DETECT_MODE_ALWAYS_DETECT,8,320,-1,&impl_->session)!=0){impl_->session=nullptr;impl_->error=QStringLiteral("人脸识别引擎启动失败");}
#else
 impl_->error=QStringLiteral("本机未配置 RK3588 人脸识别引擎");
#endif
}
FaceEngine::~FaceEngine(){
#ifdef HAVE_INSPIREFACE
 if(impl_->session)HFReleaseInspireFaceSession(impl_->session);
#endif
}
bool FaceEngine::available()const{
#ifdef HAVE_INSPIREFACE
 return impl_->session!=nullptr;
#else
 return false;
#endif
}
QString FaceEngine::error()const{return impl_->error;}
bool FaceEngine::enrolled()const{return !FaceStore::list().isEmpty();}
QString FaceEngine::process(const QImage &image,bool enroll){return analyze(image,enroll?QStringLiteral("现场录入"):QString()).value("message").toString();}
QJsonObject FaceEngine::analyze(const QImage &input,const QString &enrollName){
#ifdef HAVE_INSPIREFACE
 auto fail=[](const QString &s){return QJsonObject{{"ok",false},{"message",s},{"faces",QJsonArray()}};};
 if(!available())return fail(impl_->error);
 if(input.isNull()||input.width()>5000||input.height()>5000)return fail(QStringLiteral("图片无效或尺寸过大"));
 QImage frame=input.convertToFormat(QImage::Format_RGBA8888);HFImageData data={frame.bits(),frame.width(),frame.height(),HF_STREAM_RGBA,HF_CAMERA_ROTATION_0};HFImageStream stream=nullptr;
 if(HFCreateImageStream(&data,&stream)!=0)return fail(QStringLiteral("摄像头画面处理失败"));
 HFMultipleFaceData faces={};HResult result=HFExecuteFaceTrack(impl_->session,stream,&faces);
 if(result){HFReleaseImageStream(stream);return fail(QStringLiteral("人脸检测失败"));}
 if(!enrollName.isEmpty()&&faces.detectedNum!=1){HFReleaseImageStream(stream);return fail(QStringLiteral("请确保画面中恰好只有一张清晰的人脸"));}
 const auto registered=FaceStore::list();QJsonArray boxes;QString message=faces.detectedNum?QStringLiteral("识别中"):QStringLiteral("未检测到人脸，请正对摄像头");bool ok=true;int passed=0;
 for(int i=0;i<faces.detectedNum;i++){
  const auto rect=faces.rects[i];HFFaceFeature feature={};bool extracted=HFCreateFaceFeature(&feature)==0;
  if(extracted)extracted=HFFaceFeatureExtractTo(impl_->session,stream,faces.tokens[i],feature)==0&&feature.size==512;
  bool matched=false;QString bestName;float best=-1.0f;
  if(extracted&&!enrollName.isEmpty()){
   QString err;QByteArray raw(reinterpret_cast<const char*>(feature.data),feature.size*int(sizeof(float)));
   ok=FaceStore::add(enrollName,raw,&err);message=ok?QStringLiteral("录入成功：%1").arg(enrollName):QStringLiteral("录入失败：%1").arg(err);
  }else if(extracted){
   for(const auto &known:registered){HFFaceFeature ref={};if(HFCreateFaceFeature(&ref)!=0)continue;std::memcpy(ref.data,known.feature.constData(),known.feature.size());float score=0;if(HFFaceComparison(feature,ref,&score)==0&&std::isfinite(score)&&score>best){best=score;bestName=known.name;}HFReleaseFaceFeature(&ref);}
   matched=best>=0.48f;if(matched)++passed;message=matched?QStringLiteral("识别通过：%1").arg(bestName):QStringLiteral("识别未通过：未找到匹配人脸");
  }else {ok=false;message=QStringLiteral("人脸特征提取失败，请调整光线和角度");}
  if(feature.data)HFReleaseFaceFeature(&feature);
  boxes.append(QJsonObject{{"x",double(rect.x)/frame.width()},{"y",double(rect.y)/frame.height()},{"w",double(rect.width)/frame.width()},{"h",double(rect.height)/frame.height()},{"matched",matched},{"name",matched?bestName:QString()}});
 }
 if(enrollName.isEmpty()&&faces.detectedNum>1&&ok)message=QStringLiteral("检测到 %1 人：%2 人通过，%3 人未通过").arg(faces.detectedNum).arg(passed).arg(faces.detectedNum-passed);
 HFReleaseImageStream(stream);return {{"ok",ok},{"message",message},{"faces",boxes},{"count",faces.detectedNum}};
#else
 Q_UNUSED(input);Q_UNUSED(enrollName);return {{"ok",false},{"message",impl_->error},{"faces",QJsonArray()}};
#endif
}
