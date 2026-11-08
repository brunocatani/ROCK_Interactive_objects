#include "WorldControl.h"
#include <algorithm>
#include <cmath>
#include <limits>
namespace rock_interactive_objects::world {
using namespace mechanism;
Profile buttonProfile(const Profile& source) noexcept {
    auto result=source;result.kind=Kind::Press;result.contactFrames=source.buttonFrames;result.contact=source.buttonContact;result.grabSites={};return result;
}
bool buttonAccessible(const Profile& p,double progress) noexcept {
    return p.kind==Kind::CoveredButton&&!p.buttonFrames.empty()&&std::isfinite(progress)&&progress>=p.coverClearance;
}
Profile atSite(const Profile& source,std::size_t site) noexcept {
    auto result=source;
    if(site<source.grabSites.size()){
        const auto& grip=source.grabSites[site];result.contact=grip.contact;result.handRotation=grip.handRotation;
        if(!grip.frames.empty()){result.contactFrames=grip.frames;result.startingEnd=grip.startingEnd;}
        if(grip.fingers.size()==15)result.fingers=grip.fingers;
    }
    return result;
}
std::size_t leafCount(const Profile& p) noexcept {return p.leaves.empty()?1:(std::min)(p.leaves.size(),kMaxLeaves);}
std::size_t trackLeaf(const Profile& p,std::size_t track) noexcept {
    if(track>=p.trackLeaves.size())return 0;
    const std::size_t leaf=p.trackLeaves[track];return leaf<leafCount(p)?leaf:0;
}
Leaf leaf(const Profile& p,std::size_t index) noexcept {
    if(p.leaves.empty()||index>=leafCount(p))return {p.startingEnd,true,-1};
    return p.leaves[index];
}
bool leafFree(const Profile& p,std::size_t index,double progress) noexcept {
    if(p.kind!=Kind::Grab||!std::isfinite(progress)||progress>1)return false;
    const auto l=leaf(p,index);
    return l.latched?progress>l.start+1e-4:progress>=0;
}
double fitLeaf(const Profile& p,std::span<const Frame> locals,std::size_t index) noexcept {
    if(p.tracks.empty()||locals.size()!=p.tracks.size())return 0;
    double best=std::numeric_limits<double>::infinity(),progress=0;
    const auto count=p.tracks[0].samples.size();
    for(std::size_t s=0;s<count;++s){double error=0;bool any=false;
        for(std::size_t t=0;t<locals.size();++t){if(trackLeaf(p,t)!=index)continue;any=true;
            const auto& expected=p.tracks[t].samples[s];
            error+=lengthSquared(locals[t].position-expected.position)+100*std::pow(angularDistance(locals[t].rotation,expected.rotation),2);}
        if(!any)return 0;
        if(error<best){best=error;progress=double(s)/(count-1);}}
    return progress;
}
Frame interpolate(const Frame& a,const Frame& b,double t) noexcept {
    Quat end=b.rotation;if(dot(a.rotation,end)<0)end={-end.w,-end.x,-end.y,-end.z};
    Quat rotation{a.rotation.w+(end.w-a.rotation.w)*t,a.rotation.x+(end.x-a.rotation.x)*t,
        a.rotation.y+(end.y-a.rotation.y)*t,a.rotation.z+(end.z-a.rotation.z)*t};
    Quat unit;if(!tryNormalize(rotation,unit))unit=a.rotation;
    return {a.position+(b.position-a.position)*t,unit,a.scale+(b.scale-a.scale)*t};
}
Frame sample(std::span<const Frame> frames,double p) noexcept {
    if(frames.empty())return {};
    const double x=std::clamp(p,0.,1.)*(frames.size()-1);
    const auto i=static_cast<std::size_t>(x);
    return interpolate(frames[i],frames[(std::min)(i+1,frames.size()-1)],x-i);
}
Frame inverse(const Frame& f) noexcept {const auto q=conjugate(f.rotation);return {rotateVector(q,f.position*-1)/f.scale,q,1/f.scale};}
Vec3 contact(const Profile& p,double progress) noexcept {return cryo::point(sample(p.contactFrames,progress),p.contact);}
Frame hand(const Profile& p,double progress,bool left,double scale,const Frame& root) noexcept {
    const auto part=cryo::compose(root,sample(p.contactFrames,progress));
    auto rotation=p.handRotation;
    // Mirror wrist orientation through the local handle X plane and hand Z
    // plane, retaining the same physical surface point for either hand.
    // Door sites describe an anatomical approach basis for either wrist. The
    // left rig/fingers already mirror across hand Z; reflecting the wrist in
    // an arbitrary door-part X plane would turn it away from the handle.
    if(left&&p.grabSites.empty()){auto rows=cryo::toNiRotation(rotation);const double a[]{1,1,-1},b[]{-1,1,1};
        for(int r=0;r<3;++r)for(int c=0;c<3;++c)rows[r*3+c]*=a[r]*b[c];rotation=cryo::fromNiRotation(rows).value_or(Quat{});}
    cryo::Grip grip;std::copy(p.fingers.begin(),p.fingers.end(),grip.fingers.begin());
    if(left)grip=cryo::mirrorGrip(grip);
    Frame result{{},multiply(part.rotation,rotation),scale};
    result.position=cryo::point(part,p.contact)-rotateVector(result.rotation,cryo::palmPoint(grip)*scale);
    return result;
}
static double project(const Profile& p,double progress,Vec3 delta,int direction) noexcept {
    if(p.contactFrames.size()<2||!isFinite(delta))return progress;
    const auto target=contact(p,progress)+delta;
    const int segments=static_cast<int>(p.contactFrames.size()-1);
    const int center=static_cast<int>(progress*segments);
    double best=lengthSquared(target-contact(p,progress)),answer=progress;
    for(int i=(std::max)(0,center-8);i<(std::min)(segments,center+9);++i){
        const auto a=contact(p,double(i)/segments),b=contact(p,double(i+1)/segments),d=b-a;
        const auto len=lengthSquared(d);if(len<1e-9)continue;
        const double t=std::clamp(dot(target-a,d)/len,0.,1.);
        const auto candidate=(i+t)/segments;
        if((direction>0&&candidate<progress)||(direction<0&&candidate>progress))continue;
        const double distance=lengthSquared(target-(a+d*t));
        if(distance<best){best=distance;answer=candidate;}
    }
    return answer;
}
double advance(const Profile& p,double progress,Vec3 delta) noexcept {return project(p,progress,delta,0);}
double drive(const Profile& p,double progress,Vec3 delta,double seconds,int& direction) noexcept {
    if(p.contactFrames.size()<2||!isFinite(delta)||!std::isfinite(seconds))return progress;
    if(lengthSquared(delta)>1e-10&&!(direction&&(progress>=p.settlingStart||progress<=p.startingEnd))){
        std::array<double,2> score{};const auto origin=contact(p,progress);const int count=int(p.contactFrames.size()-1);
        for(int sign:{-1,1})for(int i=int((sign<0&&progress>=p.settlingStart?p.settlingStart:progress)*count)+sign;i>=0&&i<=count;i+=sign){
            const auto displacement=contact(p,double(i)/count)-origin;Vec3 tangent;
            if(lengthSquared(displacement)<1e-10||!tryNormalize(displacement,tangent))continue;
            score[sign>0?1:0]=(std::max)(score[sign>0?1:0],dot(delta,tangent));
        }
        // Overlapping source arcs must retain the already selected direction.
        const bool ambiguous=score[0]>0&&score[1]>0&&direction;
        if(!ambiguous){
            if(score[1]>0&&score[1]>score[0]+1e-8)direction=1;
            else if(score[0]>0&&score[0]>score[1]+1e-8)direction=-1;
        }
    }
    const auto projected=project(p,progress,delta,direction);
    if(direction&&p.sourceDuration>0&&std::isfinite(p.sourceDuration)){
        const auto count=double(p.contactFrames.size()-1);
        const auto boundary=std::clamp((direction>0?std::floor(progress*count+1e-7)+1:std::ceil(progress*count-1e-7)-1)/count,0.,1.);
        if(progress>=p.settlingStart||progress<p.startingEnd||lengthSquared(contact(p,boundary)-contact(p,progress))<1e-6){
            const auto step=std::clamp(seconds,0.,.1)/p.sourceDuration;
            return direction>0?(std::min)(boundary,progress+step):(std::max)(boundary,progress-step);
        }
    }
    return projected;
}
double fit(const Profile& p,std::span<const Frame> locals) noexcept {
    if(p.tracks.empty()||locals.size()!=p.tracks.size())return 0;
    double best=std::numeric_limits<double>::infinity(),progress=0;
    const auto count=p.tracks[0].samples.size();
    for(std::size_t s=0;s<count;++s){double error=0;for(std::size_t t=0;t<locals.size();++t){
        const auto& expected=p.tracks[t].samples[s];
        error+=lengthSquared(locals[t].position-expected.position)+100*std::pow(angularDistance(locals[t].rotation,expected.rotation),2);
    }if(error<best){best=error;progress=double(s)/(count-1);}}
    return progress;
}
PressProbe probe(const Profile& p,std::span<const Vec3> points) noexcept {
    const auto origin=contact(p,0);PressProbe result{};
    double nearest=std::numeric_limits<double>::infinity(),nearestInside=nearest;
    for(const auto& point:points){const auto v=point-origin;const double depth=dot(v,p.pressAxis);
        const double distance=lengthSquared(v);const bool inside=length(v-p.pressAxis*depth)<=p.pressRadius&&std::abs(depth)<16;
        if(inside&&distance<nearestInside){result={true,depth+.6};nearestInside=distance;}
        if(!result.inside&&distance<nearest){result.depth=depth+.6;nearest=distance;}
    }
    return result;
}
bool Press::update(bool inside,double depth,double travel,double dt) noexcept {
    if(!std::isfinite(depth)||!std::isfinite(travel)||travel<=0)return false;
    if(depth<=-.8){armed=true;latched=false;}
    if(!inside){armed=depth<=-.8;latched=false;}
    const double desired=inside?std::clamp(depth/travel,0.,1.):0;
    // Physical depression follows the input immediately; an unheld cap springs
    // back instead of teleporting. Rearming depends on withdrawal, not a timer.
    progress=desired>=progress?desired:(std::max)(desired,progress-std::clamp(dt,0.,.1)*8);
    const bool fire=inside&&armed&&!latched&&depth>=travel*.85&&depth>previousDepth;
    if(fire){latched=true;armed=false;}previousDepth=depth;return fire;
}
}
