#include "HkxReader.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCryptographicHash>
#include <QTextStream>
#include <stdexcept>

// Offline authoring only. Uses Reload Maker's existing HKX sampler; no NIF
// parsing, engine execution, animation events, or edits to source assets.
using namespace reloadmaker;
static QByteArray bytes(const QString& path) {
    QFile f(path); if (!f.open(QIODevice::ReadOnly)) throw std::runtime_error(qPrintable(f.errorString()));
    return f.readAll();
}
static QJsonObject json(const Transformf& t) {
    return {{"position", QJsonArray{t.translation.x,t.translation.y,t.translation.z}},
        {"rotation",QJsonArray{t.rotation.x,t.rotation.y,t.rotation.z,t.rotation.w}},
        {"scale",QJsonArray{t.scale.x,t.scale.y,t.scale.z}}};
}
int main(int argc, char** argv) {
    QCoreApplication app(argc,argv);
    try {
        if(argc!=4) throw std::runtime_error("Expected skeleton.hkx animation.hkx output.json");
        QString error;const auto sb=bytes(app.arguments()[1]),cb=bytes(app.arguments()[2]);
        const auto skeleton=HkxReader::readSkeleton(sb,error);
        if(!skeleton.valid())throw std::runtime_error(qPrintable(error));
        const auto clip=HkxReader::readClip(cb,error);
        if(!clip.valid()||clip.additive||clip.skeletonName!=skeleton.name)throw std::runtime_error(qPrintable("Unsupported binding: "+error));
        QJsonArray bones,frames,annotations;
        for(const auto& b:skeleton.bones)bones.append(QJsonObject{{"name",b.name},{"parent",b.parentIndex},{"reference",json(b.referenceLocal)}});
        for(unsigned i=0;i<clip.frameCount;++i){
            const auto seconds=clip.durationSeconds*i/(clip.frameCount-1);QVector<Transformf> tracks;clip.sample(seconds,tracks);
            QVector<Transformf> locals;for(const auto& b:skeleton.bones)locals.append(b.referenceLocal);
            for(int j=0;j<tracks.size();++j){const int bone=clip.trackToBone[j];if(bone<0||bone>=locals.size())throw std::runtime_error("Invalid bone binding");locals[bone]=tracks[j];}
            QJsonArray pose;for(const auto& t:locals)pose.append(json(t));frames.append(QJsonObject{{"seconds",seconds},{"locals",pose}});
        }
        for(const auto& a:clip.annotations)annotations.append(QJsonObject{{"seconds",a.timeSeconds},{"text",a.text}});
        const QJsonObject result{{"skeletonHash",QString(QCryptographicHash::hash(sb,QCryptographicHash::Sha256).toHex())},
            {"clipHash",QString(QCryptographicHash::hash(cb,QCryptographicHash::Sha256).toHex())},{"duration",clip.durationSeconds},
            {"bones",bones},{"frames",frames},{"annotations",annotations}};
        QFile output(app.arguments()[3]);if(!output.open(QIODevice::WriteOnly)||output.write(QJsonDocument(result).toJson(QJsonDocument::Compact))<0)throw std::runtime_error("Cannot save sample");
        QTextStream(stdout)<<"Sampled "<<frames.size()<<" frames, "<<bones.size()<<" bones\n";
    }catch(const std::exception& e){QTextStream(stderr)<<e.what()<<'\n';return 1;}
}
