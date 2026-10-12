#include "mechanism/CryopodControl.h"
#include <algorithm>
#include <cmath>

namespace rock_interactive_objects::cryo
{
    using namespace mechanism;
    bool valid(const Frame& f) noexcept {
        return isFinite(f.position) && isFinite(f.rotation) &&
            std::abs(dot(f.rotation, f.rotation)-1) < .005 &&
            std::isfinite(f.scale) && f.scale > .001 && f.scale < 100;
    }
    Vec3 point(const Frame& f, Vec3 p) noexcept { return f.position + rotateVector(f.rotation, p*f.scale); }
    Vec3 localPoint(const Frame& f, Vec3 p) noexcept { return rotateVector(conjugate(f.rotation), p-f.position)/f.scale; }
    Frame compose(const Frame& a, const Frame& b) noexcept {
        return {point(a,b.position), multiply(a.rotation,b.rotation), a.scale*b.scale};
    }
    StoredRotation toNiRotation(Quat q) noexcept {
        const auto x=rotateVector(q,{1,0,0}), y=rotateVector(q,{0,1,0}), z=rotateVector(q,{0,0,1});
        return {x.x,x.y,x.z,y.x,y.y,y.z,z.x,z.y,z.z};
    }
    std::optional<Quat> fromNiRotation(const StoredRotation& m) noexcept {
        for (double v:m) if (!std::isfinite(v)) return {};
        for (int r=0;r<3;++r) for (int c=0;c<3;++c) {
            double sum=0; for (int k=0;k<3;++k) sum+=m[r*3+k]*m[c*3+k];
            if (std::abs(sum-(r==c?1.:0.))>.01) return {};
        }
        if (dot(cross(Vec3{m[0],m[1],m[2]}, Vec3{m[3],m[4],m[5]}),Vec3{m[6],m[7],m[8]})<.99) return {};
        // Read the transpose into an ordinary active rotation matrix.
        const double a=m[0],b=m[3],c=m[6],d=m[1],e=m[4],f=m[7],g=m[2],h=m[5],i=m[8];
        Quat q; const double trace=a+e+i;
        if (trace>0) { const double s=std::sqrt(trace+1)*2; q={s*.25,(h-f)/s,(c-g)/s,(d-b)/s}; }
        else if (a>e && a>i) { const double s=std::sqrt(1+a-e-i)*2; q={(h-f)/s,s*.25,(b+d)/s,(c+g)/s}; }
        else if (e>i) { const double s=std::sqrt(1+e-a-i)*2; q={(c-g)/s,(b+d)/s,s*.25,(f+h)/s}; }
        else { const double s=std::sqrt(1+i-a-e)*2; q={(d-b)/s,(c+g)/s,(f+h)/s,s*.25}; }
        Quat normalized; return tryNormalize(q,normalized)?std::optional{normalized}:std::nullopt;
    }
    Grip mirrorGrip(const Grip& right) noexcept {
        Grip left=right;
        left.contact.x=-right.contact.x; left.handInLever.position.x=-right.handInLever.position.x;
        auto rows=toNiRotation(right.handInLever.rotation);
        const double handReflection[3]{1,1,-1},partReflection[3]{-1,1,1};
        for (int r=0;r<3;++r) for (int c=0;c<3;++c) rows[r*3+c]*=handReflection[r]*partReflection[c];
        left.handInLever.rotation=fromNiRotation(rows).value_or(Quat{});
        for (auto& finger:left.fingers) {
            finger.position.z=-finger.position.z;
            finger.rotation.x=-finger.rotation.x; finger.rotation.y=-finger.rotation.y;
        }
        return left;
    }
    Vec3 palmPoint(const Grip& grip) noexcept {
        Vec3 palm; for (int i=0;i<15;i+=3) palm=palm+grip.fingers[i].position;
        palm=palm/6.; palm.y=-.25; return palm;
    }
    Frame leverFrame(double angle) noexcept { return {kPivot,fromUnitAxisAngle({1,0,0},angle),1}; }
    Frame placedHand(const Frame& parent,double angle,const Grip& grip,double handScale) noexcept {
        const auto part=compose(parent,leverFrame(angle));
        auto hand=compose(part,grip.handInLever);
        const auto inHand=localPoint(grip.handInLever,grip.contact);
        hand.scale=handScale;
        hand.position=point(part,grip.contact)-rotateVector(hand.rotation,inHand*handScale);
        return hand;
    }
    bool HingeDrive::begin(double angle,Vec3 input) noexcept {
        Vec3 radial=input-kPivot; radial.x=0;
        if (!std::isfinite(angle)||!isFinite(input)||lengthSquared(radial)<.01) return false;
        reset(angle); held_=true; lastRadial_=radial; return true;
    }
    bool HingeDrive::move(Vec3 input) noexcept {
        Vec3 radial=input-kPivot; radial.x=0;
        if (!held_||!isFinite(input)||lengthSquared(radial)<.01) return false;
        const double delta=std::atan2(cross(lastRadial_,radial).x,dot(lastRadial_,radial));
        angle_=std::clamp(angle_+delta,kOpenAngle,0.);lastRadial_=radial;return true;
    }
    void HingeDrive::reset(double angle) noexcept { held_=false;angle_=std::isfinite(angle)?std::clamp(angle,kOpenAngle,0.):0;lastRadial_={}; }
    std::optional<bool> EndpointGate::request(double angle,DoorState native,bool blocked,bool movedByHand,bool released) noexcept {
        if (pending_||blocked||!movedByHand||!std::isfinite(angle)) return {};
        if (native==DoorState::Closed && angle<=(released?kOpenAngle*.5:kOpenAngle+.015)) {pending_=true;open_=true;return true;}
        if (native==DoorState::Open && angle>=(released?kOpenAngle*.5:-.015)) {pending_=true;open_=false;return false;}
        return {};
    }
    bool EndpointGate::settled(DoorState native,bool blocked) noexcept {
        if (!pending_||blocked||native!=(open_?DoorState::Open:DoorState::Closed)) return false;
        pending_=false;return true;
    }
}
